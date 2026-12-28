#!/bin/bash
set -e
MSYS2_KEY=5F944B027F7FE2091985AA2EFA11531AA0AA7F57
DEVKITPRO_KEY=BC26F752D25B92CE272E0F44F7FD5492264BB9D0
OUNCE_KEY=DFEAE7FA965D1E6C0D41D4D75DB9FDBFA4A4DE29
trap 'gpgconf --homedir /etc/pacman.d/gnupg --kill all; gpgconf --kill all' EXIT

case "$1" in
    update)
        if ! pacman-key --list-keys "$MSYS2_KEY" >/dev/null 2>&1; then
            pacman-key --init
            pacman-key --populate msys2
        fi
        pacman -Syu --noconfirm
        ;;
    packages)
        pacman -S --needed --noconfirm python cmake ninja curl tar
        if ! pacman -Q devkitpro-keyring >/dev/null 2>&1; then
            pacman-key --recv-keys "$DEVKITPRO_KEY" --keyserver keyserver.ubuntu.com
            pacman-key --lsign-key "$DEVKITPRO_KEY"
            pacman -U --noconfirm https://pkg.devkitpro.org/devkitpro-keyring.pkg.tar.zst
        fi
        if ! grep -q '^\[dkp-libs\]' /etc/pacman.conf; then
            printf '\n[dkp-libs]\nServer = https://pkg.devkitpro.org/packages\n\n[dkp-windows]\nServer = https://pkg.devkitpro.org/packages/windows/$arch/\n' >> /etc/pacman.conf
        fi
        pacman -Sy --needed --noconfirm devkitA64 switch-cmake switch-tools switch-mesa libnx deko3d
        ;;
    switch2)
        if ! grep -q '^\[ounce\]' /etc/pacman.conf; then
            curl -fsSL --retry 3 -o /tmp/ounce.gpg https://pkg.ouncebrew.org/ounce.gpg
            pacman-key --add /tmp/ounce.gpg
            pacman-key --lsign-key "$OUNCE_KEY"
            printf '\n[ounce]\nServer = https://pkg.ouncebrew.org\n' >> /etc/pacman.conf
        fi
        pacman -Sy --needed --noconfirm libounce ouncevk
        ;;
esac
