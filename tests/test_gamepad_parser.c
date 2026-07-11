#include <grub/gamepad_parser.h>

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(expression)                                                     \
  do { if (!(expression)) {                                                   \
    fprintf (stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expression);   \
    failures++;                                                               \
  } } while (0)

static const grub_uint8_t generic_descriptor[] =
  {
    0x05, 0x01,       /* Usage Page (Generic Desktop) */
    0x09, 0x05,       /* Usage (Game Pad) */
    0xa1, 0x01,       /* Collection (Application) */
    0x05, 0x09,       /* Usage Page (Button) */
    0x19, 0x01, 0x29, 0x08,
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x08,
    0x81, 0x02,       /* Eight buttons */
    0x05, 0x01,
    0x09, 0x39,       /* Hat switch */
    0x15, 0x00, 0x25, 0x07,
    0x75, 0x04, 0x95, 0x01,
    0x81, 0x42,
    0x75, 0x04, 0x95, 0x01,
    0x81, 0x03,       /* Padding */
    0x09, 0x30, 0x09, 0x31,
    0x15, 0x00, 0x26, 0xff, 0x00,
    0x75, 0x08, 0x95, 0x02,
    0x81, 0x02,       /* X and Y */
    0xc0
  };

static const grub_uint8_t report_id_descriptor[] =
  {
    0x05, 0x01, 0x09, 0x05, 0xa1, 0x01,
    0x85, 0x07,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x04,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x04, 0x81, 0x02,
    0x75, 0x04, 0x95, 0x01, 0x81, 0x03,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31,
    0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x02, 0x81, 0x02,
    0xc0
  };

static const grub_uint8_t mouse_descriptor[] =
  {
    0x05, 0x01, 0x09, 0x02, 0xa1, 0x01,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x03,
    0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, 0x81, 0x02,
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31,
    0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06,
    0xc0
  };

static void
test_generic_hid (void)
{
  struct grub_gamepad_layout layout;
  struct grub_gamepad_state state;
  const grub_uint8_t report[] = { 0x01, 0x01, 0x00, 0xff };
  const grub_uint8_t neutral[] = { 0x00, 0x08, 0x80, 0x80 };

  CHECK (grub_gamepad_parse_hid_descriptor (&layout, generic_descriptor,
                                             sizeof (generic_descriptor)) == 0);
  CHECK (layout.field_count == 11);
  CHECK (!layout.uses_report_ids);
  CHECK (grub_gamepad_decode_hid (&layout, report, sizeof (report), 35,
                                  &state) == 1);
  CHECK (state.buttons == 1);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_UP) != 0);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_LEFT) != 0);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_DOWN) != 0);
  CHECK (grub_gamepad_decode_hid (&layout, neutral, sizeof (neutral), 35,
                                  &state) == 1);
  CHECK (state.navigation == 0);
  CHECK (state.buttons == 0);
}

static void
test_report_id_and_signed_axes (void)
{
  struct grub_gamepad_layout layout;
  struct grub_gamepad_state state;
  const grub_uint8_t report[] = { 0x07, 0x02, 0x81, 0x7f };

  CHECK (grub_gamepad_parse_hid_descriptor (&layout, report_id_descriptor,
                                             sizeof (report_id_descriptor)) == 0);
  CHECK (layout.uses_report_ids);
  CHECK (grub_gamepad_decode_hid (&layout, report, sizeof (report), 35,
                                  &state) == 1);
  CHECK (state.buttons == 0x02);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_LEFT) != 0);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_DOWN) != 0);
}

static void
test_mouse_rejected (void)
{
  struct grub_gamepad_layout layout;
  CHECK (grub_gamepad_parse_hid_descriptor (&layout, mouse_descriptor,
                                             sizeof (mouse_descriptor)) != 0);
}

static void
test_xbox360 (void)
{
  struct grub_gamepad_state state;
  grub_uint8_t report[20];

  memset (report, 0, sizeof (report));
  report[0] = 0x00;
  report[1] = 0x14;
  report[2] = 0x09; /* Up + right. */
  report[3] = 0x11; /* A + LB. */
  report[6] = 0x00; report[7] = 0x80; /* X = -32768. */
  CHECK (grub_gamepad_decode_xbox360 (report, sizeof (report), 0, 35,
                                      &state) == 1);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_UP) != 0);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_RIGHT) != 0);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_LEFT) != 0);
  CHECK ((state.buttons & 0x11) == 0x11);
}

static void
test_xboxone (void)
{
  struct grub_gamepad_state state;
  grub_uint8_t report[32];

  memset (report, 0, sizeof (report));
  report[0] = 0x20;
  report[4] = 0x14; /* Menu + A. */
  report[5] = 0x22; /* Down + RB. */
  report[12] = 0xff; report[13] = 0x7f; /* Positive Y = up. */
  CHECK (grub_gamepad_decode_xboxone (report, sizeof (report), 35, &state) == 1);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_DOWN) != 0);
  CHECK ((state.navigation & GRUB_GAMEPAD_NAV_UP) != 0);
  CHECK ((state.buttons & (1U << 0)) != 0);
  CHECK ((state.buttons & (1U << 5)) != 0);
  CHECK ((state.buttons & (1U << 9)) != 0);
}

int
main (void)
{
  test_generic_hid ();
  test_report_id_and_signed_axes ();
  test_mouse_rejected ();
  test_xbox360 ();
  test_xboxone ();
  if (failures)
    return 1;
  puts ("All gamepad parser tests passed.");
  return 0;
}
