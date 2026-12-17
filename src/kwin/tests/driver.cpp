// SPDX-License-Identifier: GPL-3.0-only

#include <core/inputdevice.h>
#include <core/outputbackend.h>
#include <effect/effect.h>
#include <effect/effecthandler.h>
#include <effect/effectwindow.h>
#include <keyboard_input.h>
#include <main.h>
#include <wayland/seat.h>
#include <wayland_server.h>

#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTimer>
#include <QUuid>

#include <chrono>
#include <linux/input-event-codes.h>
#include <unistd.h>

namespace KWin
{

namespace
{
const QString socketName = QStringLiteral("fasttab-integration");
const QString fastTabId = QStringLiteral("fasttab");
const QSet<QString> clientTitles{
    QStringLiteral("FastTab Test A"),
    QStringLiteral("FastTab Test B"),
    QStringLiteral("FastTab Test C"),
};
constexpr auto minimumVisibleMs = 300;
constexpr auto stepTimeoutMs = 5000;

QUuid id(const EffectWindow *window)
{
    return window ? window->internalId() : QUuid{};
}

bool hasKeyboardFocus(const QUuid &expected)
{
    const auto window = effects->activeWindow();
    return window && id(window) == expected && window->surface()
        && waylandServer()->seat()->focusedKeyboardSurface() == window->surface();
}
}

class FastTabTestDriver : public Effect
{
public:
    static bool supported()
    {
        const auto backend = kwinApp()->outputBackend();
        const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
        const auto bus = qEnvironmentVariable("DBUS_SESSION_BUS_ADDRESS");
        const QFileInfo runtimeInfo(runtime);
        constexpr auto publicPermissions = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup
            | QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        return KWIN_BUILD_TABBOX && KWIN_BUILD_GLOBALSHORTCUTS
            && qEnvironmentVariable("FASTTAB_KWIN_INTEGRATION_TEST") == QStringLiteral("1")
            && (QFileInfo::exists(QStringLiteral("/.dockerenv"))
                || QFileInfo::exists(QStringLiteral("/run/.containerenv")))
            && backend && backend->inherits("KWin::VirtualBackend")
            && QCoreApplication::arguments().contains(QStringLiteral("--virtual"))
            && waylandServer() && waylandServer()->socketName() == socketName
            && runtime == qEnvironmentVariable("HOME") + QStringLiteral("/run")
            && runtimeInfo.isDir() && !runtimeInfo.isSymLink() && runtimeInfo.ownerId() == getuid()
            && !(runtimeInfo.permissions() & publicPermissions)
            && bus.section(u',', 0, 0) == QStringLiteral("unix:path=") + runtime + QStringLiteral("/bus")
            && !bus.contains(u';');
    }

    FastTabTestDriver()
    {
        connect(effects, &EffectsHandler::tabBoxAdded, this, [this](int mode) {
            ++m_opened;
            m_mode = mode;
            m_shownAt = m_clock.elapsed();
        });
        connect(effects, &EffectsHandler::tabBoxClosed, this, [this] {
            ++m_closed;
        });
        connect(effects, &EffectsHandler::windowActivated, this, [this] {
            ++m_activations;
        });
        connect(&m_timer, &QTimer::timeout, this, &FastTabTestDriver::advance);
        m_clock.start();
        m_timer.start(20);
    }

    ~FastTabTestDriver() override
    {
        cancelHeldGesture();
    }

    bool isActive() const override
    {
        return false;
    }

private:
    enum class Step {
        WaitingForClients,
        HoldingForCommit,
        CheckingCommit,
        HoldingForCancel,
        CheckingCancel,
        CheckingQuickSwitch,
        HoldingForClose,
        WaitingForRemoval,
        CheckingRemoval,
        HoldingStockSwitcher,
        CheckingStockCancel,
    };

    void key(uint32_t code, KeyboardKeyState state)
    {
        const auto now = std::chrono::steady_clock::now().time_since_epoch();
        input()->keyboard()->processKey(
            code, state, std::chrono::duration_cast<std::chrono::microseconds>(now));
    }

    void tap(uint32_t code)
    {
        key(code, KeyboardKeyState::Pressed);
        key(code, KeyboardKeyState::Released);
    }

    void startGesture(Step step)
    {
        next(step);
        m_altHeld = true;
        key(KEY_LEFTALT, KeyboardKeyState::Pressed);
        tap(KEY_TAB);
    }

    void releaseAlt()
    {
        if (m_altHeld) {
            m_altHeld = false;
            key(KEY_LEFTALT, KeyboardKeyState::Released);
        }
    }

