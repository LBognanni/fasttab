// SPDX-License-Identifier: GPL-3.0-only

#include "renderer.h"

#include <core/rendertarget.h>
#include <core/renderviewport.h>
#include <effect/effect.h>
#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <opengl/eglcontext.h>
#include <opengl/glframebuffer.h>
#include <opengl/glshader.h>
#include <opengl/glshadermanager.h>
#include <opengl/gltexture.h>
#include <opengl/glvertexbuffer.h>
#include <scene/surfaceitem.h>
#include <scene/windowitem.h>

#include <QFile>
#include <QIcon>
#include <QLoggingCategory>
#include <QPainter>
#include <QScopeGuard>

#include <algorithm>
#include <array>

namespace KWin
{
namespace
{
constexpr qreal TITLE_SPACE = 24;
constexpr qreal BORDER = 3;
constexpr int WINDOW_FLAGS = Effect::PAINT_WINDOW_TRANSFORMED | Effect::PAINT_WINDOW_OPAQUE
    | Effect::PAINT_WINDOW_TRANSLUCENT;
Q_LOGGING_CATEGORY(filterLog, "fasttab.filter", QtWarningMsg)

struct GridShaders {
    GLShader *solid;
    GLShader *label;
};

GridShaders gridShaders()
{
    auto *manager = ShaderManager::instance();
    return {
        manager->shader(ShaderTrait::UniformColor | ShaderTrait::TransformColorspace),
        manager->shader(ShaderTrait::MapTexture | ShaderTrait::TransformColorspace),
    };
}

// KWin supplies damage in unrotated device coordinates; GL scissoring uses
// framebuffer coordinates. The projection still takes scaled global positions.
Region framebufferClip(const RenderTarget &target, const RenderViewport &viewport,
                       const Region &damage)
{
    return viewport.transform().map(damage & viewport.deviceRect() & target.transformedRect(),
                                    target.transformedSize());
}

void fillRect(const RenderTarget &target, const RenderViewport &viewport, GLShader *shader,
              const Region &clip, const RectF &rect, const QColor &color)
{
    const RectF scaled = rect.scaled(viewport.scale());
    const std::array vertices{
        QVector2D(scaled.topLeft()), QVector2D(scaled.bottomLeft()),
        QVector2D(scaled.topRight()), QVector2D(scaled.bottomRight()),
    };
    ShaderBinder binder(shader);
    shader->setUniform(GLShader::Mat4Uniform::ModelViewProjectionMatrix, viewport.projectionMatrix());
    shader->setColorspaceUniforms(ColorDescription::sRGB, target.colorDescription(), RenderingIntent::Perceptual);
    shader->setUniform(GLShader::ColorUniform::Color, color);

    auto *vbo = GLVertexBuffer::streamingBuffer();
    vbo->reset();
    vbo->setVertices(vertices);
    vbo->render(clip, GL_TRIANGLE_STRIP, true);
}

void paintLabel(const RenderTarget &target, const RenderViewport &viewport, GLShader *shader,
                const Region &clip, const RectF &rect, EffectWindow *window, bool show_icon,
                qreal cell_scale)
{
    const Rect pixels = rect.scaled(viewport.scale()).rounded();
    if (pixels.isEmpty() || clip.isEmpty()) {
        return;
    }

    // Only rasterize UI metadata here; window pixels stay in KWin's GPU path.
    QImage image(pixels.size(), QImage::Format_ARGB32_Premultiplied);
    if (image.isNull()) {
        return;
    }
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        QFont font = painter.font();
        font.setPixelSize(std::max(1, qRound(16 * cell_scale * viewport.scale())));
        painter.setFont(font);
        painter.setPen(Qt::white);
        const int title_height = painter.fontMetrics().height();
        QRect title_rect(0, image.height() - title_height, image.width(), title_height);
        if (!show_icon && image.width() > 2 * title_height && !window->icon().isNull()) {
            window->icon().paint(&painter, QRect(0, title_rect.top(), title_height, title_height));
            title_rect.setLeft(title_height + qRound(4 * cell_scale * viewport.scale()));
        }
        painter.drawText(title_rect, Qt::AlignCenter,
                         painter.fontMetrics().elidedText(window->caption(), Qt::ElideRight, title_rect.width()));
        if (show_icon && title_rect.top() > 0) {
            QIcon icon = window->icon();
            if (icon.isNull()) {
                icon = QIcon::fromTheme(QStringLiteral("application-x-executable"));
            }
            const int side = std::min({image.width(), title_rect.top(),
                                       qRound(48 * cell_scale * viewport.scale())});
            QRect icon_rect(0, 0, side, side);
            icon_rect.moveCenter(QRect(0, 0, image.width(), title_rect.top()).center());
            icon.paint(&painter, icon_rect);
        }
    }

