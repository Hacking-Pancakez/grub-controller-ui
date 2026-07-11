/* GRUB terminal input driver for USB HID and Xbox-compatible gamepads. */
/* SPDX-License-Identifier: GPL-3.0-or-later */

#include <grub/command.h>
#include <grub/dl.h>
#include <grub/gamepad_parser.h>
#include <grub/misc.h>
#include <grub/mm.h>
#include <grub/term.h>
#include <grub/time.h>
#include <grub/usb.h>

GRUB_MOD_LICENSE ("GPLv3+");

#define USB_CLASS_HID             0x03
#define USB_CLASS_VENDOR_SPECIFIC 0xff
#define HID_DESCRIPTOR_TYPE       0x21
#define HID_REPORT_DESCRIPTOR     0x22
#define HID_SET_IDLE              0x0a

#define XBOX360_SUBCLASS 0x5d
#define XBOX360_WIRED_PROTOCOL 0x01
#define XBOX360_WIRELESS_PROTOCOL 0x81
#define XBOXONE_SUBCLASS 0x47
#define XBOXONE_PROTOCOL 0xd0

#define MAX_GAMEPADS 8
#define MAX_REPORT_SIZE 256

#define ACTION_UP       (1U << 0)
#define ACTION_DOWN     (1U << 1)
#define ACTION_LEFT     (1U << 2)
#define ACTION_RIGHT    (1U << 3)
#define ACTION_SELECT   (1U << 4)
#define ACTION_BACK     (1U << 5)
#define ACTION_EDIT     (1U << 6)
#define ACTION_COMMAND  (1U << 7)
#define ACTION_PAGE_UP  (1U << 8)
#define ACTION_PAGE_DOWN (1U << 9)
#define ACTION_HOME     (1U << 10)
#define ACTION_END      (1U << 11)

#define REPEATABLE_ACTIONS (ACTION_UP | ACTION_DOWN | ACTION_LEFT \
                            | ACTION_RIGHT | ACTION_PAGE_UP \
                            | ACTION_PAGE_DOWN)

enum gamepad_protocol
  {
    GAMEPAD_HID,
    GAMEPAD_XBOX360,
    GAMEPAD_XBOX360_WIRELESS,
    GAMEPAD_XBOXONE
  };

struct button_mapping
{
  unsigned select;
  unsigned back;
  unsigned edit;
  unsigned command;
  unsigned page_up;
  unsigned page_down;
  unsigned home;
  unsigned end;
  unsigned start;
  unsigned menu_back;
  unsigned up_button;
  unsigned down_button;
  unsigned left_button;
  unsigned right_button;
  unsigned deadzone;
};

struct grub_usb_gamepad_data
{
  grub_usb_device_t usbdev;
  int interfno;
  enum gamepad_protocol protocol;
  struct grub_usb_desc_endp *input_endpoint;
  struct grub_usb_desc_endp *output_endpoint;
  grub_usb_transfer_t transfer;
  grub_uint8_t *report;
  grub_size_t report_size;
  struct grub_gamepad_layout layout;
  grub_uint32_t actions;
  grub_uint32_t last_action;
  grub_uint64_t repeat_time;
  int dead;
};

static struct button_mapping mapping =
  {
    .select = 1, .back = 2, .edit = 3, .command = 4,
    .page_up = 5, .page_down = 6, .home = 7, .end = 8,
    .start = 10, .menu_back = 9,
    .up_button = 0, .down_button = 0,
    .left_button = 0, .right_button = 0,
    .deadzone = 35
  };

static int grub_usb_gamepad_getkey (struct grub_term_input *term);

static struct grub_term_input gamepad_template =
  {
    .getkey = grub_usb_gamepad_getkey,
    .next = 0
  };

static struct grub_term_input gamepads[MAX_GAMEPADS];
static grub_command_t map_command;

static int
button_pressed (grub_uint32_t buttons, unsigned button)
{
  return button >= 1 && button <= 32 && (buttons & (1U << (button - 1)));
}

