#!/usr/bin/env bash
# Exercise plugin discovery and lifetime in a private compositor, not the desktop.
set -euo pipefail

plugins=$(realpath "${1:?Pass the CMake build directory}/plugins")
test -f "$plugins/kwin/effects/plugins/fasttab.so"
export QT_PLUGIN_PATH=$plugins
export QT_FORCE_STDERR_LOGGING=1 LANG=C.UTF-8
export HOME
HOME=$(mktemp -d)
trap 'rm -rf "$HOME"' EXIT
export XDG_RUNTIME_DIR=$HOME/run XDG_CONFIG_HOME=$HOME/.config
export XDG_STATE_HOME=$HOME/.local/state
mkdir -m 700 "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME"
unset WAYLAND_DISPLAY DISPLAY WAYLAND_SOCKET
export DBUS_SESSION_BUS_ADDRESS="unix:path=$XDG_RUNTIME_DIR/bus"
bus_pid=$(dbus-daemon --session --fork --print-pid --address="$DBUS_SESSION_BUS_ADDRESS")
trap 'kill "$bus_pid"; rm -rf "$HOME"' EXIT
if [[ ${2:-} == --integration ]]; then
    export FASTTAB_KWIN_INTEGRATION_TEST=1
    export QT_LOGGING_RULES='fasttab.paint.debug=true;fasttab.kwin.debug=true'
    if [[ ${FASTTAB_FILTER_TEST:-} == 1 ]]; then
        QT_LOGGING_RULES+=';fasttab.filter.debug=true'
    fi
    printf '[TabBox]\nDelayTime=%s\n' "${DELAY_MS:-90}" >"$XDG_CONFIG_HOME/kwinrc"
    export shortcut_helper="$(dirname "$(realpath "$0")")/shortcuts.py"
    cat >"$XDG_CONFIG_HOME/kglobalshortcutsrc" <<'SHORTCUTS'
[kwin]
Overview=Meta+W\tMeta+Tab,Meta+W,Toggle Overview
Walk Through Windows=Alt+Tab,Alt+Tab,Walk Through Windows
Walk Through Windows (Reverse)=Alt+Shift+Tab,Alt+Shift+Tab,Walk Through Windows (Reverse)
SHORTCUTS
fi

bash -eu <<'SESSION'
args=(--output-count "${OUTPUT_COUNT:-1}")
if [[ ${FASTTAB_KWIN_INTEGRATION_TEST:-} == 1 ]]; then
    args+=(--xwayland "env QT_QPA_PLATFORM=xcb \"$QT_PLUGIN_PATH/../tests/fasttab_xclient\"")
fi
kwin_wayland --virtual --socket fasttab-integration --no-kactivities "${args[@]}" >"$HOME/kwin.log" 2>&1 &
pid=$!
cleanup() {
    if [ "$?" -ne 0 ]; then tail -60 "$HOME/kwin.log" >&2; fi
    kill "$pid" 2>/dev/null || true
    wait "$pid" || true
}
trap cleanup EXIT

effect() {
    dbus-send --session --print-reply --reply-timeout=3000 --dest=org.kde.KWin /Effects \
        "org.kde.kwin.Effects.$1" "string:${2:-fasttab}"
}
for i in {1..100}; do
    kill -0 "$pid"
    if effect isEffectLoaded >/dev/null 2>&1; then break; fi
    sleep 0.1
done
effect isEffectLoaded | grep -q 'boolean false'
dbus-send --session --print-reply --dest=org.kde.KWin /KWin org.kde.KWin.supportInformation |
    grep -E 'Compositing Type:|OpenGL renderer string:'
if [[ ${OUTPUT_COUNT:-1} == 2 ]]; then
    QT_QPA_PLATFORM=wayland WAYLAND_DISPLAY=fasttab-integration \
        kscreen-doctor output.Virtual-1.scale.1.25
fi
for cycle in 1 2; do
    effect loadEffect | grep -q 'boolean true'
    effect isEffectLoaded | grep -q 'boolean true'
    effect unloadEffect >/dev/null
    effect isEffectLoaded | grep -q 'boolean false'
    echo "FastTab load/unload cycle $cycle passed"
done
if [[ ${FASTTAB_KWIN_INTEGRATION_TEST:-} == 1 ]]; then
    effect loadEffect | grep -q 'boolean true'
    python3 "$shortcut_helper" configure
    python3 "$shortcut_helper" configure
    for letter in A B; do
        QT_QPA_PLATFORM=wayland WAYLAND_DISPLAY=fasttab-integration \
            kdialog --title "FastTab Test $letter" --msgbox "Test dialog $letter" 2>>"$HOME/clients.log" &
    done
    effect loadEffect fasttab_test_driver | grep -q 'boolean true'
    for i in {1..140}; do
        kill -0 "$pid"
        if grep -q 'FASTTAB INTEGRATION' "$HOME/kwin.log"; then break; fi
        sleep 0.1
    done
    grep 'FASTTAB INTEGRATION PASS' "$HOME/kwin.log"
    grep 'Pointer test outputs:' "$HOME/kwin.log"
    if [[ ${FASTTAB_FILTER_TEST:-} == 1 ]]; then
        grep -m1 'fasttab.filter: Filtered preview' "$HOME/kwin.log"
    fi
    grep 'First grid submitted' "$HOME/kwin.log"
    test "$(grep -c 'First grid submitted' "$HOME/kwin.log")" -eq 6
    test "$(grep -c 'Claimed TabBox mode' "$HOME/kwin.log")" -eq \
         "$(grep -c 'Released TabBox' "$HOME/kwin.log")"
    effect unloadEffect fasttab_test_driver >/dev/null
    effect isEffectLoaded | grep -q 'boolean false'
    python3 "$shortcut_helper" restore | grep 'Restored previous Super+Tab shortcuts'
fi
if grep -q 'Failed to find a working output layer configuration' "$HOME/kwin.log"; then
    echo 'KWin loaded the effect but could not render the virtual output.' >&2
    exit 1
fi
SESSION
