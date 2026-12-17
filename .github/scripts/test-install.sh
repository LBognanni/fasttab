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

# Stop at the real KWin version gate, before any desktop or system changes.
printf '#!/bin/sh\necho "kwin 0.0.0"\n' >"$sandbox/kwin_wayland"
printf '#!/bin/sh\necho "KWin version: 0.0.0"\n' >"$sandbox/qdbus6"
printf '#!/bin/sh\necho "%s"\n' "$sandbox" >"$sandbox/qtpaths6"
mkdir "$sandbox/kwin"
touch "$sandbox/kwriteconfig6" "$sandbox/sudo"
chmod +x "$sandbox/kwin_wayland" "$sandbox/qdbus6" "$sandbox/qtpaths6" \
    "$sandbox/kwriteconfig6" "$sandbox/sudo"
if XDG_SESSION_TYPE=wayland sh install.sh 2>"$sandbox/error"; then exit 1; fi
grep 'Requires KWin .* (installed: 0.0.0, running: 0.0.0)' "$sandbox/error"
