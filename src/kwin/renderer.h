// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QList>

namespace KWin
{
class EffectWindow;
class LogicalOutput;
class Region;
class RenderTarget;
class RenderViewport;

void prepareFastTabShaders();

// Call after painting the scene on the pointer's output. An undamaged grid is
// a successful no-op; false indicates that the overlay could not be rendered.
[[nodiscard]] bool paintFastTab(const RenderTarget &render_target, const RenderViewport &viewport,
                                const Region &device_region, LogicalOutput *screen,
                                const QList<EffectWindow *> &windows, EffectWindow *selected);
}
