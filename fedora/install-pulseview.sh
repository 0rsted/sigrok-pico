#!/usr/bin/env bash
# Installs PulseView and sigrok-cli (upstream nightly AppImages) per user.
# Run as your normal user. Downloads executables but never runs them as root.
# The Pico firmware is built from this repository (make pico), not downloaded.
set -euo pipefail
[[ $EUID -ne 0 ]] || { echo 'Run as your normal user, not with sudo.' >&2; exit 1; }
[[ $(uname -m) == x86_64 ]] || { echo 'This installer supports x86-64 Fedora only.' >&2; exit 1; }
[[ -r /etc/fedora-release ]] || { echo 'This installer targets Fedora.' >&2; exit 1; }
if [[ -e /run/ostree-booted ]]; then
  echo 'Fedora Atomic: use the manual dependency instructions in GUIDE.md.' >&2
  exit 1
fi
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
validate="$script_dir/../tools/validate_download.py"
install_dir="$HOME/.local/share/pico-analyzer"
bin_dir="$HOME/.local/bin"
offline_dir=''
if [[ $# -gt 0 ]]; then
  [[ $# == 2 && $1 == --offline-dir ]] || { echo 'Usage: bash install-pulseview.sh [--offline-dir DIRECTORY]' >&2; exit 1; }
  offline_dir=$(realpath -- "$2")
fi
sudo dnf install -y curl python3 fuse-libs
mkdir -p -- "$install_dir" "$bin_dir" "$HOME/.local/share/applications"
work_dir=$(mktemp -d)
trap 'rm -rf -- "$work_dir"' EXIT
download() {
  curl --fail --location --retry 3 --connect-timeout 20 --max-time 600 \
    --proto '=https' --proto-redir '=https' --output "$2" "$1"
}
pv_name=pulseview-NIGHTLY-x86_64-debug.AppImage
cli_name=sigrok-cli-NIGHTLY-x86_64-debug.AppImage
if [[ -n $offline_dir ]]; then
  cp -- "$offline_dir/$pv_name" "$offline_dir/$cli_name" "$work_dir/"
  printf '%s\n' 'Offline files supplied by user; origin not independently verified.' > "$work_dir/PROVENANCE.txt"
else
  download "https://sigrok.org/download/binary/pulseview/$pv_name" "$work_dir/$pv_name"
  download "https://sigrok.org/download/binary/sigrok-cli/$cli_name" "$work_dir/$cli_name"
  printf 'Installed UTC: %s\nAppImages: upstream nightly; hashes record downloaded bytes, not publisher signatures.\n' \
    "$(date -u +%FT%TZ)" > "$work_dir/PROVENANCE.txt"
fi
python3 -I "$validate" appimage "$work_dir/$pv_name"
python3 -I "$validate" appimage "$work_dir/$cli_name"
# Only replace an existing installation after every payload passes validation.
install -m 0755 "$work_dir/$pv_name" "$install_dir/pulseview.AppImage"
install -m 0755 "$work_dir/$cli_name" "$install_dir/sigrok-cli.AppImage"
install -m 0644 "$work_dir/PROVENANCE.txt" "$install_dir/PROVENANCE.txt"
for item in pulseview sigrok-cli; do
  cat > "$bin_dir/pico-$item" <<EOF
#!/usr/bin/env bash
set -euo pipefail
exec "\$HOME/.local/share/pico-analyzer/$item.AppImage" "\$@"
EOF
  chmod 0755 "$bin_dir/pico-$item"
done
cat > "$HOME/.local/share/applications/pico-pulseview.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=PulseView - Pico Analyzer
Comment=Capture digital and analog signals using sigrok-pico
Exec=sh -c "exec \"\$HOME/.local/bin/pico-pulseview\""
Icon=utilities-system-monitor
Terminal=false
Categories=Development;Electronics;
EOF
(cd "$install_dir" && sha256sum pulseview.AppImage sigrok-cli.AppImage > SHA256SUMS)
printf '\nInstalled. Launch with: %s/.local/bin/pico-pulseview\nNext: make pico, make pico-flash, then make serial-access PICO_PORT=/dev/ttyACMx.\n' "$HOME"
