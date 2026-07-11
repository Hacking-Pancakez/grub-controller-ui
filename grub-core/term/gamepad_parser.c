/* USB HID and Xbox gamepad report parsing. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

#include <grub/gamepad_parser.h>

#define HID_USAGE_PAGE_GENERIC_DESKTOP 0x01
#define HID_USAGE_PAGE_BUTTON          0x09

#define HID_USAGE_JOYSTICK       0x04
#define HID_USAGE_GAMEPAD        0x05
#define HID_USAGE_X              0x30
#define HID_USAGE_Y              0x31
#define HID_USAGE_RX             0x33
#define HID_USAGE_RY             0x34
#define HID_USAGE_HAT            0x39
#define HID_USAGE_DPAD_UP        0x90
#define HID_USAGE_DPAD_DOWN      0x91
#define HID_USAGE_DPAD_RIGHT     0x92
#define HID_USAGE_DPAD_LEFT      0x93

#define HID_MAIN_INPUT           0x08
#define HID_MAIN_COLLECTION      0x0a
#define HID_MAIN_END_COLLECTION  0x0c
#define HID_COLLECTION_APPLICATION 0x01

#define HID_GLOBAL_USAGE_PAGE    0x00
#define HID_GLOBAL_LOGICAL_MIN   0x01
#define HID_GLOBAL_LOGICAL_MAX   0x02
#define HID_GLOBAL_REPORT_SIZE   0x07
#define HID_GLOBAL_REPORT_ID     0x08
#define HID_GLOBAL_REPORT_COUNT  0x09
#define HID_GLOBAL_PUSH          0x0a
#define HID_GLOBAL_POP           0x0b

#define HID_LOCAL_USAGE          0x00
#define HID_LOCAL_USAGE_MIN      0x01
#define HID_LOCAL_USAGE_MAX      0x02

#define HID_MAX_USAGES 64
#define HID_GLOBAL_STACK_DEPTH 4

struct hid_global_state
{
  grub_uint32_t usage_page;
  grub_int32_t logical_min;
  grub_int32_t logical_max;
  grub_uint32_t report_size;
  grub_uint32_t report_count;
  grub_uint8_t report_id;
};

struct hid_local_state
{
  grub_uint32_t usages[HID_MAX_USAGES];
  grub_uint16_t usage_count;
  grub_uint32_t usage_min;
  grub_uint32_t usage_max;
  grub_uint8_t has_usage_min;
  grub_uint8_t has_usage_max;
};

static void
zero_bytes (void *value, grub_size_t size)
{
  grub_uint8_t *p = value;
  while (size--)
    *p++ = 0;
}

static grub_uint32_t
item_unsigned (const grub_uint8_t *data, unsigned size)
{
  grub_uint32_t value = 0;
  unsigned i;

  for (i = 0; i < size; i++)
    value |= ((grub_uint32_t) data[i]) << (i * 8);
  return value;
}

static grub_int32_t
item_signed (grub_uint32_t value, unsigned size)
{
  unsigned bits = size * 8;

  if (bits == 0)
    return 0;
  if (bits < 32 && (value & (1U << (bits - 1))))
    value |= ~((1U << bits) - 1);
  return (grub_int32_t) value;
}

static grub_int32_t
bits_signed (grub_uint32_t value, unsigned bits)
{
  if (bits == 0)
    return 0;
  if (bits < 32 && (value & (1U << (bits - 1))))
    value |= ~((1U << bits) - 1);
  return (grub_int32_t) value;
}

static void
clear_local (struct hid_local_state *local)
{
  zero_bytes (local, sizeof (*local));
}

static grub_uint32_t
usage_at (const struct hid_local_state *local, unsigned index,
          grub_uint32_t default_page)
{
  grub_uint32_t usage = 0;

  if (index < local->usage_count)
    usage = local->usages[index];
  else if (local->has_usage_min && local->has_usage_max
           && local->usage_min + index <= local->usage_max)
    usage = local->usage_min + index;
  else if (local->usage_count)
    usage = local->usages[local->usage_count - 1];

  if ((usage >> 16) == 0)
    usage |= default_page << 16;
  return usage;
}

static int
relevant_usage (grub_uint16_t page, grub_uint16_t usage)
{
  if (page == HID_USAGE_PAGE_BUTTON && usage >= 1 && usage <= 32)
    return 1;
  if (page != HID_USAGE_PAGE_GENERIC_DESKTOP)
    return 0;
  return (usage == HID_USAGE_X || usage == HID_USAGE_Y
          || usage == HID_USAGE_RX || usage == HID_USAGE_RY
          || usage == HID_USAGE_HAT
          || usage == HID_USAGE_DPAD_UP || usage == HID_USAGE_DPAD_DOWN
          || usage == HID_USAGE_DPAD_RIGHT || usage == HID_USAGE_DPAD_LEFT);
}

static int
add_field (struct grub_gamepad_layout *layout,
           const struct hid_global_state *global,
           grub_uint32_t usage, grub_uint32_t bit_offset)
{
  struct grub_gamepad_field *field;
  grub_uint16_t page = (grub_uint16_t) (usage >> 16);
  grub_uint16_t id = (grub_uint16_t) usage;

  if (!relevant_usage (page, id))
    return 0;
  if (global->report_size == 0 || global->report_size > 32
      || bit_offset > 65535)
    return 0;
  if (layout->field_count >= GRUB_GAMEPAD_MAX_FIELDS)
    return -1;

  field = &layout->fields[layout->field_count++];
  field->report_id = global->report_id;
  field->bit_offset = (grub_uint16_t) bit_offset;
  field->bit_size = (grub_uint8_t) global->report_size;
  field->usage_page = page;
  field->usage = id;
  field->logical_min = global->logical_min;
  field->logical_max = global->logical_max;
  return 0;
}

int
grub_gamepad_parse_hid_descriptor (struct grub_gamepad_layout *layout,
                                   const grub_uint8_t *descriptor,
                                   grub_size_t descriptor_size)
{
  struct hid_global_state global;
  struct hid_global_state stack[HID_GLOBAL_STACK_DEPTH];
  struct hid_local_state local;
  grub_uint32_t input_offsets[256];
  unsigned stack_depth = 0;
  unsigned collection_depth = 0;
  unsigned gamepad_depth = 0;
  grub_size_t pos = 0;
  int has_direction = 0;
  int has_button = 0;

  if (!layout || !descriptor)
    return -1;
  zero_bytes (layout, sizeof (*layout));
  zero_bytes (&global, sizeof (global));
  zero_bytes (&local, sizeof (local));
  zero_bytes (input_offsets, sizeof (input_offsets));

  while (pos < descriptor_size)
    {
      grub_uint8_t prefix = descriptor[pos++];
      unsigned size_code;
      unsigned item_size;
      unsigned type;
      unsigned tag;
      grub_uint32_t value;

      if (prefix == 0xfe)
        {
          if (pos + 2 > descriptor_size)
            return -1;
          item_size = descriptor[pos];
          pos += 2;
          if (pos + item_size > descriptor_size)
            return -1;
          pos += item_size;
          continue;
        }

      size_code = prefix & 3;
      item_size = (size_code == 3) ? 4 : size_code;
      type = (prefix >> 2) & 3;
      tag = (prefix >> 4) & 15;
      if (pos + item_size > descriptor_size)
        return -1;
      value = item_unsigned (&descriptor[pos], item_size);
      pos += item_size;

      if (type == 1)
        {
          switch (tag)
            {
            case HID_GLOBAL_USAGE_PAGE:
              global.usage_page = value;
              break;
            case HID_GLOBAL_LOGICAL_MIN:
              global.logical_min = item_signed (value, item_size);
              break;
            case HID_GLOBAL_LOGICAL_MAX:
              global.logical_max = (global.logical_min < 0)
                ? item_signed (value, item_size) : (grub_int32_t) value;
              break;
            case HID_GLOBAL_REPORT_SIZE:
              global.report_size = value;
              break;
            case HID_GLOBAL_REPORT_ID:
              if (value == 0 || value > 255)
                return -1;
              global.report_id = (grub_uint8_t) value;
              layout->uses_report_ids = 1;
              break;
            case HID_GLOBAL_REPORT_COUNT:
              global.report_count = value;
              break;
            case HID_GLOBAL_PUSH:
              if (stack_depth >= HID_GLOBAL_STACK_DEPTH)
                return -1;
              stack[stack_depth++] = global;
              break;
            case HID_GLOBAL_POP:
              if (stack_depth == 0)
                return -1;
              global = stack[--stack_depth];
              break;
            default:
              break;
            }
          continue;
        }

      if (type == 2)
        {
          switch (tag)
            {
            case HID_LOCAL_USAGE:
              if (local.usage_count < HID_MAX_USAGES)
                local.usages[local.usage_count++] = value;
              break;
            case HID_LOCAL_USAGE_MIN:
              local.usage_min = value;
              local.has_usage_min = 1;
              break;
            case HID_LOCAL_USAGE_MAX:
              local.usage_max = value;
              local.has_usage_max = 1;
              break;
            default:
              break;
            }
          continue;
        }

      if (type != 0)
        continue;

      if (tag == HID_MAIN_COLLECTION)
        {
          grub_uint32_t usage = usage_at (&local, 0, global.usage_page);
          collection_depth++;
          if (value == HID_COLLECTION_APPLICATION
              && (usage >> 16) == HID_USAGE_PAGE_GENERIC_DESKTOP
              && (((grub_uint16_t) usage) == HID_USAGE_GAMEPAD
                  || ((grub_uint16_t) usage) == HID_USAGE_JOYSTICK))
            gamepad_depth = collection_depth;
        }
      else if (tag == HID_MAIN_END_COLLECTION)
        {
          if (collection_depth)
            collection_depth--;
          if (gamepad_depth > collection_depth)
            gamepad_depth = 0;
        }
      else if (tag == HID_MAIN_INPUT)
        {
          grub_uint32_t i;
          grub_uint32_t base = input_offsets[global.report_id]
            + (global.report_id ? 8 : 0);

          /* Bit 0 means Constant; bit 1 means Variable. */
          if (gamepad_depth && !(value & 1) && (value & 2))
            for (i = 0; i < global.report_count; i++)
              {
                grub_uint32_t usage = usage_at (&local, i,
                                                global.usage_page);
                if (add_field (layout, &global, usage,
                               base + i * global.report_size) != 0)
                  return -1;
              }
          input_offsets[global.report_id] +=
            global.report_size * global.report_count;
        }

      clear_local (&local);
    }

  for (pos = 0; pos < layout->field_count; pos++)
    {
      const struct grub_gamepad_field *field = &layout->fields[pos];
      if (field->usage_page == HID_USAGE_PAGE_BUTTON)
        has_button = 1;
      else
        has_direction = 1;
    }
  return (has_button && has_direction) ? 0 : -1;
}

