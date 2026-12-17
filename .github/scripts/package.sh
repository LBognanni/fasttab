#!/bin/sh
# Run in each KWin matrix job after the ABI-checked build.
set -eu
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