    auto texture = GLTexture::upload(image);
    if (!texture) {
        return;
    }
    auto matrix = viewport.projectionMatrix();
    matrix.translate(pixels.x(), pixels.y());
    ShaderBinder binder(shader);
    shader->setUniform(GLShader::Mat4Uniform::ModelViewProjectionMatrix, matrix);
    shader->setColorspaceUniforms(ColorDescription::sRGB, target.colorDescription(), RenderingIntent::Perceptual);
    shader->setUniform(GLShader::IntUniform::Sampler, 0);
    texture->bind();
    texture->render(clip, pixels.size(), true);
    texture->unbind();
}

bool paintPreview(ThumbnailFilter &filter, EffectWindow *window, const SurfaceItem *surface,
                  const RenderTarget &target, const RenderViewport &viewport,
                  const Rect &destination, const Region &damage, WindowPaintData &data)
{
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    const auto direct = [&] {
        return effects->drawWindow(target, viewport, window, WINDOW_FLAGS, damage, data);
    };
    if (!filter.framebuffer || filter.framebuffer->context() != EglContext::currentContext()) {
        return direct();
    }

    const Rect pixels = RectF(destination).scaled(viewport.scale()).rounded();
    if (pixels.isEmpty()) {
        return true;
    }
    const RectF frame = window->frameGeometry();
    const auto buffer = surface->bufferTransform().map(surface->bufferSourceBox().size());
    const auto logical = surface->destinationSize();
    const qreal nativeScale = logical.isEmpty() || buffer.isEmpty()
        ? 1.0 : std::max(buffer.width() / logical.width(), buffer.height() / logical.height());
    const QSize capacity = filter.texture->size();
    // Never render more detail than the 8x8 kernel can consume. Use one bounded
    // target across the entire grid, including decorations and subsurfaces.
    const qreal scale = std::min({nativeScale, std::min(capacity.width(), pixels.width() * 8) / frame.width(),
                                  std::min(capacity.height(), pixels.height() * 8) / frame.height()});
    const Rect source = frame.scaled(scale).rounded();
    if (source.isEmpty() || source.width() <= pixels.width() || source.height() <= pixels.height()
        || source.width() > capacity.width() || source.height() > capacity.height()) {
        return direct();
    }

    const Rect used(QPoint(), source.size());
    {
        // KWin's public drawWindow API doesn't take a custom shader. Render the
        // scene into the upper-left of the scratch texture, then filter that area.
        GLFramebuffer::pushFramebuffer(filter.framebuffer.get());
        const auto pop = qScopeGuard([] { GLFramebuffer::popFramebuffer(); });
        RenderTarget scratch(filter.framebuffer.get());
        const RectF bounds = RectF(source.topLeft(), capacity).scaled(1.0 / scale);
        const RenderViewport offscreen(bounds, scale, scratch, QPoint());
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, capacity.height() - used.height(), used.width(), used.height());
        constexpr GLfloat transparent[4] = {};
        glClearBufferfv(GL_COLOR, 0, transparent);
        glDisable(GL_SCISSOR_TEST);
        WindowPaintData unscaled;
        if (!effects->drawWindow(scratch, offscreen, window, WINDOW_FLAGS, used, unscaled)) {
            return false;
        }
    }
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    auto matrix = viewport.projectionMatrix();
    matrix.translate(pixels.x(), pixels.y());
    ShaderBinder binder(filter.shader.get());
    filter.shader->setUniform(GLShader::Mat4Uniform::ModelViewProjectionMatrix, matrix);
    filter.shader->setColorspaceUniforms(ColorDescription::sRGB, target.colorDescription(), RenderingIntent::Perceptual);
    filter.shader->setUniform("texture0", 0);
    filter.shader->setUniform("sourceSize", QVector2D(used.width(), used.height()));
    filter.shader->setUniform("destSize", QVector2D(pixels.width(), pixels.height()));
    filter.texture->bind();
    filter.texture->render(used, framebufferClip(target, viewport, damage), pixels.size(), true);
    filter.texture->unbind();
    qCDebug(filterLog) << "Filtered preview" << used.size() << "to" << pixels.size();
    return true;
}
}

