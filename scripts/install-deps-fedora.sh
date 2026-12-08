#!/usr/bin/env bash
# Fedora packages needed to build the Pico firmware and the CYD app.
# ESP-IDF itself (and its Xtensa toolchain) is fetched by build-cyd.sh.
set -euo pipefail
[[ $EUID -ne 0 ]] || { echo 'Run as your normal user; sudo is used for dnf only.' >&2; exit 1; }
[[ -r /etc/fedora-release ]] || { echo 'This script targets Fedora.' >&2; exit 1; }
if [[ -e /run/ostree-booted ]]; then
  echo 'Fedora Atomic: install the packages below in a toolbox instead.' >&2
fi
pkgs=(
  # common
  git cmake ninja-build python3 gcc gcc-c++ make
  # Pico firmware (pico-sdk) toolchain
  arm-none-eabi-gcc-cs arm-none-eabi-gcc-cs-c++ arm-none-eabi-newlib
  # ESP-IDF prerequisites
  flex bison gperf ccache dfu-util libusb1
)
if [[ -e /run/ostree-booted ]]; then
  printf '%s\n' "${pkgs[@]}" | grep -v '^#'
  exit 1
fi
sudo dnf install -y "${pkgs[@]}"
echo 'Done. Flashing the CYD needs serial access: see "Serial port access" in docs/GUIDE.md.'