static int
field_value (const struct grub_gamepad_field *field,
             const grub_uint8_t *report, grub_size_t report_size,
             grub_int32_t *result)
{
  grub_uint32_t value = 0;
  unsigned i;

  if ((grub_uint32_t) field->bit_offset + field->bit_size
      > report_size * 8)
    return 0;
  for (i = 0; i < field->bit_size; i++)
    if (report[(field->bit_offset + i) / 8]
        & (1U << ((field->bit_offset + i) % 8)))
      value |= 1U << i;

  *result = (field->logical_min < 0)
    ? bits_signed (value, field->bit_size)
    : (grub_int32_t) value;
  return 1;
}

static int
axis_direction (grub_int32_t value, grub_int32_t minimum,
                grub_int32_t maximum, unsigned deadzone_percent)
{
  grub_int64_t middle;
  grub_int64_t half_range;
  grub_int64_t threshold;

  if (maximum <= minimum)
    return 0;
  if (deadzone_percent > 90)
    deadzone_percent = 90;
  middle = ((grub_int64_t) minimum + maximum) / 2;
  half_range = ((grub_int64_t) maximum - minimum) / 2;
  threshold = half_range * deadzone_percent / 100;
  if (value < middle - threshold)
    return -1;
  if (value > middle + threshold)
    return 1;
  return 0;
}