static grub_uint32_t
actions_from_state (const struct grub_gamepad_state *state)
{
  grub_uint32_t actions = 0;

  if ((state->navigation & GRUB_GAMEPAD_NAV_UP)
      || button_pressed (state->buttons, mapping.up_button))
    actions |= ACTION_UP;
  if ((state->navigation & GRUB_GAMEPAD_NAV_DOWN)
      || button_pressed (state->buttons, mapping.down_button))
    actions |= ACTION_DOWN;
  if ((state->navigation & GRUB_GAMEPAD_NAV_LEFT)
      || button_pressed (state->buttons, mapping.left_button))
    actions |= ACTION_LEFT;
  if ((state->navigation & GRUB_GAMEPAD_NAV_RIGHT)
      || button_pressed (state->buttons, mapping.right_button))
    actions |= ACTION_RIGHT;
  if (button_pressed (state->buttons, mapping.select)
      || button_pressed (state->buttons, mapping.start))
    actions |= ACTION_SELECT;
  if (button_pressed (state->buttons, mapping.back)
      || button_pressed (state->buttons, mapping.menu_back))
    actions |= ACTION_BACK;
  if (button_pressed (state->buttons, mapping.edit)) actions |= ACTION_EDIT;
  if (button_pressed (state->buttons, mapping.command)) actions |= ACTION_COMMAND;
  if (button_pressed (state->buttons, mapping.page_up)) actions |= ACTION_PAGE_UP;
  if (button_pressed (state->buttons, mapping.page_down)) actions |= ACTION_PAGE_DOWN;
  if (button_pressed (state->buttons, mapping.home)) actions |= ACTION_HOME;
  if (button_pressed (state->buttons, mapping.end)) actions |= ACTION_END;
  return actions;
}

static grub_uint32_t
choose_action (grub_uint32_t actions)
{
  static const grub_uint32_t priority[] =
    {
      ACTION_SELECT, ACTION_BACK, ACTION_UP, ACTION_DOWN,
      ACTION_LEFT, ACTION_RIGHT, ACTION_PAGE_UP, ACTION_PAGE_DOWN,
      ACTION_EDIT, ACTION_COMMAND, ACTION_HOME, ACTION_END
    };
  unsigned i;

  for (i = 0; i < ARRAY_SIZE (priority); i++)
    if (actions & priority[i])
      return priority[i];
  return 0;
}

static int
key_from_action (grub_uint32_t action)
{
  switch (action)
    {
    case ACTION_UP: return GRUB_TERM_KEY_UP;
    case ACTION_DOWN: return GRUB_TERM_KEY_DOWN;
    case ACTION_LEFT: return GRUB_TERM_KEY_LEFT;
    case ACTION_RIGHT: return GRUB_TERM_KEY_RIGHT;
    case ACTION_SELECT: return '\n';
    case ACTION_BACK: return GRUB_TERM_ESC;
    case ACTION_EDIT: return 'e';
    case ACTION_COMMAND: return 'c';
    case ACTION_PAGE_UP: return GRUB_TERM_KEY_PPAGE;
    case ACTION_PAGE_DOWN: return GRUB_TERM_KEY_NPAGE;
    case ACTION_HOME: return GRUB_TERM_KEY_HOME;
    case ACTION_END: return GRUB_TERM_KEY_END;
    default: return GRUB_TERM_NO_KEY;
    }
}

static int
emit_action (struct grub_usb_gamepad_data *data, grub_uint32_t action)
{
  if (!action)
    return GRUB_TERM_NO_KEY;
  data->last_action = action;
  data->repeat_time = grub_get_time_ms () + GRUB_TERM_REPEAT_PRE_INTERVAL;
  return key_from_action (action);
}

static int
repeat_action (struct grub_usb_gamepad_data *data)
{
  if ((data->last_action & REPEATABLE_ACTIONS)
      && (data->actions & data->last_action)
      && grub_get_time_ms () >= data->repeat_time)
    {
      data->repeat_time = grub_get_time_ms () + GRUB_TERM_REPEAT_INTERVAL;
      return key_from_action (data->last_action);
    }
  return GRUB_TERM_NO_KEY;
}

static int
decode_report (struct grub_usb_gamepad_data *data, grub_size_t actual,
               struct grub_gamepad_state *state)
{
  switch (data->protocol)
    {
    case GAMEPAD_HID:
      return grub_gamepad_decode_hid (&data->layout, data->report, actual,
                                      mapping.deadzone, state);
    case GAMEPAD_XBOX360:
      return grub_gamepad_decode_xbox360 (data->report, actual, 0,
                                          mapping.deadzone, state);
    case GAMEPAD_XBOX360_WIRELESS:
      return grub_gamepad_decode_xbox360 (data->report, actual, 1,
                                          mapping.deadzone, state);
    case GAMEPAD_XBOXONE:
      return grub_gamepad_decode_xboxone (data->report, actual,
                                          mapping.deadzone, state);
    }
  return 0;
}

