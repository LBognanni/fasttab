// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core.h"

#include <core/rect.h>
#include <QFont>
#include <QList>
#include <QImage>
#include <memory>

namespace KWin
{
class EffectWindow;
class LogicalOutput;
class Region;
class RenderTarget;
class RenderViewport;

class GLShader;
class GLTexture;
class GLFramebuffer;

struct ThumbnailFilter {
    ThumbnailFilter();
    ~ThumbnailFilter();
    void prepare();

    bool initialized = false;
    std::unique_ptr<GLShader> shader;
    std::unique_ptr<GLTexture> texture;
    std::unique_ptr<GLFramebuffer> framebuffer;
};

struct CursorOverlay {
    RectF bounds;
    QImage image;
};

struct GridGeometry {
    QList<FastTabItem> items;
    FastTabGrid grid{};
    QFont titleFont;
    RectF panel;
    qreal scale = 1;

    void update(const QList<EffectWindow *> &windows, const Rect &output, const QFont &font);
    RectF cell(qsizetype index) const;
    qsizetype hitTest(const QPointF &position) const;
};

// Call after painting the scene on the pointer's output. An undamaged grid is
// a successful no-op; false indicates that the overlay could not be rendered.
[[nodiscard]] bool paintFastTab(const RenderTarget &render_target, const RenderViewport &viewport,
                                const Region &device_region, LogicalOutput *screen,
                                const QList<EffectWindow *> &windows, EffectWindow *selected,
                                const GridGeometry &geometry, qsizetype hovered,
                                ThumbnailFilter &filter, const CursorOverlay &cursor);
}