static void
decode_hat (struct grub_gamepad_state *state, grub_int32_t value,
            grub_int32_t minimum, grub_int32_t maximum)
{
  int hat;

  if (maximum - minimum < 7 || value < minimum || value > maximum)
    return;
  hat = (int) (value - minimum);
  if (hat == 0 || hat == 1 || hat == 7)
    state->navigation |= GRUB_GAMEPAD_NAV_UP;
  if (hat == 1 || hat == 2 || hat == 3)
    state->navigation |= GRUB_GAMEPAD_NAV_RIGHT;
  if (hat == 3 || hat == 4 || hat == 5)
    state->navigation |= GRUB_GAMEPAD_NAV_DOWN;
  if (hat == 5 || hat == 6 || hat == 7)
    state->navigation |= GRUB_GAMEPAD_NAV_LEFT;
}

int
grub_gamepad_decode_hid (const struct grub_gamepad_layout *layout,
                         const grub_uint8_t *report,
                         grub_size_t report_size,
                         unsigned deadzone_percent,
                         struct grub_gamepad_state *state)
{
  grub_uint8_t report_id = 0;
  grub_size_t i;
  int matched = 0;
  int x = 0, y = 0, rx = 0, ry = 0;
  int has_x = 0, has_y = 0, has_rx = 0, has_ry = 0;