static int
grub_usb_gamepad_getkey (struct grub_term_input *term)
{
  struct grub_usb_gamepad_data *data = term->data;
  struct grub_gamepad_state state;
  grub_usb_err_t err;
  grub_size_t actual = 0;
  grub_uint32_t previous;
  grub_uint32_t pressed;
  grub_uint32_t action;

  if (data->dead || !data->transfer)
    return GRUB_TERM_NO_KEY;

  err = grub_usb_check_transfer (data->transfer, &actual);
  if (err == GRUB_USB_ERR_WAIT)
    return repeat_action (data);
  data->transfer = 0;

  previous = data->actions;
  if (!err && actual > 0 && decode_report (data, actual, &state))
    data->actions = actions_from_state (&state);

  data->transfer = grub_usb_bulk_read_background (data->usbdev,
                                                   data->input_endpoint,
                                                   data->report_size,
                                                   data->report);
  if (!data->transfer)
    {
      grub_printf ("%s: controller input stopped\n", term->name);
      data->dead = 1;
      grub_errno = GRUB_ERR_NONE;
    }

  if (err)
    {
      grub_errno = GRUB_ERR_NONE;
      return GRUB_TERM_NO_KEY;
    }

  pressed = data->actions & ~previous;
  action = choose_action (pressed);
  if (action)
    return emit_action (data, action);
  if (data->last_action && !(data->actions & data->last_action))
    {
      action = choose_action (data->actions);
      if (action)
        return emit_action (data, action);
      data->last_action = 0;
    }
  return repeat_action (data);
}

static struct grub_usb_desc_endp *
find_endpoint (grub_usb_device_t usbdev, int configno, int interfno, int input)
{
  struct grub_usb_desc_if *interface =
    usbdev->config[configno].interf[interfno].descif;
  int i;

  for (i = 0; i < interface->endpointcnt; i++)
    {
      struct grub_usb_desc_endp *endpoint =
        &usbdev->config[configno].interf[interfno].descendp[i];
      if (grub_usb_get_ep_type (endpoint) == GRUB_USB_EP_INTERRUPT
          && !!(endpoint->endp_addr & 0x80) == !!input)
        return endpoint;
    }
  return 0;
}

static grub_uint16_t
hid_report_descriptor_size (grub_usb_device_t usbdev, int configno,
                            int interfno)
{
  struct grub_usb_desc_config *configuration = usbdev->config[configno].descconf;
  struct grub_usb_desc_if *interface =
    usbdev->config[configno].interf[interfno].descif;
  grub_uint8_t *base = (grub_uint8_t *) configuration;
  grub_size_t total = grub_le_to_cpu16 (configuration->totallen);
  grub_size_t pos = (grub_uint8_t *) interface - base + interface->length;

  while (pos + 2 <= total)
    {
      grub_uint8_t length = base[pos];
      grub_uint8_t type = base[pos + 1];
      unsigned i;

      if (length < 2 || pos + length > total)
        return 0;
      if (type == GRUB_USB_DESCRIPTOR_INTERFACE
          || type == GRUB_USB_DESCRIPTOR_ENDPOINT)
        return 0;
      if (type == HID_DESCRIPTOR_TYPE && length >= 9)
        {
          unsigned descriptors = base[pos + 5];
          for (i = 0; i < descriptors; i++)
            {
              grub_size_t entry = pos + 6 + i * 3;
              if (entry + 3 > pos + length)
                break;
              if (base[entry] == HID_REPORT_DESCRIPTOR)
                return (grub_uint16_t) base[entry + 1]
                  | ((grub_uint16_t) base[entry + 2] << 8);
            }
        }
      pos += length;
    }
  return 0;
}

