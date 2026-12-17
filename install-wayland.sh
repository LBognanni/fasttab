#!/usr/bin/env bash
# Build in the project's KWin dev container, install on the KDE Wayland host.
set -euo pipefail

root=$(cd -- "$(dirname -- "$0")" && pwd)
artifact="$root/zig-out/wayland/fasttab.so"
mode=${1:---install}

die() { echo "FastTab: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null || die "Missing command: $1"; }

case "$mode" in
    --help|-h)
        cat <<'EOF'
Usage: ./install-wayland.sh [option]
  (no option)     Build, install or update, and enable FastTab in KDE Wayland
  --build-only    Build zig-out/wayland/fasttab.so without changing KDE
  --install-only  Install and enable a previously built plugin
  --uninstall     Disable FastTab and remove the system plugin

Run as your normal desktop user. Only system file operations use sudo.
EOF
        exit 0 ;;
    --install|--build-only|--install-only|--uninstall) ;;
    *) die "Unknown option: $mode. See --help." ;;
esac
(( $# <= 1 )) || die "Expected at most one option. See --help."

build() {
    need docker
    docker info >/dev/null || die "Start Docker and check that your user can access it."
    docker build --target kwin -t fasttab-kwin-dev "$root/.devcontainer"
    mkdir -p "$(dirname "$artifact")"
    tmp=$(mktemp -d "$root/zig-out/wayland/build.XXXXXXXX")
    trap 'rm -rf -- "$tmp"' EXIT
    # The build needs neither GPU access nor the host desktop/session sockets.
    docker run --rm --network none -v "$root:/src:ro" -w /src fasttab-kwin-dev bash -ec '
        cmake -S src/kwin -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release >&2
        cmake --build /tmp/build --target fasttab >&2
        cat /tmp/build/plugins/kwin/effects/plugins/fasttab.so
    ' >"$tmp/fasttab.so"
    test -s "$tmp/fasttab.so" || die "Container produced no plugin."
    mv -fT "$tmp/fasttab.so" "$artifact"
    echo "Built $artifact"
}

if [[ $mode == --build-only ]]; then
    build
    exit 0
fi

(( EUID != 0 )) || die "Run without sudo from your KDE session."
need kwriteconfig6
need sudo
if command -v qtpaths6 >/dev/null; then
    plugins=$(qtpaths6 --query QT_INSTALL_PLUGINS)
else
    # KDE neon does not install the Qt development tools by default.
    plugins=/usr/lib/x86_64-linux-gnu/qt6/plugins
fi
[[ $plugins == /* && -d $plugins/kwin ]] || die "Cannot find KWin's Qt 6 plugin directory: $plugins"
dest="$plugins/kwin/effects/plugins/fasttab.so"

effect() {
    qdbus6 org.kde.KWin /Effects "org.kde.kwin.Effects.$1" fasttab
}

if [[ $mode == --uninstall ]]; then
    # Also allow removal from a TTY after a KWin upgrade.
    if [[ ${XDG_SESSION_TYPE:-} == wayland ]] && [[ $(effect isEffectLoaded 2>/dev/null || true) == true ]]; then
        effect unloadEffect
    fi
    kwriteconfig6 --file kwinrc --group Plugins --key fasttabEnabled --delete
    sudo rm -f -- "$dest"
    echo "FastTab removed. KWin's standard switcher is enabled."
    exit 0
fi

[[ ${XDG_SESSION_TYPE:-} == wayland ]] || die "Run from a terminal in KDE Wayland, or use --build-only."
need kwin_wayland
need qdbus6
need ldd
required=$(sed -nE 's/^find_package\(KWin ([0-9.]+) EXACT .*/\1/p' "$root/src/kwin/CMakeLists.txt")
installed=$(kwin_wayland --version | awk '{print $NF}')
running=$(qdbus6 org.kde.KWin /KWin org.kde.KWin.supportInformation |
    sed -n 's/^KWin version: //p') || die "Cannot contact the running KWin session."
[[ -n $required && $installed == "$required" && $running == "$required" ]] ||
    die "Requires KWin $required (installed: $installed, running: ${running:-unknown})."

if [[ $mode == --install ]]; then
    build
fi
[[ -s $artifact ]] || die "Run ./install-wayland.sh --build-only first."
dependencies=$(LC_ALL=C ldd -r "$artifact") || die "Cannot inspect the plugin's dependencies."
if grep -Eq 'not found|undefined symbol' <<<"$dependencies"; then
    grep -E 'not found|undefined symbol' <<<"$dependencies" >&2
    die "The plugin is incompatible with the host libraries."
fi

echo "Installing $dest"
# Replace the inode atomically: KWin may still have the old library mapped.
sudo install -D -m 0755 -- "$artifact" "$dest.new"
sudo mv -fT -- "$dest.new" "$dest"
if [[ $(effect isEffectLoaded) == true ]]; then
    effect unloadEffect
    echo "For updates, sign out and back in if Qt keeps the previous version loaded."
fi
if [[ $(effect loadEffect) != true || $(effect isEffectLoaded) != true ]]; then
    die "KWin could not load FastTab. Check OpenGL compositing or run ./install-wayland.sh --uninstall."
fi
kwriteconfig6 --file kwinrc --group Plugins --key fasttabEnabled true
echo "FastTab is enabled. Hold Alt and press Tab to try it."
echo "For Super+Tab, bind KWin's 'Walk Through Windows of Current Application' in System Settings."
