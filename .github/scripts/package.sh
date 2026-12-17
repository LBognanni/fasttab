#!/bin/sh
# Run in each KWin matrix job after the ABI-checked build.
set -eu
mkdir -p zig-out/release
tar -czf "zig-out/release/fasttab-kwin-${FASTTAB_KWIN_VERSION:?}-linux-x86_64.tar.gz" \
    install-wayland.sh src/kwin/shortcuts.py zig-out/wayland/fasttab.so
