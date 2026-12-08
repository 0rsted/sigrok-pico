#!/usr/bin/env bash
# Installs a tty-only rule using the connected Pico's actual USB IDs.
set -euo pipefail
[[ $EUID -ne 0 ]] || { echo 'Run as your normal user, not with sudo.' >&2; exit 1; }
[[ $# == 1 && $1 =~ ^/dev/ttyACM[0-9]+$ && -c $1 ]] || {
  echo 'Usage: bash serial-access.sh /dev/ttyACM0 (use the Pico runtime port)' >&2; exit 1;
}
device=$1
read -r vendor product < <(python3 - "$device" <<'PY'
from pathlib import Path
import re, sys
p=(Path('/sys/class/tty') / Path(sys.argv[1]).name / 'device').resolve()
for parent in (p, *p.parents):
    if (parent/'idVendor').exists() and (parent/'idProduct').exists():
        vid=(parent/'idVendor').read_text().strip().lower()
        pid=(parent/'idProduct').read_text().strip().lower()
        if vid != '2e8a' or not re.fullmatch(r'[0-9a-f]{4}', pid):
            sys.exit('Selected serial port is not a Raspberry Pi USB device')
        print(vid, pid)
        break
else:
    sys.exit('Could not determine USB identity')
PY
)
[[ $vendor == 2e8a && $product =~ ^[0-9a-f]{4}$ ]] || exit 1
getent group dialout >/dev/null || { echo 'dialout group missing; see manual setup in guide.' >&2; exit 1; }
rule=$(mktemp)
trap 'rm -f -- "$rule"' EXIT
printf 'SUBSYSTEM=="tty", KERNEL=="ttyACM*", ATTRS{idVendor}=="%s", ATTRS{idProduct}=="%s", GROUP="dialout", MODE="0660", TAG+="uaccess", ENV{ID_MM_DEVICE_IGNORE}="1", ENV{ID_MM_PORT_IGNORE}="1"\n' \
  "$vendor" "$product" > "$rule"
echo "Installing serial access rule for Raspberry Pi USB $vendor:$product ($device)."
sudo install -m 0644 "$rule" /etc/udev/rules.d/70-pico-analyzer.rules
sudo udevadm control --reload-rules
echo 'Unplug/replug the Pico. Your active local desktop session should then have access.'
echo 'For SSH/headless use, see the optional dialout group instructions in docs/GUIDE.md.'
