#!/usr/bin/env bash
# Copy out/sigrok-pico-cyd.uf2 to a mounted RPI-RP2 (BOOTSEL) drive.
# Refuses anything that is not an original RP2040 Pico in BOOTSEL mode.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
[[ $# == 1 && -d $1 ]] || { echo 'Usage: flash-pico.sh /run/media/USER/RPI-RP2' >&2; exit 1; }
firmware="$root/out/sigrok-pico-cyd.uf2"
[[ -f $firmware ]] || { echo "No $firmware: run 'make pico' first." >&2; exit 1; }
python3 -I "$root/tools/validate_download.py" uf2 "$firmware"
python3 -I - "$firmware" "$1" <<'PY'
from pathlib import Path
import os, re, shutil, sys
source, mount = map(Path, sys.argv[1:])
if not os.path.ismount(mount):
    sys.exit('Target is not a mounted filesystem')
info = mount / 'INFO_UF2.TXT'
if not info.is_file():
    sys.exit('INFO_UF2.TXT not found: this is not a BOOTSEL drive')
text = info.read_text(errors='replace')
if not re.search(r'^Board-ID:\s*RPI-RP2\s*$', text, re.MULTILINE):
    sys.exit('Board-ID is not RPI-RP2: refusing to flash a Pico 2 or unknown board')
print(f'Writing RP2040 firmware to {mount}; this replaces the existing program.')
shutil.copyfile(source, mount / source.name)
print('Copy completed. The Pico reboots and the RPI-RP2 drive disappears.')
PY
