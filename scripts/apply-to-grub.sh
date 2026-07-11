#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
  echo "Usage: $0 /path/to/grub-source" >&2
  exit 2
fi

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
grub_root="$(cd "$1" && pwd)"

for required in grub-core/Makefile.core.def grub-core/term include/grub; do
  if [[ ! -e "$grub_root/$required" ]]; then
    echo "Not a GRUB source tree: missing $required" >&2
    exit 1
  fi
done

install -m 0644 "$project_root/grub-core/term/usb_gamepad.c" \
  "$grub_root/grub-core/term/usb_gamepad.c"
install -m 0644 "$project_root/grub-core/term/gamepad_parser.c" \
  "$grub_root/grub-core/term/gamepad_parser.c"
install -m 0644 "$project_root/include/grub/gamepad_parser.h" \
  "$grub_root/include/grub/gamepad_parser.h"

if ! grep -q 'name = usb_gamepad;' "$grub_root/grub-core/Makefile.core.def"; then
  patch -d "$grub_root" -p1 < "$project_root/patches/0001-add-usb-gamepad-module.patch"
fi

echo "USB gamepad module added to $grub_root"