  if (!layout || !report || !state || report_size == 0)
    return 0;
  zero_bytes (state, sizeof (*state));
  if (layout->uses_report_ids)
    report_id = report[0];

  for (i = 0; i < layout->field_count; i++)
    {
      const struct grub_gamepad_field *field = &layout->fields[i];
      grub_int32_t value;
      int direction;

      if (field->report_id != report_id)
        continue;
      if (!field_value (field, report, report_size, &value))
        continue;
      matched = 1;

      if (field->usage_page == HID_USAGE_PAGE_BUTTON)
        {
          if (field->usage >= 1 && field->usage <= 32
              && value != field->logical_min)
            state->buttons |= 1U << (field->usage - 1);
          continue;
        }

      if (field->usage == HID_USAGE_HAT)
        {
          decode_hat (state, value, field->logical_min, field->logical_max);
          continue;
        }
      if (field->usage >= HID_USAGE_DPAD_UP
          && field->usage <= HID_USAGE_DPAD_LEFT)
        {
          if (value == field->logical_min)
            continue;
          if (field->usage == HID_USAGE_DPAD_UP)
            state->navigation |= GRUB_GAMEPAD_NAV_UP;
          else if (field->usage == HID_USAGE_DPAD_DOWN)
            state->navigation |= GRUB_GAMEPAD_NAV_DOWN;
          else if (field->usage == HID_USAGE_DPAD_RIGHT)
            state->navigation |= GRUB_GAMEPAD_NAV_RIGHT;
          else
            state->navigation |= GRUB_GAMEPAD_NAV_LEFT;
          continue;
        }

      direction = axis_direction (value, field->logical_min,
                                  field->logical_max, deadzone_percent);
      if (field->usage == HID_USAGE_X)
        x = direction, has_x = 1;
      else if (field->usage == HID_USAGE_Y)
        y = direction, has_y = 1;
      else if (field->usage == HID_USAGE_RX)
        rx = direction, has_rx = 1;
      else if (field->usage == HID_USAGE_RY)
        ry = direction, has_ry = 1;
    }

  if (!has_x && has_rx)
    x = rx;
  if (!has_y && has_ry)
    y = ry;
  if (x < 0)
    state->navigation |= GRUB_GAMEPAD_NAV_LEFT;
  else if (x > 0)
    state->navigation |= GRUB_GAMEPAD_NAV_RIGHT;
  if (y < 0)
    state->navigation |= GRUB_GAMEPAD_NAV_UP;
  else if (y > 0)
    state->navigation |= GRUB_GAMEPAD_NAV_DOWN;
  return matched;
}

static grub_int16_t
little_signed_16 (const grub_uint8_t *data)
{
  return (grub_int16_t) ((grub_uint16_t) data[0]
                         | ((grub_uint16_t) data[1] << 8));
}