void GridGeometry::update(const QList<EffectWindow *> &windows, const Rect &output)
{
    items.resize(windows.size());
    for (qsizetype i = 0; i < items.size(); ++i) {
        const auto frame = windows[i]->frameGeometry();
        items[i].source_width = std::max(0, qRound(frame.width()));
        items[i].source_height = std::max(0, qRound(frame.height()));
    }
    if (items.isEmpty() || output.isEmpty()) {
        grid = {};
        panel = {};
        return;
    }
    fasttab_layout(items.data(), items.size(), &grid);
    scale = std::min({1.0, output.width() * 0.94 / grid.total_width,
                      output.height() * 0.94 / grid.total_height});
    panel = RectF(QPointF(), QSizeF(grid.total_width * scale, grid.total_height * scale));
    panel.moveCenter(output.center());
}

RectF GridGeometry::cell(qsizetype index) const
{
    const auto &item = items.at(index);
    return RectF(panel.x() + (item.x - BORDER) * scale, panel.y() + (item.y - BORDER) * scale,
                 (item.display_width + 2 * BORDER) * scale, (grid.item_height + TITLE_SPACE + 2 * BORDER) * scale);
}

qsizetype GridGeometry::hitTest(const QPointF &position) const
{
    if (panel.contains(position)) {
        for (qsizetype i = 0; i < items.size(); ++i) {
            if (cell(i).contains(position)) {
                return i;
            }
        }
    }
    return -1;
}

ThumbnailFilter::ThumbnailFilter()
{
    prepare();
}

void ThumbnailFilter::prepare()
{
    // When loaded before GL setup, defer until the first compositor paint.
    if (initialized || !EglContext::currentContext() || EglContext::currentContext() != effects->openglContext()) {
        return;
    }
    initialized = true;
    gridShaders();
    QFile source(QStringLiteral(":/fasttab/downsample.fs"));
    if (source.open(QIODevice::ReadOnly)) {
        // KWin provides the GLSL version, ES precision, vertex shader and color helpers.
        const QByteArray fragment = QByteArrayLiteral("#define FASTTAB_KWIN\n#include \"colormanagement.glsl\"\n")
            + source.readAll();
        shader = ShaderManager::instance()->generateCustomShader(ShaderTrait::MapTexture, {}, fragment);
    }
    if (shader) {
        texture = GLTexture::allocate(GL_RGBA8, QSize(2048, 1536));
    }
    if (texture) {
        texture->setContentTransform(OutputTransform::Normal);
        texture->setFilter(GL_LINEAR);
        texture->setWrapMode(GL_CLAMP_TO_EDGE);
        framebuffer = std::make_unique<GLFramebuffer>(texture.get());
        if (framebuffer->valid()) {
            return;
        }
        framebuffer.reset();
        texture.reset();
    }
    qCWarning(filterLog) << "Adaptive downsampling unavailable; using direct KWin previews";
}

ThumbnailFilter::~ThumbnailFilter() = default;

