// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core.h"

#include <core/rect.h>
#include <QList>

namespace KWin
{
class EffectWindow;
class LogicalOutput;
class Region;
class RenderTarget;
class RenderViewport;

void prepareFastTabShaders();

struct GridGeometry {
    QList<FastTabItem> items;
    FastTabGrid grid{};
    RectF panel;
    qreal scale = 1;

    void update(const QList<EffectWindow *> &windows, const Rect &output);
    RectF cell(qsizetype index) const;
    qsizetype hitTest(const QPointF &position) const;
};

// Call after painting the scene on the pointer's output. An undamaged grid is
// a successful no-op; false indicates that the overlay could not be rendered.
[[nodiscard]] bool paintFastTab(const RenderTarget &render_target, const RenderViewport &viewport,
                                const Region &device_region, LogicalOutput *screen,
                                const QList<EffectWindow *> &windows, EffectWindow *selected,
                                const GridGeometry &geometry, qsizetype hovered);
}
