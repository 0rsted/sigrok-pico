#!/usr/bin/env bash
# Build / flash / monitor the CYD app with a pinned ESP-IDF.
#
# Usage: build-cyd.sh build
#        build-cyd.sh flash   PORT     (e.g. /dev/ttyUSB0)
#        build-cyd.sh monitor PORT     (exit with Ctrl+])
#        build-cyd.sh menuconfig
#        build-cyd.sh clean
#
# Environment overrides:
#   IDF_VERSION   ESP-IDF tag to fetch (default v5.5.6)
#   IDF_DIR       use an existing ESP-IDF checkout (must already be installed)
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cache=${SIGROK_CYD_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/sigrok-pico-cyd}
idf_version=${IDF_VERSION:-v5.5.6}
idf=${IDF_DIR:-$cache/esp-idf-$idf_version}
action=${1:-build}
port=${2:-}

usage() { sed -n '4,8p' "${BASH_SOURCE[0]}" | sed 's/^# //' >&2; exit 1; }
case $action in
  build|menuconfig|clean) ;;
  flash|monitor) [[ -n $port && -c $port ]] || { echo "Serial port '$port' not found." >&2; usage; } ;;
  *) usage ;;
esac

if [[ ! -f $idf/export.sh ]]; then
  [[ -z ${IDF_DIR:-} ]] || { echo "IDF_DIR=$idf has no export.sh" >&2; exit 1; }
  echo "Fetching ESP-IDF $idf_version into $idf (about 1-2 GB with tools)"
  mkdir -p -- "$(dirname -- "$idf")"
  git clone --depth 1 --branch "$idf_version" --recursive --shallow-submodules \
    https://github.com/espressif/esp-idf.git "$idf"
fi
if [[ -z ${IDF_DIR:-} && ! -f $idf/.cyd-tools-installed ]]; then
  # Installs the Xtensa toolchain and Python environment under ~/.espressif
  (cd "$idf" && ./install.sh esp32)
  touch "$idf/.cyd-tools-installed"
fi

# export.sh is not written for 'set -u'
set +u
# shellcheck disable=SC1091
. "$idf/export.sh" >/dev/null
set -u

cd "$root/cyd_app"
case $action in
  build)
    idf.py build
    echo "Flash with: make cyd-flash CYD_PORT=/dev/ttyUSB0"
    ;;
  flash) idf.py -p "$port" flash ;;
  monitor) idf.py -p "$port" monitor ;;
  menuconfig) idf.py menuconfig ;;
  clean) idf.py fullclean ;;
esac