    void next(Step step)
    {
        m_step = step;
        m_clock.restart();
    }

    void cancelHeldGesture()
    {
        if (m_altHeld && m_opened > m_closed) {
            tap(KEY_ESC);
        }
        releaseAlt();
    }

    void fail(const char *reason)
    {
        m_timer.stop();
        qWarning() << "FASTTAB INTEGRATION FAIL:" << reason
                   << "(step" << static_cast<int>(m_step) << ", opens" << m_opened
                   << ", closes" << m_closed << ", activations" << m_activations << ')';
        cancelHeldGesture();
    }

    void waitForClients()
    {
        if (!effects->isEffectLoaded(fastTabId)) {
            fail("load fasttab before the test driver");
            return;
        }

        QSet<QString> titles;
        QSet<QUuid> clients;
        for (const auto window : effects->stackingOrder()) {
            const bool expectedBackend = window->caption() == QStringLiteral("FastTab Test C")
                ? window->isX11Client() : window->isWaylandClient();
            if (!window->isDeleted() && expectedBackend && window->surface()
                && clientTitles.contains(window->caption())) {
                titles.insert(window->caption());
                clients.insert(id(window));
            }
        }
        const auto active = id(effects->activeWindow());
        if (titles != clientTitles || clients.size() != 3
            || !clients.contains(active) || !hasKeyboardFocus(active)) {
            return;
        }
        if (effects->isScreenLocked() || effects->isEffectActive(fastTabId)
            || !input()->keyboard()->pressedKeys().isEmpty()) {
            fail("expected an unlocked session with no switcher or keys held");
            return;
        }

        // Keep first-open measurements separate from application startup animations.
        if (!m_clientsReady.isValid()) {
            m_clientsReady.start();
            return;
        }
        if (m_clientsReady.elapsed() < 500) {
            return;
        }
        m_clients = clients;
        m_original = active;
        m_activations = 0;
        startGesture(Step::HoldingForCommit);
    }

    void checkOpenGesture(bool cancel)
    {
        const auto expectedOpen = cancel ? 2 : 1;
        if (m_opened < expectedOpen || m_clock.elapsed() - m_shownAt < minimumVisibleMs) {
            return;
        }
        const auto original = cancel ? m_committed : m_original;
        if (m_opened != expectedOpen || m_closed != expectedOpen - 1 || m_mode != TabBoxWindowsMode
            || !effects->isEffectActive(fastTabId) || id(effects->activeWindow()) != original
            || m_activations != (cancel ? 1 : 0)) {
            fail("expected one primary FastTab session with unchanged active window");
            return;
        }

        QList<QUuid> order;
        for (const auto window : effects->currentTabBoxWindowList()) {
            order.append(id(window));
        }
        if (order.size() != 3 || QSet<QUuid>(order.cbegin(), order.cend()) != m_clients) {
            fail("TabBox does not contain exactly the three test dialogs");
            return;
        }

        const auto initialIndex = order.indexOf(original);
        const auto nextWindow = order[(initialIndex + 1) % order.size()];
        if (id(effects->currentTabBoxWindow()) != nextWindow) {
            fail("Alt+Tab did not select the next dialog");
            return;
        }
        if (cancel) {
            tap(KEY_ESC);
            if (m_closed != 2 || effects->isEffectActive(fastTabId)) {
                fail("Escape did not close FastTab while Alt was held");
                return;
            }
            releaseAlt();
            next(Step::CheckingCancel);
            return;
        }

        tap(KEY_TAB);
        if (id(effects->currentTabBoxWindow()) != order[(initialIndex + 2) % order.size()]) {
            fail("Tab did not advance to the third dialog");
            return;
        }
        key(KEY_LEFTSHIFT, KeyboardKeyState::Pressed);
        tap(KEY_TAB);
        key(KEY_LEFTSHIFT, KeyboardKeyState::Released);
        if (id(effects->currentTabBoxWindow()) != nextWindow || m_activations != 0) {
            fail("Shift+Tab did not reverse selection without activating a dialog");
            return;
        }
        m_committed = nextWindow;
        releaseAlt();
        next(Step::CheckingCommit);
    }

