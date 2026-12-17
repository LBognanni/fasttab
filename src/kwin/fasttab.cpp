// SPDX-License-Identifier: GPL-3.0-only

#include "fasttab.h"
#include "renderer.h"

#include <core/output.h>
#include <cursor.h>
#include <cursorsource.h>
#include <dlfcn.h>
#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <input.h>
#include <input_event.h>
#include <linux/input-event-codes.h>

#include <QGuiApplication>
#include <QKeyEvent>
#include <QLoggingCategory>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace KWin
{

Q_LOGGING_CATEGORY(fasttabLog, "fasttab.kwin", QtWarningMsg)
Q_LOGGING_CATEGORY(paintLog, "fasttab.paint", QtWarningMsg)

FastTabEffect::FastTabEffect()
{
    // KWin's internal Qt platform may use a different font from Plasma apps.
    m_fontConfig = KConfigWatcher::create(KSharedConfig::openConfig(QStringLiteral("kdeglobals")));
    connect(m_fontConfig.data(), &KConfigWatcher::configChanged, this,
            [this](const KConfigGroup &group, const QByteArrayList &keys) {
        if (m_tabBoxReferenced && group.name() == QLatin1String("General") && keys.contains("font")) {
            updateLayout();
        }
    });
    connect(effects, &EffectsHandler::tabBoxAdded, this, &FastTabEffect::tabBoxAdded);
    connect(effects, &EffectsHandler::tabBoxUpdated, this, &FastTabEffect::updateTabBox);
    connect(effects, &EffectsHandler::tabBoxKeyEvent, this, &FastTabEffect::handleKey);
    connect(effects, &EffectsHandler::tabBoxClosed, this, &FastTabEffect::releaseTabBox);
    connect(effects, &EffectsHandler::windowClosed, this, [this](EffectWindow *window) {
        disconnect(window, nullptr, this, nullptr);
        removeWindow(window);
    });
    connect(effects, &EffectsHandler::mouseChanged, this, [this](const QPointF &pos, const QPointF &oldPos) {
        if (pos != oldPos) {
            updateScreen();
        }
    });
    connect(effects, &EffectsHandler::screenAdded, this, &FastTabEffect::updateScreen);
    auto *cursors = Cursors::self();
    connect(cursors, &Cursors::positionChanged, this, &FastTabEffect::updateCursor);
    connect(cursors, &Cursors::currentCursorChanged, this, &FastTabEffect::updateCursor);
    connect(cursors, &Cursors::hiddenChanged, this, [this] {
        if (!effects->isCursorHidden()) {
            updateCursor();
        }
    });
    connect(effects, &EffectsHandler::screenRemoved, this, &FastTabEffect::updateScreen);
    connect(effects, &EffectsHandler::screenAboutToLock, this, [this]() {
        if (m_tabBoxReferenced) {
            effects->closeTabBox();
        }
    });
}

FastTabEffect::~FastTabEffect()
{
    releaseTabBox();
}

bool FastTabEffect::supported()
{
    return KWIN_BUILD_TABBOX && effects && effects->isOpenGLCompositing();
}

bool FastTabEffect::isActive() const
{
    return m_tabBoxReferenced && m_screen && !m_windows.isEmpty() && !effects->isScreenLocked();
}

QString FastTabEffect::debug(const QString &parameter) const
{
    if (parameter == QLatin1String("libraryPath")) {
        // Resolve an address in this module, not the mutable installation symlink.
        static const char anchor = 0;
        Dl_info info{};
        if (dladdr(&anchor, &info)) {
            return QString::fromLocal8Bit(info.dli_fname);
        }
        return {};
    }
    return Effect::debug(parameter);
}

bool FastTabEffect::paintScreen(const RenderTarget &renderTarget,
                                const RenderViewport &viewport,
                                int mask,
                                const Region &deviceRegion,
                                LogicalOutput *screen)
{
    if (!Effect::paintScreen(renderTarget, viewport, mask, deviceRegion, screen)) {
        return false;
    }
    if (isActive() && screen == m_screen) {
        const bool painted = paintFastTab(renderTarget, viewport, deviceRegion, screen, m_windows,
                                          m_selected, m_geometry, m_hovered, m_filter, m_cursor);
        if (painted && m_firstPaintTimer.isValid() && !deviceRegion.isEmpty()) {
            // CPU-side submission only. Never stall the GPU for a timestamp.
            const auto elapsed = m_firstPaintTimer.nsecsElapsed();
            m_firstPaintTimer.invalidate();
            qCDebug(paintLog) << "First grid submitted:" << elapsed << "ns, windows:" << m_windows.size();
        }
        return painted;
    }
    return true;
}

void FastTabEffect::tabBoxAdded(int mode)
{
    if ((mode != TabBoxWindowsMode && mode != TabBoxCurrentAppWindowsMode)
        || m_tabBoxReferenced || effects->isScreenLocked()
        || !effects->screenAt(effects->cursorPos().toPoint())) {
        return;
    }

    if (paintLog().isDebugEnabled()) {
        m_firstPaintTimer.start();
    }
    const auto windows = effects->currentTabBoxWindowList();
    if (std::none_of(windows.cbegin(), windows.cend(), [](const EffectWindow *window) {
            return window && !window->isDeleted();
        })) {
        return;
    }

    // TabBox checks the reference count as soon as tabBoxAdded() returns.
    effects->refTabBox();
    m_tabBoxReferenced = true;
    qCDebug(fasttabLog) << "Claimed TabBox mode" << mode;
    // TabBox forwards presses only. Observe releases during our gesture so a
    // standalone Shift tap works without replaying KWin's own Shift+Tab.
    m_keyState = connect(input(), &InputRedirection::keyStateChanged, this,
                         [this](uint32_t code, KeyboardKeyState state) {
        if (state == KeyboardKeyState::Pressed) {
            setHover(-1);
            m_pendingShift = (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) ? code : 0;
        } else if (state == KeyboardKeyState::Released && code == m_pendingShift && m_pendingShift) {
            m_pendingShift = 0;
            moveSelection(0);
        }
    });
    effects->startMouseInterception(this, Qt::ArrowCursor);
    updateTabBox();
    updateScreen();
}

void FastTabEffect::handleKey(QKeyEvent *event)
{
    if (!isActive() || event->type() != QEvent::KeyPress) {
        return;
    }
    switch (event->key()) {
    case Qt::Key_Left: moveSelection(0); break;
    case Qt::Key_Right: moveSelection(1); break;
    case Qt::Key_Up: moveSelection(2); break;
    case Qt::Key_Down: moveSelection(3); break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        acceptSelection();
        break;
    }
}

void FastTabEffect::moveSelection(int direction)
{
    const auto index = m_windows.indexOf(m_selected);
    if (index >= 0) {
        const auto next = fasttab_move(index, m_geometry.grid.columns, m_windows.size(), direction);
        effects->setTabBoxWindow(m_windows.at(next));
    }
}

void FastTabEffect::acceptSelection()
{
    QPointer<EffectWindow> selected = m_selected;
    if (!isActive() || !selected) {
        return;
    }
    // closeTabBox() only dismisses the UI; unlike modifier release it does not activate.
    effects->closeTabBox();
    if (selected && !selected->isDeleted() && !effects->isScreenLocked()) {
        effects->activateWindow(selected);
    }
}

void FastTabEffect::setHover(qsizetype index)
{
    if (m_hovered != index) {
        m_hovered = index;
        effects->defineCursor(index < 0 ? Qt::ArrowCursor : Qt::PointingHandCursor);
        repaintOverlay();
    }
}

void FastTabEffect::pointerMotion(PointerMotionEvent *event)
{
    if (isActive() && !event->warp && !event->delta.isNull()) {
        updateScreen();
        setHover(m_geometry.hitTest(event->position));
    }
}

void FastTabEffect::pointerButton(PointerButtonEvent *event)
{
    if (!isActive() || event->button != Qt::LeftButton || event->state != PointerButtonState::Pressed) {
        return;
    }
    const auto index = m_geometry.hitTest(event->position);
    if (index >= 0) {
        QPointer<EffectWindow> target = m_windows.at(index);
        effects->setTabBoxWindow(target);
        // Do not remove this effect from KWin's pointer dispatch list during iteration.
        QMetaObject::invokeMethod(this, [this, target] {
            if (target && target == m_selected) {
                acceptSelection();
            }
        }, Qt::QueuedConnection);
    }
}

void FastTabEffect::updateTabBox()
{
    if (!m_tabBoxReferenced) {
        return;
    }

    auto windows = effects->currentTabBoxWindowList();
    windows.removeIf([](const EffectWindow *window) {
        return !window || window->isDeleted();
    });
    EffectWindow *selected = effects->currentTabBoxWindow();
    if (!windows.contains(selected)) {
        selected = nullptr;
    }
    if (windows != m_windows) {
        for (EffectWindow *window : std::as_const(m_windows)) {
            if (!windows.contains(window)) {
                disconnect(window, nullptr, this, nullptr);
            }
        }
        for (EffectWindow *window : std::as_const(windows)) {
            if (!m_windows.contains(window)) {
                watchWindow(window);
            }
        }
        m_windows = std::move(windows);
        updateLayout();
    } else if (selected == m_selected) {
        return;
    }
    m_selected = selected;

    if (fasttabLog().isDebugEnabled()) {
        QList<QUuid> orderedIds;
        orderedIds.reserve(m_windows.size());
        for (const auto *window : std::as_const(m_windows)) {
            orderedIds.append(window->internalId());
        }
        qCDebug(fasttabLog) << "TabBox order:" << orderedIds
                           << "selected:" << (selected ? selected->internalId() : QUuid());
    }
    repaintOverlay();
}

void FastTabEffect::releaseTabBox()
{
    if (!m_tabBoxReferenced) {
        return;
    }

    m_tabBoxReferenced = false;
    updateCursor();
    disconnect(m_keyState);
    m_pendingShift = 0;
    m_hovered = -1;
    effects->stopMouseInterception(this);
    m_firstPaintTimer.invalidate();
    effects->unrefTabBox();
    for (EffectWindow *window : std::as_const(m_windows)) {
        disconnect(window, nullptr, this, nullptr);
    }
    m_windows.clear();
    m_geometry = {};
    m_selected = nullptr;
    disconnect(m_screenGeometryChanged);
    repaintOverlay();
    m_screen.clear();
    m_screenGeometry = Rect();
    qCDebug(fasttabLog) << "Released TabBox";
}

void FastTabEffect::updateScreen()
{
    if (!m_tabBoxReferenced) {
        return;
    }

    LogicalOutput *screen = effects->screenAt(effects->cursorPos().toPoint());
    const Rect geometry = screen ? screen->geometry() : Rect();
    if (m_screen == screen && m_screenGeometry == geometry) {
        return;
    }

    repaintOverlay(); // Erase the grid on the old output or at its old position.
    if (m_screen != screen) {
        disconnect(m_screenGeometryChanged);
        m_screen = screen;
        if (screen) {
            m_screenGeometryChanged =
                connect(screen, &LogicalOutput::geometryChanged, this, &FastTabEffect::updateScreen);
        }
    }
    m_screenGeometry = geometry;
    updateLayout();
}

void FastTabEffect::updateLayout()
{
    const auto general = m_fontConfig->config()->group(QStringLiteral("General"));
    m_geometry.update(m_windows, m_screenGeometry, general.readEntry("font", QGuiApplication::font()));
    setHover(-1);
    updateCursor();
    repaintOverlay();
}

void FastTabEffect::updateCursor()
{
    // KWin composites its software cursor before paintScreen returns. Take
    // over only while the themed pointer overlaps our post-scene overlay.
    const bool owned = !m_cursor.image.isNull();
    if (!owned && (!isActive() || effects->isCursorHidden())) {
        return;
    }
    auto *cursors = Cursors::self();
    auto *mouse = cursors->mouse();
    const auto bounds = mouse->geometry();
    auto *shape = qobject_cast<ShapeCursorSource *>(mouse->source());
    if (owned) {
        effects->addRepaint(m_cursor.bounds);
    }
    if (isActive() && cursors->currentCursor() == mouse && shape && !shape->image().isNull()
        && bounds.intersects(m_geometry.panel)) {
        m_cursor = {bounds, shape->image()};
        if (!owned) {
            effects->hideCursor();
        }
        effects->addRepaint(bounds);
    } else if (owned) {
        m_cursor = {};
        effects->showCursor();
    }
}

void FastTabEffect::repaintOverlay()
{
    if (!m_screenGeometry.isEmpty()) {
        effects->addRepaint(m_screenGeometry);
    }
}

void FastTabEffect::removeWindow(EffectWindow *window)
{
    if (!m_windows.removeOne(window)) {
        return;
    }
    if (m_selected == window) {
        m_selected = nullptr;
    }
    updateLayout();
}

void FastTabEffect::watchWindow(EffectWindow *window)
{
    // The model owns the windows. Never keep a closed window alive for a preview.
    connect(window, &QObject::destroyed, this, [this, window]() {
        removeWindow(window);
    });
    connect(window, &EffectWindow::windowDamaged, this, &FastTabEffect::repaintOverlay);
    connect(window, &EffectWindow::windowFrameGeometryChanged, this, &FastTabEffect::updateLayout);
    connect(window, &EffectWindow::minimizedChanged, this, &FastTabEffect::repaintOverlay);
}

KWIN_EFFECT_FACTORY_SUPPORTED_ENABLED(FastTabEffect,
                                      "metadata.json",
                                      return FastTabEffect::supported();,
                                      return false;)

} // namespace KWin

#include "fasttab.moc"
