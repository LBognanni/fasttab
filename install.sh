#!/bin/sh
# POSIX sh entry point for the prebuilt Linux releases.
set -eu

die() {
    echo "FastTab: $*" >&2
    exit 1
}

download() {
    curl -qfsSL --proto '=https' --retry 3 -o "$1" \
        "https://github.com/LBognanni/fasttab/releases/latest/download/$1" ||
        die "Could not download $1 from the latest GitHub release."
}

main() {
    case "${1:-}" in
        '') mode=--install-only ;;
        --uninstall) mode=--uninstall ;;
        --help|-h) echo "Usage: sh install.sh [--uninstall]"; return ;;
        *) die "Usage: sh install.sh [--uninstall]" ;;
    esac
    [ "$#" -le 1 ] || die "Expected at most one argument."
    [ "$(id -u)" != 0 ] || die "Run as your normal desktop user, without sudo."
    [ "$(uname -sm)" = 'Linux x86_64' ] || die "Prebuilt releases require Linux x86-64."

    case "${XDG_SESSION_TYPE:-}" in
        wayland) asset=fasttab-kwin-linux-x86_64.tar.gz ;;
        x11)
            asset=fasttab
            bin="$HOME/.local/bin"
            if [ "$mode" = --uninstall ]; then
                rm -f -- "$bin/fasttab"
                echo "Removed $bin/fasttab."
                return
            fi ;;
        *) die "Run from a terminal in an X11 or KDE Wayland session." ;;
    esac

    tmp=$(mktemp -d)
    tmp=$(realpath "$tmp")
    trap 'rm -rf -- "$tmp"' EXIT
    trap 'exit 1' HUP INT TERM
    cd "$tmp"
    echo "Downloading $asset..."
    download SHA256SUMS
    download "$asset"
    expected=$(awk -v file="$asset" '$2 == file {print $1}' SHA256SUMS)
    actual=$(sha256sum "$asset")
    [ "$expected" = "${actual%% *}" ] || die "Missing or incorrect checksum for $asset."

    if [ "$asset" = fasttab ]; then
        mkdir -p "$bin"
        # Swap the file atomically even when the old daemon is running.
        staged=$(mktemp "$bin/.fasttab.XXXXXXXX")
        trap 'rm -f -- "$staged"; rm -rf -- "$tmp"' EXIT
        install -m 0755 fasttab "$staged"
        mv -fT "$staged" "$bin/fasttab"
        echo "Installed $bin/fasttab. Start or restart it with:"
        echo "  \"$bin/fasttab\" daemon --replace &"
    else
        tar -xzf "$asset"
        bash ./install-wayland.sh "$mode"
    fi
}

# Parse the entire installer before starting when piped into sh.
main "$@"
