/* USB gamepad report parsing shared by the GRUB input driver and host tests. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

#ifndef GRUB_GAMEPAD_PARSER_H
#define GRUB_GAMEPAD_PARSER_H 1

#include <grub/types.h>

#define GRUB_GAMEPAD_MAX_FIELDS 64

#define GRUB_GAMEPAD_NAV_UP    (1U << 0)
#define GRUB_GAMEPAD_NAV_DOWN  (1U << 1)
#define GRUB_GAMEPAD_NAV_LEFT  (1U << 2)
#define GRUB_GAMEPAD_NAV_RIGHT (1U << 3)

struct grub_gamepad_field
{
  grub_uint16_t report_id;
  grub_uint16_t bit_offset;
  grub_uint8_t bit_size;
  grub_uint16_t usage_page;
  grub_uint16_t usage;
  grub_int32_t logical_min;
  grub_int32_t logical_max;
};

struct grub_gamepad_layout
{
  struct grub_gamepad_field fields[GRUB_GAMEPAD_MAX_FIELDS];
  grub_uint16_t field_count;
  grub_uint8_t uses_report_ids;
};

struct grub_gamepad_state
{
  grub_uint32_t navigation;
  /* HID button usage N is represented by bit N-1. */
  grub_uint32_t buttons;
};

int grub_gamepad_parse_hid_descriptor (struct grub_gamepad_layout *layout,
                                       const grub_uint8_t *descriptor,
                                       grub_size_t descriptor_size);

int grub_gamepad_decode_hid (const struct grub_gamepad_layout *layout,
                             const grub_uint8_t *report,
                             grub_size_t report_size,
                             unsigned deadzone_percent,
                             struct grub_gamepad_state *state);

int grub_gamepad_decode_xbox360 (const grub_uint8_t *report,
                                 grub_size_t report_size,
                                 int wireless,
                                 unsigned deadzone_percent,
                                 struct grub_gamepad_state *state);

int grub_gamepad_decode_xboxone (const grub_uint8_t *report,
                                 grub_size_t report_size,
                                 unsigned deadzone_percent,
                                 struct grub_gamepad_state *state);

#endif