static int
load_hid_layout (struct grub_usb_gamepad_data *data, int configno)
{
  struct grub_usb_desc_if *interface =
    data->usbdev->config[configno].interf[data->interfno].descif;
  grub_uint16_t descriptor_size =
    hid_report_descriptor_size (data->usbdev, configno, data->interfno);
  grub_uint8_t *descriptor;
  grub_usb_err_t err;
  int result;

  if (!descriptor_size || descriptor_size > 4096)
    return 0;
  descriptor = grub_malloc (descriptor_size);
  if (!descriptor)
    return 0;

  err = grub_usb_control_msg (data->usbdev,
                              GRUB_USB_REQTYPE_IN
                              | GRUB_USB_REQTYPE_STANDARD
                              | GRUB_USB_REQTYPE_TARGET_INTERF,
                              GRUB_USB_REQ_GET_DESCRIPTOR,
                              HID_REPORT_DESCRIPTOR << 8,
                              interface->ifnum,
                              descriptor_size, (char *) descriptor);
  result = !err && grub_gamepad_parse_hid_descriptor (&data->layout,
                                                       descriptor,
                                                       descriptor_size) == 0;
  grub_free (descriptor);
  grub_errno = GRUB_ERR_NONE;
  return result;
}

static void
write_xbox_packet (struct grub_usb_gamepad_data *data,
                   const grub_uint8_t *packet, grub_size_t packet_size,
                   grub_uint8_t *sequence)
{
  grub_uint8_t buffer[16];

  if (!data->output_endpoint || packet_size > sizeof (buffer))
    return;
  grub_memcpy (buffer, packet, packet_size);
  if (packet_size > 2)
    buffer[2] = (*sequence)++;
  grub_usb_bulk_write (data->usbdev, data->output_endpoint,
                       packet_size, (char *) buffer);
  grub_errno = GRUB_ERR_NONE;
}

static void
initialize_xbox (struct grub_usb_gamepad_data *data)
{
  static const grub_uint8_t power_on[] = { 0x05, 0x20, 0x00, 0x01, 0x00 };
  static const grub_uint8_t xboxone_s[] = { 0x05, 0x20, 0x00, 0x0f, 0x06 };
  static const grub_uint8_t led_on[] = { 0x0a, 0x20, 0x00, 0x03, 0x00, 0x01, 0x14 };
  static const grub_uint8_t auth_done[] = { 0x06, 0x20, 0x00, 0x02, 0x01, 0x00 };
  static const grub_uint8_t wireless_presence[12] =
    { 0x08, 0x00, 0x0f, 0xc0, 0, 0, 0, 0, 0, 0, 0, 0 };
  grub_uint8_t sequence = 0;
  grub_uint16_t vendor = grub_le_to_cpu16 (data->usbdev->descdev.vendorid);
  grub_uint16_t product = grub_le_to_cpu16 (data->usbdev->descdev.prodid);

  if (data->protocol == GAMEPAD_XBOXONE)
    {
      write_xbox_packet (data, power_on, sizeof (power_on), &sequence);
      if (vendor == 0x045e
          && (product == 0x02ea || product == 0x0b00))
        write_xbox_packet (data, xboxone_s, sizeof (xboxone_s), &sequence);
      write_xbox_packet (data, led_on, sizeof (led_on), &sequence);
      write_xbox_packet (data, auth_done, sizeof (auth_done), &sequence);
    }
  else if (data->protocol == GAMEPAD_XBOX360_WIRELESS
           && data->output_endpoint)
    {
      grub_usb_bulk_write (data->usbdev, data->output_endpoint,
                           sizeof (wireless_presence),
                           (char *) wireless_presence);
      grub_errno = GRUB_ERR_NONE;
    }
}

static void
grub_usb_gamepad_detach (grub_usb_device_t usbdev,
                         int config __attribute__ ((unused)),
                         int interface __attribute__ ((unused)))
{
  unsigned i;

  for (i = 0; i < ARRAY_SIZE (gamepads); i++)
    {
      struct grub_usb_gamepad_data *data = gamepads[i].data;
      if (!data || data->usbdev != usbdev)
        continue;
      if (data->transfer)
        grub_usb_cancel_transfer (data->transfer);
      grub_term_unregister_input (&gamepads[i]);
      grub_free ((char *) gamepads[i].name);
      grub_free (data->report);
      grub_free (data);
      gamepads[i].name = 0;
      gamepads[i].data = 0;
    }
}

static int
attach_gamepad (grub_usb_device_t usbdev, int configno, int interfno,
                enum gamepad_protocol protocol)
{
  struct grub_usb_desc_if *interface =
    usbdev->config[configno].interf[interfno].descif;
  struct grub_usb_gamepad_data *data;
  struct grub_usb_desc_endp *input;
  unsigned slot;
  grub_size_t report_size;

