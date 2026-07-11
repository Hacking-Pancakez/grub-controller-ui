# Controller Deck for GNU GRUB

Controller Deck adds a native controller input terminal and a controller-first
theme to GNU GRUB. The module translates controller input into ordinary GRUB
keys, so it works with GRUB's existing menu, editor, command line, and themes.

## Included support

- Standard USB HID gamepads and joysticks, including report IDs, hats, D-pads,
  signed or unsigned analog axes, and up to 32 buttons.
- Wired Xbox 360/XInput controllers and Xbox 360 wireless receivers.
- Wired Xbox One and Xbox Series controllers using Microsoft's GIP protocol.
- Up to eight controllers at once; a keyboard continues to work normally.
- Configurable mappings through the `gamepad_map` GRUB command.
- D-pad and left-stick key repeat with an adjustable analog deadzone.

Bluetooth is intentionally outside the current scope because GRUB does not
provide a Bluetooth stack. Connect the controller through USB or a supported
Xbox receiver before the firmware hands control to GRUB.

## Default controls

| Control | GRUB action |
| --- | --- |
| D-pad / left stick | Move through menus |
| South / A / button 1 | Select or boot |
| East / B / button 2 | Back / Escape |
| West / X / button 3 | Edit the selected entry |
| North / Y / button 4 | Open the GRUB command line |
| LB / button 5 | Page up |
| RB / button 6 | Page down |
| Start / button 10 | Select or boot |
| Back / View / button 9 | Back / Escape |

Generic HID button numbering is not standardized by physical position. A
PlayStation controller commonly needs:

```grub
gamepad_map select=2 back=3 edit=1 command=4
```

Run `gamepad_map` without arguments at the GRUB command line to show the active
mapping. The full form accepts `select`, `back`, `edit`, `command`, `page_up`,
`page_down`, `home`, `end`, `start`, `menu_back`, and `deadzone`. Button values
are 1–32; deadzone is 5–90 percent of an axis half-range. Controllers that
expose their D-pad as ordinary buttons can also set `up_button`, `down_button`,
`left_button`, and `right_button` to 1–32 (or 0 to disable that mapping).

## Build the module

This is a GRUB source module, not a Linux kernel driver. It must be compiled
against the exact GRUB source used by the target distribution because GRUB
modules do not have a stable cross-version ABI.

1. Obtain the matching GRUB source and its normal build dependencies.
2. Add this project to the tree:

   ```bash
   ./scripts/apply-to-grub.sh /path/to/grub-source
   ```

3. Build GRUB normally for `x86_64-efi`. For a fresh upstream checkout, the
   basic flow is:

   ```bash
   cd /path/to/grub-source
   ./bootstrap
   mkdir -p build-x86_64-efi
   cd build-x86_64-efi
   ../configure --target=x86_64 --with-platform=efi --disable-werror
   make -j"$(nproc)"
   ```

4. Copy `grub-core/usb_gamepad.mod` from that build into the matching GRUB
   module directory (usually `/usr/lib/grub/x86_64-efi/`). Keep a recovery USB
   and the distribution's original module available.

For a safer first test, build a standalone `grubx64.efi` with `usb_gamepad`,
`usb`, `xhci`, `ehci`, `ohci`, `uhci`, `gfxterm`, `all_video`, and `png`
embedded, then launch it as a one-time UEFI boot entry. Do not overwrite the
distribution bootloader until the standalone image works on the target
machine.

Secure Boot will reject an unsigned custom GRUB image or module under the usual
locked-down configuration. Sign the resulting EFI image with a key trusted by
the machine, or test with Secure Boot disabled.

## Install the interface

After `usb_gamepad.mod` is present in the active GRUB module directory:

```bash
sudo ./scripts/install-theme.sh
```

The installer copies the Controller Deck theme, adds early controller-module
loading, and regenerates `grub.cfg`. The scripts default to `/boot/grub` and
`/etc/grub.d`; override them with `GRUB_DIR` and `GRUB_CONFIG_DIR` when a
distribution uses different paths.

## Test the report parsers

```bash
make test
```

The host-side tests cover generic HID reports, report IDs, signed axes, mouse
rejection, Xbox 360 packets, and Xbox One/Series packets. `make` also renders
the 1920×1080 theme background when Inkscape, ImageMagick, or librsvg is
installed.

With a GRUB checkout available, also validate the module directly against its
headers:

```bash
make grub-syntax GRUB_SRC=/path/to/grub-source
```

## Recovery

If the custom module causes trouble, boot the distribution's normal/recovery
GRUB entry, remove `06_controller_input` and `41_controller_theme` from
`/etc/grub.d`, restore the original GRUB files, and regenerate `grub.cfg`.

The source files are licensed under GPL-3.0-or-later, matching GNU GRUB's module
licensing requirements.
