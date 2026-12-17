#!/bin/sh
# Run from the repository root after building both backends.
set -eu
mkdir -p zig-out/release
cp zig-out/bin/fasttab zig-out/release/fasttab
tar -czf zig-out/release/fasttab-kwin-linux-x86_64.tar.gz \
    install-wayland.sh src/kwin/CMakeLists.txt src/kwin/shortcuts.py zig-out/wayland/fasttab.so
cd zig-out/release
sha256sum fasttab fasttab-kwin-linux-x86_64.tar.gz > SHA256SUMS
