#!/bin/bash
# Builds PokePark Switch or PokePark Switch 2 on Linux, from your own European disc image.
# Start it in a terminal:  bash build-linux.sh        (bash build-linux.sh --help shows the options)
#
# This part installs Python (only if the system has none that fits) and devkitPro's package manager.
# tools/switch_build.py does the rest: the other tools, the check, the disc image and the build.
cd "$(dirname "$0")" || exit 1

PYTHON_RELEASE="https://github.com/astral-sh/python-build-standalone/releases/download/20260804/cpython-3.12.13%2B20260804"
case "$(uname -m)" in
    x86_64) PYTHON_SHA256="a140c0868258075d160fa0da51ddffd423efbc9dd350695abd33e7ce3ce94352" ;;
    aarch64) PYTHON_SHA256="a8c8e1966602cc605f139d2d21c659252f9fbced1d6fb6a10fbbd59ac1366dc9" ;;
    *) echo "This needs a 64-bit Intel, AMD or Arm processor."; exit 1 ;;
esac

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

as_root() {
    if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi
}

fitting() {
    "$1" -c 'import sys, zipfile, lzma, tomllib; sys.exit(sys.version_info < (3, 11))' >/dev/null 2>&1
}

have_devkitpro() {
    command -v dkp-pacman >/dev/null 2>&1 && return 0
    command -v pacman >/dev/null 2>&1 && pacman -Sl dkp-libs >/dev/null 2>&1
}

if [ -z "$ONLY_LOOKING" ]; then
    echo "PokePark Switch: first what this computer needs."

    missing=""
    for program in curl tar gzip; do
        command -v "$program" >/dev/null 2>&1 || missing="$missing $program"
    done
    if ! have_devkitpro && command -v apt-get >/dev/null 2>&1; then
        command -v wget >/dev/null 2>&1 || missing="$missing wget"
        [ -e /etc/ssl/certs/ca-certificates.crt ] || missing="$missing ca-certificates"
    fi
    if [ -n "$missing" ]; then
        command -v apt-get >/dev/null 2>&1 || stop "Install these with your system's package manager, then start the script again:$missing"
        echo
        echo "These small programs are missing:$missing"
        agree "Install them with apt now?" || stop "Nothing was installed. The build needs them."
        { as_root apt-get update && as_root apt-get install -y $missing; } || stop "Installing them did not work. The lines above say why."
    fi

    if ! have_devkitpro; then
        if ! command -v apt-get >/dev/null 2>&1; then
            stop "The compiler for the Switch comes from devkitPro. On this Linux its package manager has to be set up by hand:
  https://devkitpro.org/wiki/devkitPro_pacman
Do that once, then start this script again."
        fi
        echo
        echo "The compiler for the Switch comes from devkitPro. Its package manager is set up with devkitPro's own script,"
        echo "https://apt.devkitpro.org/install-devkitpro-pacman, which adds devkitPro's source to apt."
        agree "Set it up now?" || stop "Nothing was installed. The build needs devkitPro."
        mkdir -p toolchain/downloads
        wget -q -U "dkp-apt" -O toolchain/downloads/install-devkitpro-pacman https://apt.devkitpro.org/install-devkitpro-pacman ||
            stop "devkitPro's script could not be downloaded. Check the internet connection and start the script again."
        # Its questions ("Do you want to continue?") were answered just now.
        yes 2>/dev/null | as_root bash toolchain/downloads/install-devkitpro-pacman
        rm -f toolchain/downloads/install-devkitpro-pacman
        have_devkitpro || stop "devkitPro's package manager could not be set up. The lines above say why."
        # The package manager looks there for the free space; WSL and small systems have no such file.
        [ -e /etc/mtab ] || as_root ln -s /proc/self/mounts /etc/mtab
    fi
fi

PYTHON=python3
if ! fitting "$PYTHON"; then
    PYTHON=toolchain/python/bin/python3
    if ! fitting "$PYTHON"; then
        echo
        echo "Python 3.11 or newer is missing. One is downloaded into the project's own toolchain folder (30 MB)."
        agree "Download it now?" || stop "Nothing was downloaded. The build needs Python."
        mkdir -p toolchain/downloads
        curl -fL --retry 3 --progress-bar -o toolchain/downloads/python.tar.gz "$PYTHON_RELEASE-$(uname -m)-unknown-linux-gnu-install_only.tar.gz" ||
            stop "Python could not be downloaded. Check the internet connection and start the script again."
        if [ "$(sha256sum toolchain/downloads/python.tar.gz | cut -d ' ' -f 1)" != "$PYTHON_SHA256" ]; then
            rm -f toolchain/downloads/python.tar.gz
            stop "Python did not arrive as expected (wrong checksum), so it was deleted. Start the script again."
        fi
        rm -rf toolchain/python
        tar -xzf toolchain/downloads/python.tar.gz -C toolchain && rm -f toolchain/downloads/python.tar.gz
        fitting "$PYTHON" || stop "The downloaded Python does not run on this system. Install Python 3.11 or newer, then start the script again."
    fi
fi

exec "$PYTHON" tools/switch_build.py "$@"
