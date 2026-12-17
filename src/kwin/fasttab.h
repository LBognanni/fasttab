// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <core/rect.h>
#include <effect/effect.h>

#include <QElapsedTimer>
#include <QList>
#include <QPointer>

namespace KWin
{

class FastTabEffect final : public Effect
{
public:
    FastTabEffect();
    ~FastTabEffect() override;

    static bool supported();

    bool isActive() const override;
    bool paintScreen(const RenderTarget &renderTarget,
                     const RenderViewport &viewport,
                     int mask,
                     const Region &deviceRegion,
                     LogicalOutput *screen) override;

private:
    void tabBoxAdded(int mode);
    void updateTabBox();
    void releaseTabBox();
    void updateScreen();
    void repaintOverlay();
    void removeWindow(EffectWindow *window);
    void watchWindow(EffectWindow *window);

    bool m_tabBoxReferenced = false;
    QElapsedTimer m_firstPaintTimer;
    QList<EffectWindow *> m_windows;
    EffectWindow *m_selected = nullptr;
    QPointer<LogicalOutput> m_screen;
    Rect m_screenGeometry;
    QMetaObject::Connection m_screenGeometryChanged;
};

} // namespace KWin