  for (slot = 0; slot < ARRAY_SIZE (gamepads); slot++)
    if (!gamepads[slot].data)
      break;
  if (slot == ARRAY_SIZE (gamepads))
    return 0;

  input = find_endpoint (usbdev, configno, interfno, 1);
  if (!input)
    return 0;
  report_size = grub_le_to_cpu16 (input->maxpacket) & 0x7ff;
  if (!report_size || report_size > MAX_REPORT_SIZE)
    return 0;

  data = grub_zalloc (sizeof (*data));
  if (!data)
    return 0;
  data->report = grub_zalloc (report_size);
  if (!data->report)
    {
      grub_free (data);
      return 0;
    }
  data->usbdev = usbdev;
  data->interfno = interfno;
  data->protocol = protocol;
  data->input_endpoint = input;
  data->output_endpoint = find_endpoint (usbdev, configno, interfno, 0);
  data->report_size = report_size;

  grub_usb_set_configuration (usbdev,
                              usbdev->config[configno].descconf->config);
  grub_errno = GRUB_ERR_NONE;

  if (protocol == GAMEPAD_HID)
    {
      if (!load_hid_layout (data, configno))
        goto fail;
      /* Event-driven reports where supported; a stall is harmless. */
      grub_usb_control_msg (usbdev, GRUB_USB_REQTYPE_CLASS_INTERFACE_OUT,
                            HID_SET_IDLE, 0, interface->ifnum, 0, 0);
      grub_errno = GRUB_ERR_NONE;
    }
  else
    initialize_xbox (data);

  data->transfer = grub_usb_bulk_read_background (usbdev, input,
                                                   report_size, data->report);
  if (!data->transfer)
    goto fail;

  grub_memcpy (&gamepads[slot], &gamepad_template, sizeof (gamepads[slot]));
  gamepads[slot].data = data;
  gamepads[slot].name = grub_xasprintf ("usb_gamepad%u", slot);
  if (!gamepads[slot].name)
    {
      grub_usb_cancel_transfer (data->transfer);
      goto fail;
    }
  usbdev->config[configno].interf[interfno].detach_hook =
    grub_usb_gamepad_detach;
  grub_term_register_input_active ("usb_gamepad", &gamepads[slot]);
  grub_dprintf ("usb_gamepad", "attached %s to interface %d\n",
                gamepads[slot].name, interfno);
  return 1;

 fail:
  grub_free (data->report);
  grub_free (data);
  grub_errno = GRUB_ERR_NONE;
  return 0;
}

static int
grub_usb_hid_gamepad_attach (grub_usb_device_t usbdev, int configno,
                             int interfno)
{
  struct grub_usb_desc_if *interface =
    usbdev->config[configno].interf[interfno].descif;

  if (interface->class != USB_CLASS_HID)
    return 0;
  return attach_gamepad (usbdev, configno, interfno, GAMEPAD_HID);
}

static int
grub_usb_xbox_gamepad_attach (grub_usb_device_t usbdev, int configno,
                              int interfno)
{
  struct grub_usb_desc_if *interface =
    usbdev->config[configno].interf[interfno].descif;

  if (interface->class != USB_CLASS_VENDOR_SPECIFIC)
    return 0;
  if (interface->subclass == XBOX360_SUBCLASS
      && interface->protocol == XBOX360_WIRED_PROTOCOL)
    return attach_gamepad (usbdev, configno, interfno, GAMEPAD_XBOX360);
  if (interface->subclass == XBOX360_SUBCLASS
      && interface->protocol == XBOX360_WIRELESS_PROTOCOL)
    return attach_gamepad (usbdev, configno, interfno,
                           GAMEPAD_XBOX360_WIRELESS);
  if (interface->subclass == XBOXONE_SUBCLASS
      && interface->protocol == XBOXONE_PROTOCOL
      && interface->ifnum == 0)
    return attach_gamepad (usbdev, configno, interfno, GAMEPAD_XBOXONE);
  return 0;
}

static struct grub_usb_attach_desc hid_attach_hook =
  {
    .class = GRUB_USB_CLASS_HID,
    .hook = grub_usb_hid_gamepad_attach
  };