    void advance()
    {
        if (m_clock.elapsed() >= stepTimeoutMs) {
            fail("timed out waiting for test clients, TabBox, or keyboard focus");
            return;
        }
        switch (m_step) {
        case Step::WaitingForClients:
            waitForClients();
            break;
        case Step::HoldingForCommit:
            checkOpenGesture(false);
            break;
        case Step::CheckingCommit:
            if (!hasKeyboardFocus(m_committed)) {
                return;
            }
            if (m_closed != 1 || m_opened != 1 || m_activations != 1
                || effects->isEffectActive(fastTabId)) {
                fail("Alt release did not close FastTab and activate the selection exactly once");
                return;
            }
            startGesture(Step::HoldingForCancel);
            break;
        case Step::HoldingForCancel:
            checkOpenGesture(true);
            break;
        case Step::CheckingCancel:
            // Give any queued activation after Escape or Alt release time to arrive.
            if (m_clock.elapsed() < 100) {
                return;
            }
            if (!hasKeyboardFocus(m_committed) || m_closed != 2 || m_opened != 2
                || m_activations != 1 || effects->isEffectActive(fastTabId)
                || !input()->keyboard()->pressedKeys().isEmpty()) {
                fail("Escape did not preserve the original keyboard focus");
                return;
            }
            startGesture(Step::CheckingQuickSwitch);
            releaseAlt();
            break;
        case Step::CheckingQuickSwitch:
            // With the default delay the switcher need never become visible.
            if (!hasKeyboardFocus(m_original) || m_clock.elapsed() < 150) {
                return;
            }
            if (m_activations != 2 || m_opened != m_closed || effects->isEffectActive(fastTabId)) {
                fail("rapid Alt+Tab left a delayed switcher or committed twice");
                return;
            }
            startGesture(Step::HoldingForClose);
            break;
        case Step::HoldingForClose:
            if (!effects->isEffectActive(fastTabId) || m_clock.elapsed() - m_shownAt < minimumVisibleMs) {
                return;
            }
            if (auto *target = effects->currentTabBoxWindow(); id(target) == m_committed) {
                next(Step::WaitingForRemoval);
                target->closeWindow();
            } else {
                fail("unexpected selection before close");
            }
            break;
        case Step::WaitingForRemoval: {
            const auto windows = effects->currentTabBoxWindowList();
            if (windows.size() != 2 || !effects->currentTabBoxWindow()) {
                return;
            }
            for (const auto *window : windows) {
                if (id(window) == m_committed) {
                    fail("closed dialog remained in the switcher");
                    return;
                }
            }
            if (!effects->isEffectActive(fastTabId) || !windows.contains(effects->currentTabBoxWindow())) {
                fail("no valid selection after closing a dialog");
                return;
            }
            cancelHeldGesture();
            next(Step::CheckingRemoval);
            break;
        }
        case Step::CheckingRemoval:
            if (!hasKeyboardFocus(m_original) || m_clock.elapsed() < 100) {
                return;
            }
            if (m_opened != m_closed || effects->isEffectActive(fastTabId)
                || !input()->keyboard()->pressedKeys().isEmpty()) {
                fail("switcher or keys remained active after window removal");
                return;
            }
            effects->unloadEffect(fastTabId);
            startGesture(Step::HoldingStockSwitcher);
            break;
        case Step::HoldingStockSwitcher:
            if (m_opened == m_closed || m_clock.elapsed() - m_shownAt < minimumVisibleMs) {
                return;
            }
            if (effects->isEffectLoaded(fastTabId) || !effects->currentTabBoxWindow()) {
                fail("stock switcher did not take over after unloading FastTab");
                return;
            }
            for (const auto *window : effects->stackingOrder()) {
                if (window->internalWindow() && !window->isDeleted()) {
                    cancelHeldGesture();
                    next(Step::CheckingStockCancel);
                    return;
                }
            }
            break;
        case Step::CheckingStockCancel:
            if (!hasKeyboardFocus(m_original) || m_opened != m_closed) {
                return;
            }
            m_timer.stop();
            qInfo("FASTTAB INTEGRATION PASS: forward, reverse, commit, cancel, quick switch, close mid-gesture, stock fallback");
            break;
        }
    }

    QTimer m_timer;
    QElapsedTimer m_clock;
    QElapsedTimer m_clientsReady;
    Step m_step = Step::WaitingForClients;
    QSet<QUuid> m_clients;
    QUuid m_original;
    QUuid m_committed;
    qint64 m_shownAt = 0;
    int m_mode = -1;
    int m_opened = 0;
    int m_closed = 0;
    int m_activations = 0;
    bool m_altHeld = false;
};

KWIN_EFFECT_FACTORY_SUPPORTED_ENABLED(FastTabTestDriver,
                                      "metadata.json",
                                      return FastTabTestDriver::supported();,
                                      return false;)

} // namespace KWin

#include "driver.moc"
