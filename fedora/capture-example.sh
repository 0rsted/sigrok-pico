#!/usr/bin/env bash
set -euo pipefail
[[ $# -ge 1 && $# -le 2 && $1 =~ ^/dev/ttyACM[0-9]+$ && -c $1 ]] || {
  echo 'Usage: bash capture-example.sh /dev/ttyACM0 [output.sr]' >&2; exit 1;
}
output=${2:-pico-capture.sr}
[[ ! -e $output ]] || { echo "Refusing to overwrite $output" >&2; exit 1; }
"$HOME/.local/bin/pico-sigrok-cli" \
  -d "raspberrypi-pico:conn=$1:serialcomm=115200/flow=0" \
  --config samplerate=1000000 --channels D2,D3,D4,D5 \
  --samples 20000 --output-file "$output"
printf 'Saved capture: %s\nOpen it using PulseView File > Open.\n' "$output"