static struct grub_usb_attach_desc xbox_attach_hook =
  {
    .class = USB_CLASS_VENDOR_SPECIFIC,
    .hook = grub_usb_xbox_gamepad_attach
  };

static int
set_mapping_value (const char *argument, const char *name, unsigned *target,
                   unsigned minimum, unsigned maximum)
{
  grub_size_t length = grub_strlen (name);
  const char *end;
  unsigned long value;

  if (grub_strncmp (argument, name, length) != 0 || argument[length] != '=')
    return 0;
  value = grub_strtoul (argument + length + 1, &end, 10);
  if (*end || value < minimum || value > maximum)
    {
      grub_error (GRUB_ERR_BAD_ARGUMENT, "%s must be between %u and %u",
                  name, minimum, maximum);
      return -1;
    }
  *target = (unsigned) value;
  return 1;
}

static grub_err_t
grub_cmd_gamepad_map (grub_command_t command __attribute__ ((unused)),
                      int argc, char **argv)
{
  int i;

  if (argc == 0)
    {
      grub_printf ("select=%u back=%u edit=%u command=%u page_up=%u "
                   "page_down=%u home=%u end=%u start=%u menu_back=%u "
                   "up_button=%u down_button=%u left_button=%u "
                   "right_button=%u deadzone=%u\n",
                   mapping.select, mapping.back, mapping.edit, mapping.command,
                   mapping.page_up, mapping.page_down, mapping.home,
                   mapping.end, mapping.start, mapping.menu_back,
                   mapping.up_button, mapping.down_button,
                   mapping.left_button, mapping.right_button,
                   mapping.deadzone);
      return GRUB_ERR_NONE;
    }

  for (i = 0; i < argc; i++)
    {
      int matched;
#define TRY_MAP(name, field, low, high)                                      \
      do { matched = set_mapping_value (argv[i], name, &mapping.field,       \
                                        low, high);                           \
           if (matched < 0) return grub_errno;                               \
           if (matched > 0) goto next_argument; } while (0)
      TRY_MAP ("select", select, 1, 32);
      TRY_MAP ("back", back, 1, 32);
      TRY_MAP ("edit", edit, 1, 32);
      TRY_MAP ("command", command, 1, 32);
      TRY_MAP ("page_up", page_up, 1, 32);
      TRY_MAP ("page_down", page_down, 1, 32);
      TRY_MAP ("home", home, 1, 32);
      TRY_MAP ("end", end, 1, 32);
      TRY_MAP ("start", start, 1, 32);
      TRY_MAP ("menu_back", menu_back, 1, 32);
      TRY_MAP ("up_button", up_button, 0, 32);
      TRY_MAP ("down_button", down_button, 0, 32);
      TRY_MAP ("left_button", left_button, 0, 32);
      TRY_MAP ("right_button", right_button, 0, 32);
      TRY_MAP ("deadzone", deadzone, 5, 90);
#undef TRY_MAP
      return grub_error (GRUB_ERR_BAD_ARGUMENT, "unknown mapping: %s", argv[i]);
    next_argument:
      ;
    }
  return GRUB_ERR_NONE;
}

GRUB_MOD_INIT(usb_gamepad)
{
  map_command = grub_register_command (
    "gamepad_map", grub_cmd_gamepad_map,
    "[select=N] [back=N] ... [deadzone=N]",
    "Show or change USB gamepad button mappings.");
  grub_usb_register_attach_hook_class (&hid_attach_hook);
  grub_usb_register_attach_hook_class (&xbox_attach_hook);
}

GRUB_MOD_FINI(usb_gamepad)
{
  unsigned i;

  grub_usb_unregister_attach_hook_class (&xbox_attach_hook);
  grub_usb_unregister_attach_hook_class (&hid_attach_hook);
  if (map_command)
    grub_unregister_command (map_command);
  for (i = 0; i < ARRAY_SIZE (gamepads); i++)
    if (gamepads[i].data)
      {
        struct grub_usb_gamepad_data *data = gamepads[i].data;
        if (data->transfer)
          grub_usb_cancel_transfer (data->transfer);
        grub_term_unregister_input (&gamepads[i]);
        grub_free ((char *) gamepads[i].name);
        grub_free (data->report);
        grub_free (data);
        gamepads[i].name = 0;
        gamepads[i].data = 0;
      }
}
