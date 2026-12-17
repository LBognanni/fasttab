// SPDX-License-Identifier: GPL-3.0-only

#include "renderer.h"

#include <core/rendertarget.h>
#include <core/renderviewport.h>
#include <effect/effect.h>
#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <opengl/eglcontext.h>
#include <opengl/glshader.h>
#include <opengl/glshadermanager.h>
#include <opengl/gltexture.h>
#include <opengl/glvertexbuffer.h>
#include <scene/surfaceitem.h>
#include <scene/windowitem.h>

#include <QIcon>
#include <QPainter>
#include <QScopeGuard>

#include <algorithm>
#include <array>

namespace KWin
{
namespace
{
constexpr qreal CELL_WIDTH = 192;
constexpr qreal CELL_HEIGHT = 132;
constexpr qreal GAP = 12;
constexpr qreal PADDING = 16;
constexpr qreal MIN_CELL_SCALE = 0.5;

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

QSizeF gridSize(qsizetype columns, qsizetype rows)
{
    return QSizeF(columns * (CELL_WIDTH + GAP) - GAP + 2 * PADDING,
                  rows * (CELL_HEIGHT + GAP) - GAP + 2 * PADDING);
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
        font.setPixelSize(std::max(1, qRound(std::max<qreal>(9, 12 * cell_scale) * viewport.scale())));
        painter.setFont(font);
        painter.setPen(Qt::white);
        const int title_height = painter.fontMetrics().height();
        const QRect title_rect(0, image.height() - title_height, image.width(), title_height);
        painter.drawText(title_rect, Qt::AlignCenter,
                         painter.fontMetrics().elidedText(window->caption(), Qt::ElideRight, image.width()));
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
}

void prepareFastTabShaders()
{
    // KWin compiles these variants on first lookup and owns them per GL context.
    // Never retain raw shader pointers across a compositor reset.
    if (EglContext::currentContext() && EglContext::currentContext() == effects->openglContext()) {
        gridShaders();
    }
}

bool paintFastTab(const RenderTarget &render_target, const RenderViewport &viewport,
                 const Region &device_region, LogicalOutput *screen,
                 const QList<EffectWindow *> &windows, EffectWindow *selected)
{
    if (!screen || windows.isEmpty() || device_region.isEmpty() || effects->isScreenLocked()) {
        return true;
    }
    auto *context = EglContext::currentContext();
    if (!render_target.framebuffer() || !context) {
        return false;
    }

    const RectF output = screen->geometry();
    if (output.isEmpty()) {
        return false;
    }
    const QSizeF available(std::min(output.width() * 0.94, 1820.0),
                           std::min(output.height() * 0.94, 980.0));
    const auto capacity = [](qreal space, qreal cell_extent) {
        const qreal cells = (space / MIN_CELL_SCALE + GAP - 2 * PADDING) / (cell_extent + GAP);
        return std::max<qsizetype>(1, static_cast<qsizetype>(cells));
    };
    const qsizetype max_columns = capacity(available.width(), CELL_WIDTH);
    const qsizetype page_size = max_columns * capacity(available.height(), CELL_HEIGHT);
    const qsizetype selected_index = selected ? windows.indexOf(selected) : -1;
    const qsizetype first = selected_index < 0 ? 0 : selected_index / page_size * page_size;
    const qsizetype count = std::min(windows.size() - first, page_size);

    qreal scale = 0;
    qsizetype columns = 1;
    QSizeF grid_size;
    for (qsizetype candidate = std::min(count, max_columns); candidate > 0; --candidate) {
        const QSizeF size = gridSize(candidate, (count + candidate - 1) / candidate);
        const qreal fit = std::min({1.0, available.width() / size.width(), available.height() / size.height()});
        if (fit > scale) {
            scale = fit;
            columns = candidate;
            grid_size = size * fit;
        }
    }
    RectF panel(QPointF(), grid_size);
    panel.moveCenter(output.center());
    const Region damage = device_region & viewport.mapToDeviceCoordinatesAligned(panel);
    const Region clip = framebufferClip(render_target, viewport, damage);
    if (clip.isEmpty()) {
        return true;
    }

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

    for (qsizetype index = 0; index < count; ++index) {
        auto *window = windows.at(first + index);
        if (!window) {
            continue;
        }
        const qsizetype row = index / columns;
        const qsizetype items_in_row = std::min(columns, count - row * columns);
        const qreal row_left = panel.horizontalCenter() - (gridSize(items_in_row, 1).width() / 2 - PADDING) * scale;
        const RectF cell(row_left + (index % columns) * (CELL_WIDTH + GAP) * scale,
                         panel.y() + (PADDING + row * (CELL_HEIGHT + GAP)) * scale,
                         CELL_WIDTH * scale, CELL_HEIGHT * scale);
        const Region cell_damage = damage & viewport.mapToDeviceCoordinatesAligned(cell);
        const Region cell_clip = framebufferClip(render_target, viewport, cell_damage);
        if (cell_clip.isEmpty()) {
            continue;
        }

        glEnable(GL_SCISSOR_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        if (window == selected) {
            fillRect(render_target, viewport, solid_shader, cell_clip, cell, QColor(61, 174, 233));
        }
        const RectF interior = cell.adjusted(3 * scale, 3 * scale, -3 * scale, -3 * scale);
        fillRect(render_target, viewport, solid_shader, cell_clip, interior, QColor(46, 46, 46));

        const RectF frame = window->frameGeometry();
        const auto *item = window->windowItem();
        const auto *surface = item ? item->surfaceItem() : nullptr;
        const bool live = !window->isDeleted() && !frame.isEmpty() && surface && surface->buffer();
        const RectF content = cell.adjusted(7 * scale, 7 * scale, -7 * scale, -7 * scale);
        const qreal title_space = 22 * scale;
        if (live) {
            const RectF preview = content.adjusted(0, 0, 0, -title_space);
            WindowPaintData data;
            Rect destination;
            Effect::setPositionTransformations(data, destination, window, preview.rounded(), Qt::KeepAspectRatio);
            const Region preview_damage = cell_damage & viewport.mapToDeviceCoordinatesAligned(destination);
            if (!preview_damage.isEmpty()) {
                // The scene renderer manages its own blending and scissor state.
                glDisable(GL_BLEND);
                glDisable(GL_SCISSOR_TEST);
                if (!effects->drawWindow(render_target, viewport, window,
                                         Effect::PAINT_WINDOW_TRANSFORMED | Effect::PAINT_WINDOW_OPAQUE
                                             | Effect::PAINT_WINDOW_TRANSLUCENT,
                                         preview_damage, data)) {
                    return false;
                }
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