bool paintFastTab(const RenderTarget &render_target, const RenderViewport &viewport,
                 const Region &device_region, LogicalOutput *screen,
                 const QList<EffectWindow *> &windows, EffectWindow *selected,
                  const GridGeometry &geometry, qsizetype hovered, ThumbnailFilter &filter)
{
    if (!screen || windows.isEmpty() || device_region.isEmpty() || effects->isScreenLocked()) {
        return true;
    }
    auto *context = EglContext::currentContext();
    if (!render_target.framebuffer() || !context) {
        return false;
    }

    const auto &panel = geometry.panel;
    const qreal scale = geometry.scale;
    const Region damage = device_region & viewport.mapToDeviceCoordinatesAligned(panel);
    const Region clip = framebufferClip(render_target, viewport, damage);
    if (clip.isEmpty()) {
        return true;
    }

    filter.prepare();
    const auto [solid_shader, label_shader] = gridShaders();
    if (!solid_shader) {
        return false;
    }

    const bool had_blend = glIsEnabled(GL_BLEND);
    const bool had_scissor = glIsEnabled(GL_SCISSOR_TEST);
    GLint scissor[4];
    GLint blend_src_rgb, blend_dst_rgb, blend_src_alpha, blend_dst_alpha;
    glGetIntegerv(GL_SCISSOR_BOX, scissor);
    glGetIntegerv(GL_BLEND_SRC_RGB, &blend_src_rgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &blend_dst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &blend_src_alpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &blend_dst_alpha);
    const auto restore_state = qScopeGuard([&] {
        if (EglContext::currentContext() != context) {
            return;
        }
        had_blend ? glEnable(GL_BLEND) : glDisable(GL_BLEND);
        had_scissor ? glEnable(GL_SCISSOR_TEST) : glDisable(GL_SCISSOR_TEST);
        glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
        glBlendFuncSeparate(blend_src_rgb, blend_dst_rgb, blend_src_alpha, blend_dst_alpha);
    });

    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    fillRect(render_target, viewport, solid_shader, clip, panel, QColor(34, 34, 34, 217));

    for (qsizetype index = 0; index < windows.size(); ++index) {
        auto *window = windows.at(index);
        if (!window) {
            continue;
        }
        const RectF cell = geometry.cell(index);
        const Region cell_damage = damage & viewport.mapToDeviceCoordinatesAligned(cell);
        const Region cell_clip = framebufferClip(render_target, viewport, cell_damage);
        if (cell_clip.isEmpty()) {
            continue;
        }

        glEnable(GL_SCISSOR_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        if (window == selected || index == hovered) {
            fillRect(render_target, viewport, solid_shader, cell_clip, cell,
                     window == selected ? QColor(61, 174, 233) : QColor(45, 98, 130));
        }
        const RectF interior = cell.adjusted(3 * scale, 3 * scale, -3 * scale, -3 * scale);
        fillRect(render_target, viewport, solid_shader, cell_clip, interior, QColor(46, 46, 46));

        const RectF frame = window->frameGeometry();
        const auto *item = window->windowItem();
        const auto *surface = item ? item->surfaceItem() : nullptr;
        const bool live = !window->isDeleted() && !frame.isEmpty() && surface && surface->buffer();
        const RectF content = interior;
        const qreal title_space = TITLE_SPACE * scale;
        if (live) {
            const RectF preview = content.adjusted(0, 0, 0, -title_space);
            WindowPaintData data;
            Rect destination;
            Effect::setPositionTransformations(data, destination, window, preview.rounded(), Qt::KeepAspectRatio);
            const Region preview_damage = cell_damage & viewport.mapToDeviceCoordinatesAligned(destination);
            if (!preview_damage.isEmpty()
                && !paintPreview(filter, window, surface, render_target, viewport, destination, preview_damage, data)) {
                return false;
            }
        }
        if (label_shader) {
            const RectF label = live ? content.adjusted(0, content.height() - title_space, 0, 0) : content;
            const Region label_clip = framebufferClip(render_target, viewport,
                                                       cell_damage & viewport.mapToDeviceCoordinatesAligned(label));
            glEnable(GL_SCISSOR_TEST);
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            paintLabel(render_target, viewport, label_shader, label_clip, label, window, !live, scale);
        }
    }
    return true;
}

}