static void
decode_xbox_axes (struct grub_gamepad_state *state,
                  grub_int16_t x, grub_int16_t y,
                  unsigned deadzone_percent)
{
  int x_direction = axis_direction (x, -32768, 32767, deadzone_percent);
  int y_direction = axis_direction (y, -32768, 32767, deadzone_percent);

  if (x_direction < 0)
    state->navigation |= GRUB_GAMEPAD_NAV_LEFT;
  else if (x_direction > 0)
    state->navigation |= GRUB_GAMEPAD_NAV_RIGHT;
  /* XInput's positive Y direction is up. */
  if (y_direction > 0)
    state->navigation |= GRUB_GAMEPAD_NAV_UP;
  else if (y_direction < 0)
    state->navigation |= GRUB_GAMEPAD_NAV_DOWN;
}

static void
set_button (struct grub_gamepad_state *state, unsigned button, int pressed)
{
  if (pressed && button >= 1 && button <= 32)
    state->buttons |= 1U << (button - 1);
}

int
grub_gamepad_decode_xbox360 (const grub_uint8_t *report,
                             grub_size_t report_size,
                             int wireless,
                             unsigned deadzone_percent,
                             struct grub_gamepad_state *state)
{
  const grub_uint8_t *data = report;

  if (!report || !state)
    return 0;
  if (wireless)
    {
      if (report_size < 14 || report[1] != 0x01)
        return 0;
      data += 4;
      report_size -= 4;
    }
  if (report_size < 10 || data[0] != 0x00)
    return 0;

  zero_bytes (state, sizeof (*state));
  if (data[2] & 0x01) state->navigation |= GRUB_GAMEPAD_NAV_UP;
  if (data[2] & 0x02) state->navigation |= GRUB_GAMEPAD_NAV_DOWN;
  if (data[2] & 0x04) state->navigation |= GRUB_GAMEPAD_NAV_LEFT;
  if (data[2] & 0x08) state->navigation |= GRUB_GAMEPAD_NAV_RIGHT;

  set_button (state, 10, data[2] & 0x10); /* Start */
  set_button (state, 9,  data[2] & 0x20); /* Back */
  set_button (state, 5,  data[3] & 0x01); /* LB */
  set_button (state, 6,  data[3] & 0x02); /* RB */
  set_button (state, 1,  data[3] & 0x10); /* A */
  set_button (state, 2,  data[3] & 0x20); /* B */
  set_button (state, 3,  data[3] & 0x40); /* X */
  set_button (state, 4,  data[3] & 0x80); /* Y */
  decode_xbox_axes (state, little_signed_16 (&data[6]),
                    little_signed_16 (&data[8]), deadzone_percent);
  return 1;
}

int
grub_gamepad_decode_xboxone (const grub_uint8_t *report,
                             grub_size_t report_size,
                             unsigned deadzone_percent,
                             struct grub_gamepad_state *state)
{
  if (!report || !state || report_size < 18 || report[0] != 0x20)
    return 0;

  zero_bytes (state, sizeof (*state));
  if (report[5] & 0x01) state->navigation |= GRUB_GAMEPAD_NAV_UP;
  if (report[5] & 0x02) state->navigation |= GRUB_GAMEPAD_NAV_DOWN;
  if (report[5] & 0x04) state->navigation |= GRUB_GAMEPAD_NAV_LEFT;
  if (report[5] & 0x08) state->navigation |= GRUB_GAMEPAD_NAV_RIGHT;

  set_button (state, 10, report[4] & 0x04); /* Menu */
  set_button (state, 9,  report[4] & 0x08); /* View */
  set_button (state, 1,  report[4] & 0x10); /* A */
  set_button (state, 2,  report[4] & 0x20); /* B */
  set_button (state, 3,  report[4] & 0x40); /* X */
  set_button (state, 4,  report[4] & 0x80); /* Y */
  set_button (state, 5,  report[5] & 0x10); /* LB */
  set_button (state, 6,  report[5] & 0x20); /* RB */
  decode_xbox_axes (state, little_signed_16 (&report[10]),
                    little_signed_16 (&report[12]), deadzone_percent);
  return 1;
}
