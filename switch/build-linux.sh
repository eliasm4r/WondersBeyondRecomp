#!/bin/bash
# Builds PokePark 2 Switch or PokePark Switch 2 on Linux, from your own disc image, European or American.
# Start it in a terminal:  bash switch/build-linux.sh        (bash switch/build-linux.sh --help shows the options)
#
# This part installs Python (only if the system has none that fits) and devkitPro's package manager.
# tools/switch_build.py does the rest: the other tools, the check, the disc image and the build.
cd "$(dirname "$0")/.." || exit 1

PYTHON_RELEASE="https://github.com/astral-sh/python-build-standalone/releases/download/20260804/cpython-3.12.13%2B20260804"
case "$(uname -m)" in
    x86_64) PYTHON_SHA256="a140c0868258075d160fa0da51ddffd423efbc9dd350695abd33e7ce3ce94352" ;;
    aarch64) PYTHON_SHA256="a8c8e1966602cc605f139d2d21c659252f9fbced1d6fb6a10fbbd59ac1366dc9" ;;
    *) echo "This needs a 64-bit Intel, AMD or Arm processor."; exit 1 ;;
esac
DEVKITPRO_KEY="BC26F752D25B92CE272E0F44F7FD5492264BB9D0"

YES=no
ONLY_LOOKING=
for argument in "$@"; do
    case "$argument" in
        --yes) YES=yes ;;
        --help|-h|--check) ONLY_LOOKING=yes ;;
    esac
done
# Set by build-immutable.sh, which asked already.
[ -n "$WP_CONTAINER_FOLDERS" ] && YES=yes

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

# Systems where programs cannot simply be installed: Silverblue, Bazzite and others with ostree, NixOS, openSUSE's, SteamOS.
read_only_system() {
    if [ -e /run/.containerenv ] || [ -e /.dockerenv ]; then return 1; fi
    [ -e /run/ostree-booted ] || [ -e /etc/NIXOS ] || command -v transactional-update >/dev/null 2>&1 || grep -qs '^ID=steamos' /etc/os-release
}

fitting() {
    "$1" -c 'import sys, zipfile, lzma, tomllib; sys.exit(sys.version_info < (3, 11))' >/dev/null 2>&1
}

have_devkitpro() {
    command -v dkp-pacman >/dev/null 2>&1 && return 0
    command -v pacman >/dev/null 2>&1 && pacman -Sl dkp-libs >/dev/null 2>&1
}

# devkitPro's steps for Fedora (https://devkitpro.org/wiki/devkitPro_pacman), with Fedora's own pacman.
set_up_on_fedora() {
    local key=toolchain/downloads/devkitpro.asc settings=/etc/pacman.conf
    as_root dnf install -y pacman || return 1
    mkdir -p toolchain/downloads
    curl -fsSL --retry 3 -o "$key" "https://keyserver.ubuntu.com/pks/lookup?op=get&options=mr&search=0x$DEVKITPRO_KEY" || return 1
    # Only signs the key with exactly this fingerprint, and fails when the download held another one.
    as_root pacman-key --init && as_root pacman-key --add "$key" && as_root pacman-key --lsign-key "$DEVKITPRO_KEY" || return 1
    rm -f "$key"
    as_root pacman -U --needed --noconfirm https://pkg.devkitpro.org/devkitpro-keyring.pkg.tar.zst || return 1
    if ! grep -q '^\[dkp-libs\]' "$settings"; then
        [ -e "$settings.original" ] || as_root cp "$settings" "$settings.original" || return 1
        # Fedora's pacman comes with the sources of Arch Linux, whose packages do not belong on a Fedora system.
        as_root sed -i -e '/^\[core\]/,/^Include/ s/^/#/' -e '/^\[extra\]/,/^Include/ s/^/#/' "$settings" || return 1
        printf '\n[dkp-libs]\nServer = %s\n\n[dkp-linux]\nServer = %s\n' https://pkg.devkitpro.org/packages \
            'https://pkg.devkitpro.org/packages/linux/$arch/' | as_root tee -a "$settings" >/dev/null || return 1
    fi
    as_root pacman -Sy
}

if [ -z "$ONLY_LOOKING" ]; then
    read_only_system && stop "This Linux keeps its system read-only, so nothing can be installed the usual way. Start the script made for that:
  bash switch/build-immutable.sh"

    echo "PokePark 2 for the Switch: first what this computer needs."

    missing=""
    for program in curl tar gzip; do
        command -v "$program" >/dev/null 2>&1 || missing="$missing $program"
    done
    if ! have_devkitpro && command -v apt-get >/dev/null 2>&1; then
        command -v wget >/dev/null 2>&1 || missing="$missing wget"
        [ -e /etc/ssl/certs/ca-certificates.crt ] || missing="$missing ca-certificates"
    fi
    if [ -n "$missing" ]; then
        if command -v apt-get >/dev/null 2>&1; then installer=apt
        elif command -v dnf >/dev/null 2>&1; then installer=dnf
        else stop "Install these with your system's package manager, then start the script again:$missing"
        fi
        echo
        echo "These small programs are missing:$missing"
        agree "Install them with $installer now?" || stop "Nothing was installed. The build needs them."
        if [ "$installer" = apt ]; then as_root apt-get update && as_root apt-get install -y $missing
        else as_root dnf install -y $missing
        fi || stop "Installing them did not work. The lines above say why."
    fi

    if ! have_devkitpro && ! command -v apt-get >/dev/null 2>&1 && command -v dnf >/dev/null 2>&1; then
        echo
        echo "The compiler for the Switch comes from devkitPro. On Fedora its packages are installed with Fedora's pacman program."
        echo "This installs pacman, trusts devkitPro's key and adds devkitPro's two sources to /etc/pacman.conf. The sources of"
        echo "Arch Linux in that file are switched off; the file as it was is kept as /etc/pacman.conf.original."
        agree "Set it up now?" || stop "Nothing was installed. The build needs devkitPro."
        set_up_on_fedora && have_devkitpro || stop "devkitPro's packages could not be set up. The lines above say why. Its own instructions are here:
  https://devkitpro.org/wiki/devkitPro_pacman"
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
