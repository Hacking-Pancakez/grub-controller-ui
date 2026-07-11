#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
  echo "Usage: $0 /path/to/grub-source" >&2
  exit 2
fi

project_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
grub_root="$(cd "$1" && pwd)"
shim="$project_root/build/grub-syntax"

for required in include/grub/types.h include/grub/x86_64/types.h \
                include/grub/x86_64/efi; do
  if [[ ! -e "$grub_root/$required" ]]; then
    echo "Not an x86_64-capable GRUB source tree: missing $required" >&2
    exit 1
  fi
done

rm -rf "$shim"
mkdir -p "$shim/grub"
cp "$project_root/tests/grub-config.h" "$shim/config.h"
cp -a "$grub_root/include/grub/x86_64" "$shim/grub/cpu"
cp -a "$grub_root/include/grub/x86_64/efi" "$shim/grub/machine"

common_flags=(
  -std=gnu99 -Wall -Wextra -Werror -fsyntax-only
  -I"$shim" -I"$grub_root/include" -I"$grub_root"
)

cc "${common_flags[@]}" -DGRUB_FILE='"usb_gamepad.c"' \
  "$project_root/grub-core/term/usb_gamepad.c"
cc "${common_flags[@]}" -DGRUB_FILE='"gamepad_parser.c"' \
  "$project_root/grub-core/term/gamepad_parser.c"

echo "GRUB source-level syntax checks passed."
