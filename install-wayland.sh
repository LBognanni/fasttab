#!/usr/bin/env bash
# Build in the project's KWin dev container, install on the KDE Wayland host.
set -euo pipefail

root=$(cd -- "$(dirname -- "$0")" && pwd)
artifact="$root/zig-out/wayland/fasttab.so"
mode=${1:---install}
kwin_version=${FASTTAB_KWIN_VERSION:-6.8.4}

die() { echo "FastTab: $*" >&2; exit 1; }
need() { command -v "$1" >/dev/null || die "Missing command: $1"; }

case "$mode" in
    --help|-h)
        cat <<'EOF'
Usage: ./install-wayland.sh [option]
  (no option)     Build, install or update, and enable FastTab and Super+Tab
  --build-only    Build zig-out/wayland/fasttab.so (FASTTAB_KWIN_VERSION, default 6.8.4)
  --install-only  Install a previously built plugin and configure Super+Tab
  --uninstall     Disable FastTab and remove the system plugin

Run as your normal desktop user. Only system file operations use sudo.
Super+Tab and Super+Shift+Tab cycle windows of the current application.
EOF
        exit 0 ;;
    --install|--build-only|--install-only|--uninstall) ;;
    *) die "Unknown option: $mode. See --help." ;;
esac
(( $# <= 1 )) || die "Expected at most one option. See --help."

build() {
    need docker
    docker info >/dev/null || die "Start Docker and check that your user can access it."
    local image="fasttab-kwin-dev:$kwin_version"
    docker build --target kwin --build-arg KWIN_VERSION="$kwin_version" -t "$image" "$root/.devcontainer"
    mkdir -p "$(dirname "$artifact")"
    tmp=$(mktemp -d "$root/zig-out/wayland/build.XXXXXXXX")
    trap 'rm -rf -- "$tmp"' EXIT
    # The build needs neither GPU access nor the host desktop/session sockets.
    docker run --rm --network none -v "$root:/src:ro" -w /src -e KWIN_VERSION="$kwin_version" "$image" bash -ec '
        cmake -S src/kwin -B /tmp/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DFASTTAB_KWIN_VERSION="$KWIN_VERSION" >&2
        cmake --build /tmp/build --target fasttab >&2
        cat /tmp/build/plugins/kwin/effects/plugins/fasttab.so
    ' >"$tmp/fasttab.so"
    test -s "$tmp/fasttab.so" || die "Container produced no plugin."
    [[ $(plugin_version "$tmp/fasttab.so") == "$kwin_version" ]] || die "Unexpected KWin plugin ABI."
    mv -fT "$tmp/fasttab.so" "$artifact"
    echo "Built $artifact"
}

plugin_version() {
    # Read the same factory IID that KWin checks, even for a previously built file.
    LC_ALL=C grep -aoE 'org\.kde\.kwin\.EffectPluginFactory[0-9]+\.[0-9]+\.[0-9]+' "$1" |
        sed 's/^.*Factory//' | sort -u
}

if [[ $mode == --build-only ]]; then
    build
    exit 0
fi

(( EUID != 0 )) || die "Run without sudo from your KDE session."
need kwriteconfig6
need sudo
find_plugins() {
    local tool path
    # Arch ships qtpaths6 outside PATH. A different Qt SDK on PATH may also
    # report a valid plugin root that doesn't contain the system KWin plugins.
    for tool in qtpaths6 /usr/lib/qt6/bin/qtpaths6; do
        command -v "$tool" >/dev/null || continue
        path=$("$tool" --query QT_INSTALL_PLUGINS) || continue
        if [[ $path == /* && -d $path/kwin ]]; then
            echo "$path"
            return
        fi
    done
    # Qt development tools are optional on KDE neon and other distributions.
    for path in /usr/lib/qt6/plugins /usr/lib64/qt6/plugins /usr/lib/x86_64-linux-gnu/qt6/plugins; do
        if [[ -d $path/kwin ]]; then
            echo "$path"
            return
        fi
    done
    return 1
}
plugins=$(find_plugins) || die "Cannot find KWin's Qt 6 plugin directory. Check 'qtpaths6 --query QT_INSTALL_PLUGINS' for a directory containing kwin/."
dest="$plugins/kwin/effects/plugins/fasttab.so"
versions="${dest%/*}/.fasttab-builds"

effect() {
    qdbus6 org.kde.KWin /Effects "org.kde.kwin.Effects.$1" fasttab "${@:2}"
}

lock_install() {
    # Serialize the system-wide symlink swap, rollback and cleanup across users.
    exec 9<"$plugins/kwin"
    flock -n 9 || die "Another FastTab installation is in progress."
}

shortcuts() {
    python3 "$root/src/kwin/shortcuts.py" "$1" ||
        echo "FastTab: Could not $1 Super+Tab. Check System Settings → Keyboard → Shortcuts → KWin." >&2
}

if [[ $mode == --uninstall ]]; then
    lock_install
    # Also allow removal from a TTY after a KWin upgrade.
    if [[ ${XDG_SESSION_TYPE:-} == wayland ]] && [[ $(effect isEffectLoaded 2>/dev/null || true) == true ]]; then
        effect unloadEffect
    fi
    if [[ ${XDG_SESSION_TYPE:-} == wayland ]]; then
        shortcuts restore
    fi
    kwriteconfig6 --file kwinrc --group Plugins --key fasttabEnabled --delete
    sudo rm -f -- "$dest"
    sudo rm -rf -- "$versions"
    echo "FastTab removed. KWin's standard switcher is enabled."
    exit 0
fi

[[ ${XDG_SESSION_TYPE:-} == wayland ]] || die "Run from a terminal in KDE Wayland, or use --build-only."
need kwin_wayland
need qdbus6
need ldd
# Even --version tries to set real-time priority. Suppress only that probe's
# permission warning, preserving other diagnostics and KWin's exit status.
installed=$(kwin_wayland --version 2> >(
    sed '/^Failed to gain real time thread priority .*CAP_SYS_NICE.*error: Operation not permitted$/d' >&2
) | awk '{print $NF}')
running=$(qdbus6 org.kde.KWin /KWin org.kde.KWin.supportInformation |
    sed -n 's/^KWin version: //p') || die "Cannot contact the running KWin session."
[[ -n $installed && $running == "$installed" ]] ||
    die "KWin version mismatch (installed: $installed, running: ${running:-unknown}). After an upgrade, sign out and back in before reinstalling."

if [[ $mode == --install ]]; then
    kwin_version=$installed
    build
fi
[[ -s $artifact ]] || die "Run ./install-wayland.sh --build-only first."
required=$(plugin_version "$artifact") || die "Cannot read the plugin's KWin ABI."
[[ $installed == "$required" ]] || die "Requires KWin $required (installed: $installed, running: $running)."
dependencies=$(LC_ALL=C ldd -r "$artifact") || die "Cannot inspect the plugin's dependencies."
if grep -Eq 'not found|undefined symbol' <<<"$dependencies"; then
    grep -E 'not found|undefined symbol' <<<"$dependencies" >&2
    die "The plugin is incompatible with the host libraries."
fi

# Qt caches native modules by canonical path, while KWin derives the effect
# ID from the basename. Change the directory, keeping both names fasttab.so.
lock_install
digest=$(sha256sum <"$artifact")
digest=${digest%% *}
library="$versions/$digest/fasttab.so"
echo "Installing $dest (${digest:0:12})"
sudo install -D -m 0755 -- "$artifact" "$library.new"
staged=$(sha256sum <"$library.new")
if [[ ${staged%% *} != "$digest" ]]; then
    sudo rm -f -- "$library.new"
    die "The build changed during installation. Run the installer again."
fi
sudo mv -fT -- "$library.new" "$library"
was_loaded=$(effect isEffectLoaded)
backup="$versions/previous"
sudo rm -f -- "$backup"
if [[ -e $dest || -L $dest ]]; then
    sudo ln -P -- "$dest" "$backup"
fi
sudo ln -sfT -- "$library" "$versions/current"
sudo mv -fT -- "$versions/current" "$dest"

activate() {
    if [[ $was_loaded == true ]]; then
        effect unloadEffect || return 1
    fi
    [[ $(effect loadEffect) == true && $(effect debug libraryPath) == "$library" ]]
}

if ! activate; then
    if [[ $(effect isEffectLoaded) == true ]]; then
        effect unloadEffect
    fi
    if [[ -e $backup || -L $backup ]]; then
        sudo mv -fT -- "$backup" "$dest"
        if [[ $was_loaded == true ]]; then
            [[ $(effect loadEffect) == true ]] || die "Could not reload the previous FastTab."
        fi
    else
        sudo rm -f -- "$dest"
    fi
    die "KWin did not confirm the new library. Installation reverted. Rebuild with ./install-wayland.sh."
fi
sudo rm -f -- "$backup"
# Unlink obsolete builds only after activation. Existing mappings remain valid.
sudo find "$versions" -mindepth 1 -maxdepth 1 -type d ! -name "$digest" -exec rm -rf -- '{}' +
kwriteconfig6 --file kwinrc --group Plugins --key fasttabEnabled true
echo "FastTab ${digest:0:12} is running. Hold Alt and press Tab to try it."
shortcuts configure
