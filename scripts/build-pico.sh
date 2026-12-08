#!/usr/bin/env bash
# Build the sigrok-pico firmware (baseline mode) with the CYD UART host port.
# Output: out/sigrok-pico-cyd.uf2
#
# Environment overrides:
#   PICO_SDK_PATH   use an existing pico-sdk checkout
#   PICO_SDK_TAG    pico-sdk version to fetch (default 2.1.0)
#   HOST_UART       ON/OFF: UART host port on GP0/GP1 (default ON)
#   HOST_UART_BAUD  must match the CYD app setting (default 2000000)
#   A0_DIV, A1_DIV, A2_DIV  analog input divider ratio x100
#                   (defaults 100, 100, 200: A2 has a 1k/1k divider)
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
cache=${SIGROK_CYD_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/sigrok-pico-cyd}
sdk_tag=${PICO_SDK_TAG:-2.1.0}
sdk=${PICO_SDK_PATH:-$cache/pico-sdk-$sdk_tag}
host_uart=${HOST_UART:-ON}
baud=${HOST_UART_BAUD:-2000000}
build="$root/build/pico"
out="$root/out"

for tool in git cmake python3 arm-none-eabi-gcc g++; do
  command -v "$tool" >/dev/null || { echo "Missing $tool: run 'make deps'." >&2; exit 1; }
done

if [[ ! -f $sdk/pico_sdk_init.cmake ]]; then
  echo "Fetching pico-sdk $sdk_tag into $sdk"
  mkdir -p -- "$(dirname -- "$sdk")"
  git clone --depth 1 --branch "$sdk_tag" https://github.com/raspberrypi/pico-sdk.git "$sdk"
  # Only TinyUSB is needed (USB CDC); skip the wireless/BT submodules
  git -C "$sdk" submodule update --init --depth 1 lib/tinyusb
fi

generator=()
command -v ninja >/dev/null && [[ ! -f $build/CMakeCache.txt ]] && generator=(-G Ninja)

# pico-sdk 2.x builds picotool (for UF2 conversion) on first use and caches it
cmake -S "$root/pico_sdk_sigrok" -B "$build" "${generator[@]}" \
  -DPICO_SDK_PATH="$sdk" \
  -DPICO_BOARD=pico \
  -DCMAKE_BUILD_TYPE=Release \
  -DSIGROK_PICO_MODE=0 \
  -DSIGROK_HOST_UART="$host_uart" \
  -DSIGROK_HOST_UART_BAUD="$baud" \
  -DSIGROK_A0_DIV_X100="${A0_DIV:-100}" \
  -DSIGROK_A1_DIV_X100="${A1_DIV:-100}" \
  -DSIGROK_A2_DIV_X100="${A2_DIV:-200}" \
  -DPICOTOOL_FETCH_FROM_GIT_PATH="$cache/picotool"
cmake --build "$build" --parallel

mkdir -p -- "$out"
cp -- "$build/pico_sdk_sigrok.uf2" "$out/sigrok-pico-cyd.uf2"
python3 -I "$root/tools/validate_download.py" uf2 "$out/sigrok-pico-cyd.uf2"
(cd "$out" && sha256sum sigrok-pico-cyd.uf2)
echo "Firmware: $out/sigrok-pico-cyd.uf2 (UART host $host_uart, $baud baud)"
