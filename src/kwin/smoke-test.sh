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
mkdir -m 700 "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME"
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS

dbus-run-session -- bash -eu <<'SESSION'
kwin_wayland --virtual --socket fasttab-test --no-kactivities >"$HOME/kwin.log" 2>&1 &
pid=$!
cleanup() {
    if [ "$?" -ne 0 ]; then tail -60 "$HOME/kwin.log" >&2; fi
    kill "$pid" 2>/dev/null || true
    wait "$pid" || true
}
trap cleanup EXIT

effect() {
    dbus-send --session --print-reply --reply-timeout=3000 --dest=org.kde.KWin /Effects \
        "org.kde.kwin.Effects.$1" string:fasttab
}
for i in {1..100}; do
    kill -0 "$pid"
    if effect isEffectLoaded >/dev/null 2>&1; then break; fi
    sleep 0.1
done
effect isEffectLoaded | grep -q 'boolean false'
dbus-send --session --print-reply --dest=org.kde.KWin /KWin org.kde.KWin.supportInformation |
    grep -E 'Compositing Type:|OpenGL renderer string:'
for cycle in 1 2; do
    effect loadEffect | grep -q 'boolean true'
    effect isEffectLoaded | grep -q 'boolean true'
    effect unloadEffect >/dev/null
    effect isEffectLoaded | grep -q 'boolean false'
    echo "FastTab load/unload cycle $cycle passed"
done
if grep -q 'Failed to find a working output layer configuration' "$HOME/kwin.log"; then
    echo 'KWin loaded the effect but could not render the virtual output.' >&2
    exit 1
fi
SESSION
