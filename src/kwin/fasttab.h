// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "renderer.h"
#include <core/rect.h>
#include <effect/effect.h>
#include <KConfigWatcher>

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
    QString debug(const QString &parameter) const override;
    void pointerMotion(PointerMotionEvent *event) override;
    void pointerButton(PointerButtonEvent *event) override;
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
    void updateCursor();
    void updateLayout();
    void handleKey(QKeyEvent *event);
    void moveSelection(int direction);
    void acceptSelection();
    void setHover(qsizetype index);
    void repaintOverlay();
    void removeWindow(EffectWindow *window);
    void watchWindow(EffectWindow *window);

    bool m_tabBoxReferenced = false;
    QElapsedTimer m_firstPaintTimer;
    GridGeometry m_geometry;
    KConfigWatcher::Ptr m_fontConfig;
    CursorOverlay m_cursor;
    ThumbnailFilter m_filter;
    qsizetype m_hovered = -1;
    uint32_t m_pendingShift = 0;
    QMetaObject::Connection m_keyState;
    QList<EffectWindow *> m_windows;
    EffectWindow *m_selected = nullptr;
    QPointer<LogicalOutput> m_screen;
    Rect m_screenGeometry;
    QMetaObject::Connection m_screenGeometryChanged;
};

} // namespace KWin
