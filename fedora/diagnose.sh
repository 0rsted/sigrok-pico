#!/usr/bin/env bash
set -euo pipefail
cli="$HOME/.local/bin/pico-sigrok-cli"
[[ -x $cli ]] || { echo 'Run make pulseview first.' >&2; exit 1; }
echo 'Installed download record:'
cat "$HOME/.local/share/pico-analyzer/PROVENANCE.txt"
echo 'Checking downloaded-file hashes:'
(cd "$HOME/.local/share/pico-analyzer" && sha256sum --check SHA256SUMS)
echo 'Checking Pico driver in bundled sigrok-cli:'
supported=$("$cli" --list-supported)
[[ $supported == *raspberrypi-pico* || $supported == *raspberrypi_pico* ]] || {
  echo 'Bundled CLI lacks the Pico driver; refresh the upstream nightly.' >&2; exit 1;
}
echo 'Pico driver is present.'
"$cli" --list-serial
if [[ $# == 0 ]]; then
  echo 'To scan hardware: make diagnose PICO_PORT=/dev/ttyACM0'
elif [[ $# == 1 && $1 =~ ^/dev/ttyACM[0-9]+$ && -c $1 ]]; then
  [[ -r $1 && -w $1 ]] || { echo 'No serial access. Run make serial-access and reconnect.' >&2; exit 1; }
  "$cli" -l 2 -d "raspberrypi-pico:conn=$1:serialcomm=115200/flow=0" --scan
else
  echo 'Usage: bash diagnose.sh [/dev/ttyACM0]' >&2
  exit 1
fi
