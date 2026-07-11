#!/usr/bin/env bash
set -euo pipefail

if [[ ${EUID:-$(id -u)} -ne 0 ]]; then
  echo "Run this installer with sudo." >&2
  exit 1
fi

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
grub_dir="${GRUB_DIR:-/boot/grub}"
config_dir="${GRUB_CONFIG_DIR:-/etc/grub.d}"

if [[ ! -d "$grub_dir" || ! -d "$config_dir" ]]; then
  echo "GRUB directories were not found. Set GRUB_DIR and GRUB_CONFIG_DIR." >&2
  exit 1
fi

if ! find /usr/lib/grub "$grub_dir" -name usb_gamepad.mod -print -quit \
     2>/dev/null | grep -q .; then
  echo "usb_gamepad.mod is not installed in an active GRUB module directory." >&2
  exit 1
fi

install -d -m 0755 "$grub_dir/themes/controller-deck"
install -m 0644 "$project_root/theme/controller-deck/theme.txt" \
  "$grub_dir/themes/controller-deck/theme.txt"
install -m 0644 "$project_root/theme/controller-deck/background.png" \
  "$grub_dir/themes/controller-deck/background.png"
install -m 0755 "$project_root/config/06_controller_input" \
  "$config_dir/06_controller_input"
install -m 0755 "$project_root/config/41_controller_theme" \
  "$config_dir/41_controller_theme"

if command -v update-grub >/dev/null 2>&1; then
  update-grub
elif command -v grub-mkconfig >/dev/null 2>&1; then
  grub-mkconfig -o "$grub_dir/grub.cfg"
else
  echo "Files installed, but neither update-grub nor grub-mkconfig was found." >&2
  exit 1
fi

echo "Controller Deck theme and input configuration installed."
