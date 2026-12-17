#!/bin/sh
# Exercise the piped installer against this build, before a release exists.
set -eu
export RELEASE_DIR="$PWD/zig-out/release"
sandbox=$(mktemp -d)
trap 'rm -rf "$sandbox"' EXIT
export HOME="$sandbox/home" PATH="$sandbox:$PATH" XDG_SESSION_TYPE=x11
cat >"$sandbox/curl" <<'EOF'
#!/bin/sh
set -eu
for url do :; done
case "$url" in
    https://github.com/LBognanni/fasttab/releases/latest/download/*)
        cp "$RELEASE_DIR/${url##*/}" . ;;
    *) exit 1 ;;
esac
EOF
chmod +x "$sandbox/curl"
sh <install.sh
test -x "$HOME/.local/bin/fasttab"
cmp "$HOME/.local/bin/fasttab" "$RELEASE_DIR/fasttab"

# A corrupt download must leave the existing installation intact.
cp "$RELEASE_DIR/SHA256SUMS" "$sandbox/"
echo broken >"$sandbox/fasttab"
if RELEASE_DIR="$sandbox" sh install.sh; then exit 1; fi
cmp "$HOME/.local/bin/fasttab" "$RELEASE_DIR/fasttab"
sh -s -- --uninstall <install.sh
test ! -e "$HOME/.local/bin/fasttab"

# Simulate each compositor and stop at dependency inspection before activation.
cat >"$sandbox/kwin_wayland" <<'EOF'
#!/bin/sh
echo "kwin $TEST_KWIN"
EOF
cat >"$sandbox/qdbus6" <<'EOF'
#!/bin/sh
echo "KWin version: $TEST_KWIN"
EOF
printf '#!/bin/sh\nexit 1\n' >"$sandbox/ldd"
printf '#!/bin/sh\necho "%s"\n' "$sandbox" >"$sandbox/qtpaths6"
mkdir "$sandbox/kwin"
touch "$sandbox/kwriteconfig6" "$sandbox/sudo"
chmod +x "$sandbox/kwin_wayland" "$sandbox/qdbus6" "$sandbox/qtpaths6" "$sandbox/ldd" \
    "$sandbox/kwriteconfig6" "$sandbox/sudo"
export XDG_SESSION_TYPE=wayland
for bundle in "$RELEASE_DIR"/fasttab-kwin-*.tar.gz; do
    version=${bundle##*/fasttab-kwin-}
    if TEST_KWIN=${version%-linux-x86_64.tar.gz} sh install.sh 2>"$sandbox/error"; then exit 1; fi
    grep 'Cannot inspect the plugin' "$sandbox/error"
done
if TEST_KWIN=0.0.0 sh install.sh 2>"$sandbox/error"; then exit 1; fi
grep 'No build for KWin 0.0.0' "$sandbox/error"
