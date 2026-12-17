#!/bin/sh
# Run in each KWin matrix job after the native build.
set -eu
abi=$(LC_ALL=C grep -aoE 'org\.kde\.kwin\.EffectPluginFactory[0-9]+\.[0-9]+\.[0-9]+' \
    zig-out/wayland/fasttab.so | sort -u)
if [ "$abi" != "org.kde.kwin.EffectPluginFactory${FASTTAB_KWIN_VERSION:?}" ]; then
    echo "Expected KWin $FASTTAB_KWIN_VERSION, got plugin IID: $abi" >&2
    exit 1
fi
# AVX-512 instructions can use xmm registers too. Reject EVEX encodings in
# executable code before publishing a plugin that could SIGILL inside KWin.
objdump -dw zig-out/wayland/fasttab.so > zig-out/wayland/disassembly.txt
if grep -m1 -E '^[[:space:]]*[[:xdigit:]]+:[[:space:]]+62 ' zig-out/wayland/disassembly.txt; then
    echo "Unexpected EVEX instruction in the x86-64 KWin release" >&2
    exit 1
fi
mkdir -p zig-out/release
tar -czf "zig-out/release/fasttab-kwin-${FASTTAB_KWIN_VERSION:?}-linux-x86_64.tar.gz" \
    install-wayland.sh src/kwin/shortcuts.py zig-out/wayland/fasttab.so
