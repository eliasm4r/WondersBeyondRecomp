#!/bin/bash
# Builds PokePark 2 Switch or PokePark Switch 2 on a Mac, from your own disc image, European or American.
# Double-click it, or start it in Terminal:  bash switch/build-macos.command        (--help shows the options)
#
# This part installs Apple's Command Line Tools, devkitPro's package manager and Python.
# tools/switch_build.py does the rest: the other tools, the check, the disc image and the build.
# It has to run with the bash 3.2 that macOS comes with.
cd "$(dirname "$0")/.." || exit 1

PYTHON_RELEASE="https://github.com/astral-sh/python-build-standalone/releases/download/20260804/cpython-3.12.13%2B20260804"
case "$(uname -m)" in
    arm64) PYTHON_KIND=aarch64; PYTHON_SHA256="30f8ac8fc03967ff58d4a32e4882b1f3732e703db404bc1d9c52e22faa7a5dd3" ;;
    x86_64) PYTHON_KIND=x86_64; PYTHON_SHA256="f539edbfdc778dea93a2a9e4e81a4558a163e43079b294439942c1cb6ef75992" ;;
    *) echo "This needs a Mac with an Apple or Intel processor."; exit 1 ;;
esac
DEVKITPRO_URL="https://github.com/devkitPro/pacman/releases/download/v6.0.2/devkitpro-pacman-installer.pkg"
DEVKITPRO_SHA256="da74156211cd3d8664ba7fb95544fbc0a2fbef1dd87b1a6bfafb30d2d446cd30"

YES=no
ONLY_LOOKING=
for argument in "$@"; do
    case "$argument" in
        --yes) YES=yes ;;
        --help|-h|--check) ONLY_LOOKING=yes ;;
    esac
done

stop() {
    printf '\n%s\n' "$1"
    exit 1
}

agree() {
    [ "$YES" = yes ] && return 0
    local answer
    read -r -p "$1 [Y/n] " answer || return 1
    case "$answer" in ""|y|Y|yes|Yes) return 0 ;; *) return 1 ;; esac
}

# download <address> <file> <sha256> <name>
download() {
    mkdir -p toolchain/downloads
    curl -fL --retry 3 --progress-bar -o "$2" "$1" || stop "$4 could not be downloaded. Check the internet connection and start the script again."
    if [ "$(shasum -a 256 "$2" | cut -d ' ' -f 1)" != "$3" ]; then
        rm -f "$2"
        stop "$4 did not arrive as expected (wrong checksum), so it was deleted. Start the script again."
    fi
}

fitting() {
    "$1" -c 'import sys, zipfile, lzma, tomllib; sys.exit(sys.version_info < (3, 11))' >/dev/null 2>&1
}

# Set by devkitPro for new windows only.
PATH="$PATH:/usr/local/bin"
export PATH

if [ -z "$ONLY_LOOKING" ]; then
    echo "PokePark 2 for the Switch: first what this Mac needs."

    if ! xcode-select -p >/dev/null 2>&1; then
        echo
        echo "devkitPro needs Apple's Command Line Tools. A window from Apple opens to install them."
        agree "Open it now?" || stop "Nothing was installed. The build needs the Command Line Tools."
        xcode-select --install >/dev/null 2>&1
        until xcode-select -p >/dev/null 2>&1; do
            read -r -p "Click Install in that window. When it is done, press Enter here. " answer || stop "Start the script again when the Command Line Tools are installed."
        done
    fi

    if ! command -v dkp-pacman >/dev/null 2>&1; then
        echo
        echo "The compiler for the Switch comes from devkitPro. Its package manager (65 MB) is installed in /opt/devkitpro."
        echo "Your Mac asks for your password for this."
        agree "Install it now?" || stop "Nothing was installed. The build needs devkitPro."
        download "$DEVKITPRO_URL" toolchain/downloads/devkitpro-pacman-installer.pkg "$DEVKITPRO_SHA256" "devkitPro's package manager"
        sudo installer -pkg toolchain/downloads/devkitpro-pacman-installer.pkg -target / || stop "devkitPro's package manager could not be installed. The lines above say why."
        rm -f toolchain/downloads/devkitpro-pacman-installer.pkg
        command -v dkp-pacman >/dev/null 2>&1 || stop "devkitPro's package manager is still missing. Restart the Mac, then start the script again."
    fi
fi

# Not a plain "python3" first: without the Command Line Tools that opens a window from Apple.
PYTHON=toolchain/python/bin/python3
if ! fitting "$PYTHON"; then
    if xcode-select -p >/dev/null 2>&1 && fitting python3; then
        PYTHON=python3
    else
        echo
        echo "Python 3.11 or newer is missing. One is downloaded into the project's own toolchain folder (20 MB)."
        agree "Download it now?" || stop "Nothing was downloaded. The build needs Python."
        download "$PYTHON_RELEASE-$PYTHON_KIND-apple-darwin-install_only.tar.gz" toolchain/downloads/python.tar.gz "$PYTHON_SHA256" "Python"
        rm -rf toolchain/python
        tar -xzf toolchain/downloads/python.tar.gz -C toolchain && rm -f toolchain/downloads/python.tar.gz
        fitting "$PYTHON" || stop "The downloaded Python does not run on this Mac. Install Python 3.11 or newer from python.org, then start the script again."
    fi
fi

exec "$PYTHON" tools/switch_build.py "$@"
