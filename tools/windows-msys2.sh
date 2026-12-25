#!/bin/bash
# The part of the Windows build that runs in devkitPro's MSYS2. Started by build-windows.ps1.
export DEVKITPRO=/opt/devkitpro DEVKITA64=/opt/devkitpro/devkitA64

case "$1" in
    has-tools)
        for program in python3 cmake ninja curl tar; do
            [ -x "/usr/bin/$program" ] || exit 1
        done
        /usr/bin/python3 -c 'import sys, lzma, tomllib' 2>/dev/null
        ;;
    update)
        pacman -Syu --noconfirm
        ;;
    install-tools)
        pacman -S --needed --noconfirm python cmake ninja curl tar
        ;;
    build)
        shift
        exec /usr/bin/python3 "$(dirname "$(cygpath -u "$0")")/switch_build.py" "$@"
        ;;
esac
