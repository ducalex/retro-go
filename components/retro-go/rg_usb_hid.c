#include "rg_system.h"

#if defined(RG_INPUT_USB_GAMEPAD)

#if !defined(RG_STORAGE_USBOTG_HOST)
#error "RG_INPUT_USB_GAMEPAD requires RG_STORAGE_USBOTG_HOST"
#endif

#include "rg_usb_hid.h"
#if CONFIG_IDF_TARGET_ESP32P4
#include "tusb.h"
#include "class/hid/hid_host.h"
typedef uintptr_t rg_hid_handle_t;
#define RG_HID_PROTO_NONE HID_ITF_PROTOCOL_NONE
#define RG_HID_PROTO_KEYBOARD HID_ITF_PROTOCOL_KEYBOARD
#define RG_HID_PROTO_MOUSE HID_ITF_PROTOCOL_MOUSE
#else
#include "usb/hid_host.h"
typedef hid_host_device_handle_t rg_hid_handle_t;
#define RG_HID_PROTO_NONE HID_PROTOCOL_NONE
#define RG_HID_PROTO_KEYBOARD HID_PROTOCOL_KEYBOARD
#define RG_HID_PROTO_MOUSE HID_PROTOCOL_MOUSE
#endif

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

#include <stdio.h>
#include <string.h>

#ifndef RG_USB_GAMEPAD_DEADZONE_PERCENT
#define RG_USB_GAMEPAD_DEADZONE_PERCENT 25
#endif

#ifndef RG_USB_GAMEPAD_BUTTON_MAP
#define RG_USB_GAMEPAD_BUTTON_MAP { \
    RG_KEY_A, RG_KEY_B, RG_KEY_X, RG_KEY_Y, \
    RG_KEY_L, RG_KEY_R, RG_KEY_SELECT, RG_KEY_START, \
    RG_KEY_MENU, RG_KEY_OPTION }
#endif

#define RG_HID_MAX_FIELDS 128
#define RG_HID_MAX_REPORTS 8
#define RG_HID_MAX_USAGES 64
#define RG_HID_REPORT_MAX 128
#define RG_HID_REPORT_IDS 256
#define RG_USB_HID_MAX_GAMEPADS 4
#define RG_USB_HID_MAX_DEVICES 8
#define RG_USB_HID_QUEUE_SIZE 16

#define RG_HID_PAGE_GENERIC_DESKTOP 0x01
#define RG_HID_PAGE_KEYBOARD 0x07
#define RG_HID_PAGE_BUTTON 0x09

#define RG_USB_HID_KEY_EVENTS 64
#define RG_USB_HID_KEY_BYTES 32

#define RG_HID_USAGE_X 0x30
#define RG_HID_USAGE_Y 0x31
#define RG_HID_USAGE_HAT 0x39

#define RG_HID_MAIN_INPUT 0x08
#define RG_HID_MAIN_OUTPUT 0x09
#define RG_HID_MAIN_COLLECTION 0x0A
#define RG_HID_MAIN_FEATURE 0x0B
#define RG_HID_MAIN_END_COLLECTION 0x0C

#define RG_HID_GLOBAL_USAGE_PAGE 0x00
#define RG_HID_GLOBAL_LOGICAL_MIN 0x01
#define RG_HID_GLOBAL_LOGICAL_MAX 0x02
#define RG_HID_GLOBAL_REPORT_SIZE 0x07
#define RG_HID_GLOBAL_REPORT_ID 0x08
#define RG_HID_GLOBAL_REPORT_COUNT 0x09
#define RG_HID_GLOBAL_PUSH 0x0A
#define RG_HID_GLOBAL_POP 0x0B

#define RG_HID_LOCAL_USAGE 0x00
#define RG_HID_LOCAL_USAGE_MIN 0x01
#define RG_HID_LOCAL_USAGE_MAX 0x02

typedef struct
{
    uint16_t report_id;
    uint16_t bit_offset;
    uint16_t segment_start;
    uint16_t segment_bits;
    int32_t logical_min;
    int32_t logical_max;
    uint16_t usage_page;
    uint16_t usage;
    uint8_t bit_size;
    bool is_constant;
    bool is_relative;
} rg_hid_field_t;

typedef struct
{
    uint16_t usage_page;
    int32_t logical_min;
    int32_t logical_max;
    uint32_t report_size;
    uint32_t report_count;
    uint8_t report_id;
} rg_hid_global_t;

typedef struct
{
    int device;
} rg_usb_hid_msg_t;

typedef struct
{
    rg_hid_handle_t handle;
    uint8_t tiny_daddr;
    uint8_t tiny_idx;
    rg_hid_field_t fields[RG_HID_MAX_FIELDS];
    int field_count;
    bool has_report_ids;
    bool opened;
    bool started;
    bool pending;
    bool is_keyboard;
    uint8_t keyboard_keys[RG_USB_HID_KEY_BYTES];
    uint32_t total_bits;
    uint16_t report_totals_id[RG_HID_MAX_REPORTS];
    uint32_t report_totals_bits[RG_HID_MAX_REPORTS];
    int report_totals_count;
    uint32_t report_state[RG_HID_REPORT_IDS];
    int debug_reports;
    bool is_mouse;
} rg_usb_hid_device_t;

typedef struct
{
    uint8_t usage;
    bool pressed;
} rg_usb_hid_key_event_t;

static rg_usb_hid_device_t s_devices[RG_USB_HID_MAX_DEVICES];
static volatile uint32_t s_device_states[RG_USB_HID_MAX_DEVICES];
static volatile int s_gamepad_slots[RG_USB_HID_MAX_GAMEPADS];
static volatile int s_gamepad_count;
static volatile uint32_t s_keyboard_gamepad_state;
static volatile bool s_keyboard_gamepad_enabled = true;
static volatile uint8_t s_keyboard_modifiers;
static QueueHandle_t s_hid_queue;
static QueueHandle_t s_key_queue;
static bool s_hid_installed;

static portMUX_TYPE s_mouse_mux = portMUX_INITIALIZER_UNLOCKED;
static int32_t s_mouse_dx;
static int32_t s_mouse_dy;
static uint8_t s_mouse_buttons;
static volatile int s_mouse_count;

static const uint32_t s_button_map[] = RG_USB_GAMEPAD_BUTTON_MAP;

typedef struct
{
    uint8_t usage;
    uint32_t key;
} rg_usb_hid_keymap_t;

// Navigation always, plus the layout emulators commonly use (Z/X/A/S and Q/W).
static const rg_usb_hid_keymap_t s_keyboard_map[] = {
    {0x28, RG_KEY_A},        // Enter
    {0x29, RG_KEY_B},        // Escape
    {0x2A, RG_KEY_B},        // Backspace
    {0x2C, RG_KEY_A},        // Space
    {0x2B, RG_KEY_SELECT},   // Tab
    {0x4F, RG_KEY_RIGHT},
    {0x50, RG_KEY_LEFT},
    {0x51, RG_KEY_DOWN},
    {0x52, RG_KEY_UP},
    {0x1D, RG_KEY_A},        // Z
    {0x1B, RG_KEY_B},        // X
    {0x04, RG_KEY_Y},        // A
    {0x16, RG_KEY_X},        // S
    {0x14, RG_KEY_L},        // Q
    {0x1A, RG_KEY_R},        // W
    {0x4A, RG_KEY_MENU},     // Home
};

static const uint32_t s_direction_map[8] = {
    RG_KEY_UP,
    RG_KEY_UP | RG_KEY_RIGHT,
    RG_KEY_RIGHT,
    RG_KEY_DOWN | RG_KEY_RIGHT,
    RG_KEY_DOWN,
    RG_KEY_DOWN | RG_KEY_LEFT,
    RG_KEY_LEFT,
    RG_KEY_UP | RG_KEY_LEFT,
};

static int rg_usb_hid_find_device(rg_hid_handle_t handle)
{
    for (int i = 0; i < RG_USB_HID_MAX_DEVICES; ++i)
        if (s_devices[i].handle == handle)
            return i;
    return -1;
}

static int rg_usb_hid_find_free_device(void)
{
    for (int i = 0; i < RG_USB_HID_MAX_DEVICES; ++i)
        if (!s_devices[i].handle)
            return i;
    return -1;
}

static void rg_usb_hid_register_gamepad(int slot)
{
    for (int i = 0; i < s_gamepad_count; ++i)
        if (s_gamepad_slots[i] == slot)
            return;
    if (s_gamepad_count >= RG_USB_HID_MAX_GAMEPADS)
        return;
    s_gamepad_slots[s_gamepad_count++] = slot;
}

static void rg_usb_hid_unregister_gamepad(int slot)
{
    for (int i = 0; i < s_gamepad_count; ++i)
    {
        if (s_gamepad_slots[i] != slot)
            continue;
        for (int j = i; j + 1 < s_gamepad_count; ++j)
            s_gamepad_slots[j] = s_gamepad_slots[j + 1];
        s_gamepad_count--;
        return;
    }
}

static void rg_usb_hid_queue_key(uint8_t usage, bool pressed)
{
    if (!s_key_queue)
        return;

    rg_usb_hid_key_event_t event = {.usage = usage, .pressed = pressed};
    if (xQueueSend(s_key_queue, &event, 0) != pdTRUE)
    {
        rg_usb_hid_key_event_t dropped;
        xQueueReceive(s_key_queue, &dropped, 0);
        xQueueSend(s_key_queue, &event, 0);
    }
}

static uint32_t rg_usb_hid_keyboard_gamepad_state(const uint8_t keys[RG_USB_HID_KEY_BYTES])
{
    uint32_t state = 0;

    for (size_t i = 0; i < RG_COUNT(s_keyboard_map); ++i)
    {
        uint8_t usage = s_keyboard_map[i].usage;
        if (keys[usage >> 3] & (1u << (usage & 7)))
            state |= s_keyboard_map[i].key;
    }

    return state;
}

static void rg_usb_hid_reset_keyboard_state(rg_usb_hid_device_t *device)
{
    for (int byte = 0; byte < RG_USB_HID_KEY_BYTES; ++byte)
    {
        uint8_t pressed = device->keyboard_keys[byte];
        while (pressed)
        {
            int bit = __builtin_ctz(pressed);
            rg_usb_hid_queue_key((uint8_t)(byte * 8 + bit), false);
            pressed &= (uint8_t)(pressed - 1);
        }
    }

    memset(device->keyboard_keys, 0, sizeof(device->keyboard_keys));
    s_keyboard_modifiers = 0;
    s_keyboard_gamepad_state = 0;
}

static void rg_usb_hid_reset_report_state(rg_usb_hid_device_t *device)
{
    if (!device)
        return;
    memset(device->report_state, 0, sizeof(device->report_state));
    device->debug_reports = 0;
    int slot = device - s_devices;
    if (slot >= 0 && slot < RG_USB_HID_MAX_DEVICES)
        s_device_states[slot] = 0;
    if (device->is_keyboard)
        rg_usb_hid_reset_keyboard_state(device);
    if (device->is_mouse)
    {
        portENTER_CRITICAL(&s_mouse_mux);
        s_mouse_dx = 0;
        s_mouse_dy = 0;
        s_mouse_buttons = 0;
        portEXIT_CRITICAL(&s_mouse_mux);
    }
}

static void rg_usb_hid_release_device(rg_usb_hid_device_t *device)
{
    if (!device || !device->handle)
        return;

    int slot = device - s_devices;
    if (device->started && !device->is_keyboard && !device->is_mouse)
        rg_usb_hid_unregister_gamepad(slot);
    if (device->started && device->is_mouse)
    {
        portENTER_CRITICAL(&s_mouse_mux);
        s_mouse_dx = 0;
        s_mouse_dy = 0;
        s_mouse_buttons = 0;
        if (s_mouse_count > 0)
            s_mouse_count--;
        portEXIT_CRITICAL(&s_mouse_mux);
    }

#if !CONFIG_IDF_TARGET_ESP32P4
    if (device->opened)
    {
        esp_err_t err = hid_host_device_close(device->handle);
        if (err != ESP_OK)
            RG_LOGW("rg_usb_hid: close failed: %s", esp_err_to_name(err));
    }
#endif

    memset(device, 0, sizeof(*device));
}

static int32_t rg_hid_sign_extend(uint32_t value, uint8_t bits)
{
    if (bits == 0 || bits >= 32)
        return (int32_t)value;
    uint32_t sign = 1u << (bits - 1);
    if (value & sign)
        value |= ~sign + 1u;
    return (int32_t)value;
}

static uint32_t rg_hid_read_bits(const uint8_t *data, size_t length, uint32_t bit_offset, uint8_t bit_size)
{
    uint32_t value = 0;
    for (uint8_t i = 0; i < bit_size; ++i)
    {
        uint32_t bit = bit_offset + i;
        uint32_t byte = bit >> 3;
        if (byte >= length)
            break;
        value |= ((data[byte] >> (bit & 7)) & 1u) << i;
    }
    return value;
}

static int32_t rg_hid_axis_percent(int32_t value, int32_t logical_min, int32_t logical_max)
{
    if (logical_max <= logical_min)
        return 0;
    int64_t span = (int64_t)logical_max - logical_min;
    int64_t percent = ((int64_t)value - logical_min) * 200 / span - 100;
    if (percent < -100)
        percent = -100;
    if (percent > 100)
        percent = 100;
    return (int32_t)percent;
}

static uint32_t rg_hid_hat_keys(int32_t value, int32_t logical_min, int32_t logical_max)
{
    int64_t span = (int64_t)logical_max - logical_min + 1;
    int64_t index = (int64_t)value - logical_min;

    if (logical_min == -1 && logical_max == 7)
        return (value >= 0 && value < 8) ? s_direction_map[value] : 0;
    if (index < 0)
        return 0;
    if (span >= 8)
        return (index < 8) ? s_direction_map[index] : 0;
    if (span == 4)
        return (index < 4) ? s_direction_map[index * 2] : 0;
    if (span == 2)
    {
        if (logical_min < 0)
            return (value < 0) ? RG_KEY_UP : (value > 0) ? RG_KEY_DOWN : 0;
        return (index == 0) ? RG_KEY_UP : (index == 1) ? RG_KEY_DOWN : 0;
    }
    return 0;
}

static void rg_hid_add_field(rg_usb_hid_device_t *device, const rg_hid_global_t *global,
                             uint32_t input_flags, uint32_t report_bits, uint32_t segment_start,
                             uint32_t segment_bits, uint32_t usage)
{
    if (input_flags & 0x01)
        return; // constant/padding: offsets are tracked by the caller, storing them wastes field budget
    if (device->field_count >= RG_HID_MAX_FIELDS)
        return;
    if (global->report_size == 0 || global->report_size > 32)
        return;

    rg_hid_field_t *field = &device->fields[device->field_count++];
    field->report_id = global->report_id;
    field->bit_offset = report_bits;
    field->segment_start = segment_start;
    field->segment_bits = segment_bits;
    field->bit_size = (uint8_t)global->report_size;
    field->logical_min = global->logical_min;
    field->logical_max = global->logical_max;
    field->usage_page = (uint16_t)(usage >> 16);
    field->usage = (uint16_t)(usage & 0xFFFF);
    field->is_constant = (input_flags & 0x01) != 0;
    field->is_relative = (input_flags & 0x04) != 0;
}

static int rg_usb_hid_parse_descriptor(rg_usb_hid_device_t *device, const uint8_t *desc, size_t length)
{
    rg_hid_global_t global = {0};
    rg_hid_global_t stack[4];
    int stack_depth = 0;
    uint32_t usages[RG_HID_MAX_USAGES];
    int usage_count = 0;
    uint32_t usage_min = 0;
    bool usage_min_set = false;
    uint32_t report_bits[RG_HID_REPORT_IDS] = {0};

    device->field_count = 0;
    device->has_report_ids = false;
    device->report_totals_count = 0;

    size_t pos = 0;
    while (pos < length)
    {
        uint8_t prefix = desc[pos++];

        if (prefix == 0xFE)
        {
            if (pos + 2 > length)
                break;
            uint8_t data_size = desc[pos++];
            pos++;
            pos += data_size;
            continue;
        }

        uint8_t size = prefix & 0x03;
        if (size == 3)
            size = 4;
        uint8_t type = (prefix >> 2) & 0x03;
        uint8_t tag = (prefix >> 4) & 0x0F;

        if (pos + size > length)
            break;

        uint32_t value = 0;
        for (uint8_t i = 0; i < size; ++i)
            value |= (uint32_t)desc[pos + i] << (i * 8);
        int32_t signed_value = rg_hid_sign_extend(value, (uint8_t)(size * 8));
        pos += size;

        if (type == 0)
        {
            if (tag == RG_HID_MAIN_INPUT)
            {
                uint32_t report_offset = report_bits[global.report_id];
                for (uint32_t i = 0; i < global.report_count; ++i)
                {
                    uint32_t usage = (i < (uint32_t)usage_count) ? usages[i] : 0;
                    rg_hid_add_field(device, &global, value, report_offset + i * global.report_size,
                                     report_offset, global.report_size * global.report_count, usage);
                }
                report_bits[global.report_id] += global.report_size * global.report_count;
                usage_count = 0;
                usage_min_set = false;
            }
            else if (tag == RG_HID_MAIN_OUTPUT || tag == RG_HID_MAIN_FEATURE)
            {
                usage_count = 0;
                usage_min_set = false;
            }
            else if (tag == RG_HID_MAIN_COLLECTION || tag == RG_HID_MAIN_END_COLLECTION)
            {
                usage_count = 0;
                usage_min_set = false;
            }
        }
        else if (type == 1)
        {
            switch (tag)
            {
            case RG_HID_GLOBAL_USAGE_PAGE:
                global.usage_page = (uint16_t)(value & 0xFFFF);
                break;
            case RG_HID_GLOBAL_LOGICAL_MIN:
                global.logical_min = signed_value;
                break;
            case RG_HID_GLOBAL_LOGICAL_MAX:
                global.logical_max = signed_value;
                break;
            case RG_HID_GLOBAL_REPORT_SIZE:
                global.report_size = value;
                break;
            case RG_HID_GLOBAL_REPORT_ID:
                global.report_id = (uint8_t)value;
                if (value != 0)
                    device->has_report_ids = true;
                break;
            case RG_HID_GLOBAL_REPORT_COUNT:
                global.report_count = value;
                break;
            case RG_HID_GLOBAL_PUSH:
                if (stack_depth < (int)RG_COUNT(stack))
                    stack[stack_depth++] = global;
                break;
            case RG_HID_GLOBAL_POP:
                if (stack_depth > 0)
                    global = stack[--stack_depth];
                break;
            default:
                break;
            }
        }
        else if (type == 2)
        {
            switch (tag)
            {
            case RG_HID_LOCAL_USAGE:
            {
                if (usage_count >= RG_HID_MAX_USAGES)
                    break;
                uint32_t usage = value;
                if (size != 4)
                    usage = ((uint32_t)global.usage_page << 16) | (value & 0xFFFF);
                else if ((usage >> 16) == 0)
                    usage |= (uint32_t)global.usage_page << 16;
                usages[usage_count++] = usage;
                break;
            }
            case RG_HID_LOCAL_USAGE_MIN:
                usage_min = value & 0xFFFF;
                usage_min_set = true;
                break;
            case RG_HID_LOCAL_USAGE_MAX:
                if (usage_min_set)
                {
                    uint32_t usage_max = value & 0xFFFF;
                    for (uint32_t u = usage_min; u <= usage_max && usage_count < RG_HID_MAX_USAGES; ++u)
                        usages[usage_count++] = ((uint32_t)global.usage_page << 16) | u;
                    usage_min_set = false;
                }
                break;
            default:
                break;
            }
        }
    }

    device->total_bits = 0;
    for (int i = 0; i < RG_HID_REPORT_IDS; ++i)
    {
        if (report_bits[i] > device->total_bits)
            device->total_bits = report_bits[i];
        if (report_bits[i] > 0 && device->report_totals_count < RG_HID_MAX_REPORTS)
        {
            device->report_totals_id[device->report_totals_count] = (uint16_t)i;
            device->report_totals_bits[device->report_totals_count] = report_bits[i];
            device->report_totals_count++;
        }
    }

    return device->field_count;
}

static void rg_usb_hid_process_report(rg_usb_hid_device_t *device, const uint8_t *data, size_t length)
{
    if (!device)
        return;

    int slot = device - s_devices;
    uint8_t report_id = 0;
    uint32_t base = 0;

    if (device->has_report_ids)
    {
        if (length == 0)
            return;
        report_id = data[0];
        base = 8;
        bool any_field = false;
        for (int i = 0; i < device->field_count; ++i)
            if (device->fields[i].report_id == report_id)
            {
                any_field = true;
                break;
            }
        if (!any_field)
        {
            // Some devices send a report ID not present in the descriptor
            // (e.g. SN30 Pro in Switch mode sends 0x81). Use a declared
            // report whose length matches, preferring one that has
            // non-constant fields (vendor reports may be all padding).
            for (int i = 0; i < device->report_totals_count; ++i)
            {
                if (device->report_totals_bits[i] + 8 != (uint32_t)length * 8)
                    continue;
                bool has_fields = false;
                for (int j = 0; j < device->field_count; ++j)
                    if (device->fields[j].report_id == device->report_totals_id[i])
                    {
                        has_fields = true;
                        break;
                    }
                if (has_fields)
                {
                    report_id = device->report_totals_id[i];
                    break;
                }
            }
        }
    }

    uint32_t report_bits = (uint32_t)length * 8;
    bool full_report = device->has_report_ids || (report_bits >= device->total_bits);
    uint8_t keyboard_keys[RG_USB_HID_KEY_BYTES] = {0};
    bool keyboard_report = false;
    int32_t mouse_dx = 0;
    int32_t mouse_dy = 0;
    uint8_t mouse_buttons = 0;
    bool mouse_move = false;
    bool mouse_buttons_seen = false;

    // Each report only updates the fields it actually carries. Some controllers
    // alternate between different (partial) report formats under the same report
    // id; overwriting the whole state there makes a held direction flicker.
    uint32_t value = 0;
    uint32_t mask = 0;

    for (int i = 0; i < device->field_count; ++i)
    {
        const rg_hid_field_t *field = &device->fields[i];
        if (field->report_id != report_id)
            continue;
        if (field->is_constant)
            continue;

        uint32_t offset;
        if (full_report)
            offset = base + field->bit_offset;
        else if (field->segment_bits == report_bits)
            offset = base + field->bit_offset - field->segment_start;
        else
            continue;

        if (offset + field->bit_size > report_bits)
            continue;

        uint32_t raw = rg_hid_read_bits(data, length, offset, field->bit_size);
        if (field->usage_page == RG_HID_PAGE_KEYBOARD)
        {
            // Array fields (boot keyboard) carry usage IDs as values; bitfield
            // fields (NKRO/modifiers) carry one bit per usage. A keyboard that
            // advertises an empty array still has modifier bitfields.
            if (field->bit_size >= 7)
            {
                uint8_t usage = (uint8_t)raw;
                if (usage >= 0x04 && usage <= 0xE7)
                    keyboard_keys[usage >> 3] |= (uint8_t)(1u << (usage & 7));
            }
            else if (field->bit_size == 1 && field->usage >= 0x04 && field->usage <= 0xE7)
            {
                if (raw != 0)
                {
                    uint8_t usage = (uint8_t)field->usage;
                    keyboard_keys[usage >> 3] |= (uint8_t)(1u << (usage & 7));
                }
            }
            keyboard_report = true;
            continue;
        }

        if (field->usage_page == RG_HID_PAGE_BUTTON)
        {
            if (device->is_mouse)
            {
                if (raw != 0)
                {
                    if (field->usage == 1)
                        mouse_buttons |= 0x01; /* left */
                    else if (field->usage == 2)
                        mouse_buttons |= 0x02; /* right */
                    else if (field->usage == 3)
                        mouse_buttons |= 0x04; /* middle */
                }
                mouse_buttons_seen = true;
            }
            else if (field->usage > 0 && field->usage <= RG_COUNT(s_button_map))
            {
                uint32_t key = s_button_map[field->usage - 1];
                mask |= key;
                if (raw != 0)
                    value |= key;
            }
            continue;
        }

        if (field->usage_page != RG_HID_PAGE_GENERIC_DESKTOP)
            continue;

        if (field->is_relative)
        {
            if (device->is_mouse)
            {
                // Relative axes are signed deltas even when the descriptor uses
                // an unsigned logical range (e.g. 0..255 for 8-bit two's complement).
                int32_t axis = rg_hid_sign_extend(raw, field->bit_size);
                if (field->usage == RG_HID_USAGE_X)
                {
                    mouse_dx += axis;
                    mouse_move = true;
                }
                else if (field->usage == RG_HID_USAGE_Y)
                {
                    mouse_dy += axis;
                    mouse_move = true;
                }
            }
            continue;
        }

        int32_t axis = (field->logical_min < 0) ? rg_hid_sign_extend(raw, field->bit_size) : (int32_t)raw;

        if (field->usage == RG_HID_USAGE_X || field->usage == RG_HID_USAGE_Y)
        {
            int32_t percent = rg_hid_axis_percent(axis, field->logical_min, field->logical_max);
            if (field->usage == RG_HID_USAGE_X)
            {
                mask |= RG_KEY_LEFT | RG_KEY_RIGHT;
                if (percent > RG_USB_GAMEPAD_DEADZONE_PERCENT)
                    value |= RG_KEY_RIGHT;
                else if (percent < -RG_USB_GAMEPAD_DEADZONE_PERCENT)
                    value |= RG_KEY_LEFT;
            }
            else
            {
                mask |= RG_KEY_UP | RG_KEY_DOWN;
                if (percent > RG_USB_GAMEPAD_DEADZONE_PERCENT)
                    value |= RG_KEY_DOWN;
                else if (percent < -RG_USB_GAMEPAD_DEADZONE_PERCENT)
                    value |= RG_KEY_UP;
            }
        }
        else if (field->usage == RG_HID_USAGE_HAT)
        {
            mask |= RG_KEY_UP | RG_KEY_DOWN | RG_KEY_LEFT | RG_KEY_RIGHT;
            value |= rg_hid_hat_keys(axis, field->logical_min, field->logical_max);
        }
    }

    if (device->is_keyboard && keyboard_report)
    {
        for (int byte = 0; byte < RG_USB_HID_KEY_BYTES; ++byte)
        {
            uint8_t changed = device->keyboard_keys[byte] ^ keyboard_keys[byte];
            while (changed)
            {
                int bit = __builtin_ctz(changed);
                bool pressed = (keyboard_keys[byte] >> bit) & 1;
                rg_usb_hid_queue_key((uint8_t)(byte * 8 + bit), pressed);
                changed &= (uint8_t)(changed - 1);
            }
        }

        memcpy(device->keyboard_keys, keyboard_keys, sizeof(device->keyboard_keys));

        uint8_t modifiers = 0;
        for (int i = 0; i < 8; ++i)
        {
            uint8_t usage = (uint8_t)(0xE0 + i);
            if (keyboard_keys[usage >> 3] & (1u << (usage & 7)))
                modifiers |= (uint8_t)(1u << i);
        }
        s_keyboard_modifiers = modifiers;
        s_keyboard_gamepad_state = s_keyboard_gamepad_enabled
            ? rg_usb_hid_keyboard_gamepad_state(device->keyboard_keys)
            : 0;
    }

    if (device->is_mouse && (mouse_move || mouse_buttons_seen))
    {
        portENTER_CRITICAL(&s_mouse_mux);
        s_mouse_dx += mouse_dx;
        s_mouse_dy += mouse_dy;
        if (mouse_buttons_seen)
            s_mouse_buttons = mouse_buttons;
        portEXIT_CRITICAL(&s_mouse_mux);
    }

    uint32_t state = (device->report_state[report_id] & ~mask) | value;
    device->report_state[report_id] = state;

    uint32_t previous = s_device_states[slot];
    uint32_t combined = 0;
    for (int i = 0; i < RG_HID_REPORT_IDS; ++i)
        combined |= device->report_state[i];
    if (!device->is_keyboard && !device->is_mouse)
        s_device_states[slot] = combined;

    bool idle_report =
        (length == 2 && data[0] == 0x00 && data[1] == 0x0E) ||
        (length == 4 && data[0] == 0xFF && data[1] == 0x07 &&
         data[2] == 0x00 && data[3] == 0x08);
    bool interesting = !idle_report || combined != previous;
    if (interesting && device->debug_reports < 512)
    {
        char hex[49];
        int off = 0;
        size_t count = length < 16 ? length : 16;
        for (size_t i = 0; i < count; ++i)
            off += snprintf(hex + off, sizeof(hex) - off, "%02X ", data[i]);
        RG_LOGI("rg_usb_hid: %d state=%08X prev=%08X id=%u len=%u mdx=%d mdy=%d data=%s",
                slot, (unsigned)combined, (unsigned)previous, report_id, (unsigned)length,
                (int)mouse_dx, (int)mouse_dy, hex);
        device->debug_reports++;
    }
}

/* Shared by the esp-usb task (non-P4) and TinyUSB callbacks (P4). proto uses
 * RG_HID_PROTO_* values (identical codes in both stacks: none=0, kbd=1, mouse=2). */
static bool rg_usb_hid_classify(rg_usb_hid_device_t *device, int proto)
{
    device->is_keyboard = false;
    device->is_mouse = false;
    bool relative_xy = false;
    bool has_gamepad_controls = false;
    for (int i = 0; i < device->field_count; ++i)
    {
        const rg_hid_field_t *field = &device->fields[i];
        if (field->usage_page == RG_HID_PAGE_KEYBOARD)
            device->is_keyboard = true;
        else if (field->usage_page == RG_HID_PAGE_GENERIC_DESKTOP && field->is_relative &&
                 (field->usage == RG_HID_USAGE_X || field->usage == RG_HID_USAGE_Y))
            relative_xy = true;
        if (field->usage_page == RG_HID_PAGE_BUTTON)
            has_gamepad_controls = true;
        else if (field->usage_page == RG_HID_PAGE_GENERIC_DESKTOP &&
                 (field->usage == RG_HID_USAGE_X || field->usage == RG_HID_USAGE_Y ||
                  field->usage == RG_HID_USAGE_HAT))
            has_gamepad_controls = true;
    }
    if (!device->is_keyboard && (proto == RG_HID_PROTO_MOUSE || relative_xy))
        device->is_mouse = true;
    return !device->is_keyboard && !device->is_mouse && has_gamepad_controls;
}

/* Synthesize a minimal boot-report layout (mouse/keyboard) when no usable
 * report descriptor fields were parsed. Returns field count. */
static int rg_usb_hid_make_boot_fields(rg_usb_hid_device_t *device, int proto)
{
    device->field_count = 0;
    device->has_report_ids = false;
    device->total_bits = 0;
    if (proto == RG_HID_PROTO_MOUSE)
    {
        // Boot mouse: buttons (byte0 bits0-2), X (byte1), Y (byte2), relative.
        rg_hid_global_t g = {.usage_page = RG_HID_PAGE_BUTTON, .logical_min = 0, .logical_max = 1, .report_size = 1, .report_count = 1, .report_id = 0};
        uint32_t u = ((uint32_t)RG_HID_PAGE_BUTTON << 16) | 1;
        rg_hid_add_field(device, &g, 0x02, 0, 0, 8 * 3, u);
        u = ((uint32_t)RG_HID_PAGE_BUTTON << 16) | 2;
        rg_hid_add_field(device, &g, 0x02, 1, 0, 8 * 3, u);
        u = ((uint32_t)RG_HID_PAGE_BUTTON << 16) | 3;
        rg_hid_add_field(device, &g, 0x02, 2, 0, 8 * 3, u);
        rg_hid_global_t gx = {.usage_page = RG_HID_PAGE_GENERIC_DESKTOP, .logical_min = -127, .logical_max = 127, .report_size = 8, .report_count = 1, .report_id = 0};
        rg_hid_add_field(device, &gx, 0x06, 8, 0, 8 * 3, ((uint32_t)RG_HID_PAGE_GENERIC_DESKTOP << 16) | RG_HID_USAGE_X);
        rg_hid_add_field(device, &gx, 0x06, 16, 0, 8 * 3, ((uint32_t)RG_HID_PAGE_GENERIC_DESKTOP << 16) | RG_HID_USAGE_Y);
        device->total_bits = 24;
        device->is_mouse = true;
        device->is_keyboard = false;
    }
    else if (proto == RG_HID_PROTO_KEYBOARD)
    {
        // Boot keyboard: [mod][res][k1..k6] = 8 bytes
        rg_hid_global_t gm = {.usage_page = RG_HID_PAGE_KEYBOARD, .logical_min = 0, .logical_max = 1, .report_size = 1, .report_count = 1, .report_id = 0};
        for (int i = 0; i < 8; ++i)
            rg_hid_add_field(device, &gm, 0, (uint32_t)i, 0, 64, ((uint32_t)RG_HID_PAGE_KEYBOARD << 16) | (0xE0 + i));
        rg_hid_global_t gk = {.usage_page = RG_HID_PAGE_KEYBOARD, .logical_min = 0, .logical_max = 255, .report_size = 8, .report_count = 1, .report_id = 0};
        for (int i = 0; i < 6; ++i)
            rg_hid_add_field(device, &gk, 0, 16 + (uint32_t)i * 8, 0, 64, ((uint32_t)RG_HID_PAGE_KEYBOARD << 16) | 0);
        device->total_bits = 64;
        device->is_keyboard = true;
        device->is_mouse = false;
    }
    return device->field_count;
}

#if !CONFIG_IDF_TARGET_ESP32P4

static void rg_usb_hid_interface_cb(hid_host_device_handle_t handle,
                                    const hid_host_interface_event_t event,
                                    void *arg)
{
    rg_usb_hid_device_t *device = arg;

    if (!device || device->handle != handle)
    {
        int slot = rg_usb_hid_find_device(handle);
        device = slot >= 0 ? &s_devices[slot] : NULL;
    }
    if (!device)
        return;

    switch (event)
    {
    case HID_HOST_INTERFACE_EVENT_INPUT_REPORT:
    {
        uint8_t data[RG_HID_REPORT_MAX];
        size_t length = 0;
        if (hid_host_device_get_raw_input_report_data(handle, data, sizeof(data), &length) == ESP_OK)
            rg_usb_hid_process_report(device, data, length);
        break;
    }
    case HID_HOST_INTERFACE_EVENT_TRANSFER_ERROR:
        rg_usb_hid_reset_report_state(device);
        break;
    case HID_HOST_INTERFACE_EVENT_DISCONNECTED:
        rg_usb_hid_release_device(device);
        break;
    default:
        break;
    }
}

static void rg_usb_hid_task(void *arg)
{
    (void)arg;
    rg_usb_hid_msg_t msg;

    while (xQueueReceive(s_hid_queue, &msg, portMAX_DELAY) == pdTRUE)
    {
        if (msg.device < 0 || msg.device >= RG_USB_HID_MAX_DEVICES)
            continue;

        rg_usb_hid_device_t *device = &s_devices[msg.device];
        hid_host_device_handle_t handle = device->handle;
        if (!handle || device->started)
        {
            device->pending = false;
            continue;
        }

        hid_host_dev_params_t params;
        if (hid_host_device_get_params(handle, &params) != ESP_OK)
        {
            RG_LOGW("rg_usb_hid: get params failed (slot %d)", msg.device);
            device->pending = false;
            rg_usb_hid_release_device(device);
            continue;
        }

        RG_LOGI("rg_usb_hid: slot %d addr=%u iface=%u proto=%u sub=%u",
                msg.device, params.addr, params.iface_num, params.proto, params.sub_class);

        if (params.proto != HID_PROTOCOL_NONE && params.proto != HID_PROTOCOL_KEYBOARD &&
            params.proto != HID_PROTOCOL_MOUSE)
        {
            RG_LOGW("rg_usb_hid: unsupported HID proto %u (slot %d)", params.proto, msg.device);
            device->pending = false;
            rg_usb_hid_release_device(device);
            continue;
        }

        const hid_host_device_config_t config = {
            .callback = rg_usb_hid_interface_cb,
            .callback_arg = device,
        };

        esp_err_t err = hid_host_device_open(handle, &config);
        if (err != ESP_OK)
        {
            RG_LOGW("rg_usb_hid: open failed: %s (slot %d)", esp_err_to_name(err), msg.device);
            device->pending = false;
            rg_usb_hid_release_device(device);
            continue;
        }
        device->opened = true;

        size_t desc_len = 0;
        uint8_t *desc = hid_host_get_report_descriptor(handle, &desc_len);
        int fields = desc ? rg_usb_hid_parse_descriptor(device, desc, desc_len) : 0;
        if (desc && desc_len)
        {
            for (size_t i = 0; i < desc_len; i += 16)
            {
                char hex[49];
                int off = 0;
                size_t count = (desc_len - i) < 16 ? (desc_len - i) : 16;
                for (size_t j = 0; j < count; ++j)
                    off += snprintf(hex + off, sizeof(hex) - off, "%02X ", desc[i + j]);
                RG_LOGI("rg_usb_hid: desc[%u] %s", (unsigned)i, hex);
            }
        }
        if (fields <= 0)
        {
            // Some mice/keyboards behind hubs behave poorly in report-protocol mode
            // or expose odd descriptors. Fall back to boot protocol for mouse/keyboard.
            if (params.proto == HID_PROTOCOL_MOUSE || params.proto == HID_PROTOCOL_KEYBOARD)
            {
                RG_LOGW("rg_usb_hid: no usable descriptor, trying boot protocol (slot %d proto=%u)",
                        msg.device, params.proto);
                esp_err_t e1 = hid_class_request_set_protocol(handle,
                    params.proto == HID_PROTOCOL_KEYBOARD ? HID_REPORT_PROTOCOL_BOOT
                                                          : HID_REPORT_PROTOCOL_BOOT);
                esp_err_t e2 = hid_class_request_set_idle(handle, 0, 0);
                if (e1 != ESP_OK)
                    RG_LOGW("rg_usb_hid: set_protocol failed: %s", esp_err_to_name(e1));
                if (e2 != ESP_OK)
                    RG_LOGW("rg_usb_hid: set_idle failed: %s", esp_err_to_name(e2));

                fields = rg_usb_hid_make_boot_fields(device, params.proto);
            }

            if (fields <= 0)
            {
                RG_LOGW("rg_usb_hid: no usable report fields (slot %d)", msg.device);
                device->pending = false;
                rg_usb_hid_release_device(device);
                continue;
            }
        }

        const bool is_gamepad = rg_usb_hid_classify(device, params.proto);

        for (int i = 0; i < device->field_count; ++i)
        {
            const rg_hid_field_t *field = &device->fields[i];
            if (field->usage_page == RG_HID_PAGE_GENERIC_DESKTOP &&
                (field->usage == RG_HID_USAGE_X || field->usage == RG_HID_USAGE_Y ||
                 field->usage == RG_HID_USAGE_HAT))
                RG_LOGI("rg_usb_hid: %d axis usage=0x%02X id=%u bits=%u min=%d max=%d",
                        msg.device, field->usage, field->report_id, field->bit_size,
                        (int)field->logical_min, (int)field->logical_max);
            RG_LOGI("rg_usb_hid: %d field page=0x%04X usage=0x%04X id=%u off=%u bits=%u min=%d max=%d const=%u rel=%u",
                    msg.device, field->usage_page, field->usage, field->report_id, field->bit_offset,
                    field->bit_size, (int)field->logical_min, (int)field->logical_max,
                    field->is_constant, field->is_relative);
        }

        if (device->is_mouse)
        {
            portENTER_CRITICAL(&s_mouse_mux);
            s_mouse_count++;
            portEXIT_CRITICAL(&s_mouse_mux);
        }
        else if (is_gamepad)
        {
            rg_usb_hid_register_gamepad(msg.device);
        }

        rg_usb_hid_reset_report_state(device);
        device->started = true;
        device->pending = false;

        err = hid_host_device_start(handle);
        if (err != ESP_OK)
        {
            RG_LOGW("rg_usb_hid: start failed: %s (slot %d)", esp_err_to_name(err), msg.device);
            rg_usb_hid_release_device(device);
            continue;
        }

        RG_LOGI("rg_usb_hid: %s %d connected (addr=%u iface=%u proto=%u, %d fields)",
                device->is_keyboard ? "keyboard" : device->is_mouse ? "mouse" : is_gamepad ? "gamepad" : "device",
                msg.device, params.addr, params.iface_num, params.proto, fields);
    }
}

static void rg_usb_hid_device_cb(hid_host_device_handle_t handle,
                                 const hid_host_driver_event_t event,
                                 void *arg)
{
    (void)arg;

    if (event != HID_HOST_DRIVER_EVENT_CONNECTED || !s_hid_queue)
        return;

    int slot = rg_usb_hid_find_device(handle);
    if (slot < 0)
    {
        slot = rg_usb_hid_find_free_device();
        if (slot < 0)
        {
            RG_LOGW("rg_usb_hid: no free device slot (max %d)", RG_USB_HID_MAX_DEVICES);
            return;
        }
        rg_usb_hid_device_t *device = &s_devices[slot];
        memset(device, 0, sizeof(*device));
        device->handle = handle;
    }

    rg_usb_hid_device_t *device = &s_devices[slot];
    if (device->started || device->pending)
        return;

    device->pending = true;
    rg_usb_hid_msg_t msg = {.device = slot};
    if (xQueueSend(s_hid_queue, &msg, 0) != pdTRUE)
    {
        device->pending = false;
        RG_LOGW("rg_usb_hid: queue full, dropping device %d", slot);
    }
    else
    {
        RG_LOGI("rg_usb_hid: queued HID interface (slot %d)", slot);
    }
}


#endif /* !CONFIG_IDF_TARGET_ESP32P4 */

#if CONFIG_IDF_TARGET_ESP32P4
/* TinyUSB HID callbacks (P4). Reports feed the same parser/state as esp-usb,
 * so the public rg_usb_hid_* API is unchanged for rg_input.c et al. */
static rg_hid_handle_t rg_usb_hid_tiny_key(uint8_t daddr, uint8_t idx)
{
    return ((rg_hid_handle_t)daddr << 8) | idx;
}

static int rg_usb_hid_find_tiny(uint8_t daddr, uint8_t idx)
{
    return rg_usb_hid_find_device(rg_usb_hid_tiny_key(daddr, idx));
}

void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t idx, const uint8_t *report_desc, uint16_t desc_len)
{
    int slot = rg_usb_hid_find_free_device();
    if (slot < 0)
    {
        RG_LOGW("rg_usb_hid: no free device slot (max %d)", RG_USB_HID_MAX_DEVICES);
        return;
    }

    rg_usb_hid_device_t *device = &s_devices[slot];
    memset(device, 0, sizeof(*device));
    device->handle = rg_usb_hid_tiny_key(dev_addr, idx);
    device->tiny_daddr = dev_addr;
    device->tiny_idx = idx;
    device->opened = true;

    const int proto = tuh_hid_interface_protocol(dev_addr, idx);
    RG_LOGI("rg_usb_hid: slot %d addr=%u idx=%u proto=%u desc_len=%u",
            slot, dev_addr, idx, proto, desc_len);

    int fields = (report_desc && desc_len) ? rg_usb_hid_parse_descriptor(device, report_desc, desc_len) : 0;
    bool boot_synth = false;
    if (fields <= 0 && (proto == RG_HID_PROTO_MOUSE || proto == RG_HID_PROTO_KEYBOARD))
    {
        RG_LOGW("rg_usb_hid: no usable descriptor, trying boot protocol (slot %d proto=%d)", slot, proto);
        tuh_hid_set_protocol(dev_addr, idx, HID_PROTOCOL_BOOT);
        fields = rg_usb_hid_make_boot_fields(device, proto);
        boot_synth = fields > 0;
    }
    if (!boot_synth)
    {
        // Descriptor-driven parsing requires report-format reports; boot
        // format is fixed [buttons,X,Y] and mismatches nonstandard layouts.
        tuh_hid_set_protocol(dev_addr, idx, HID_PROTOCOL_REPORT);
    }
    if (fields <= 0)
    {
        RG_LOGW("rg_usb_hid: no usable report fields (slot %d)", slot);
        rg_usb_hid_release_device(device);
        return;
    }

    const bool is_gamepad = rg_usb_hid_classify(device, proto);

    for (int i = 0; i < device->field_count; ++i)
    {
        const rg_hid_field_t *field = &device->fields[i];
        RG_LOGI("rg_usb_hid: %d field page=0x%04X usage=0x%04X id=%u off=%u bits=%u min=%d max=%d const=%u rel=%u",
                slot, field->usage_page, field->usage, field->report_id, field->bit_offset,
                field->bit_size, (int)field->logical_min, (int)field->logical_max,
                field->is_constant, field->is_relative);
    }

    if (device->is_mouse)
    {
        portENTER_CRITICAL(&s_mouse_mux);
        s_mouse_count++;
        portEXIT_CRITICAL(&s_mouse_mux);
    }
    else if (is_gamepad)
    {
        rg_usb_hid_register_gamepad(slot);
    }

    rg_usb_hid_reset_report_state(device);
    device->started = true;

    RG_LOGI("rg_usb_hid: %s %d connected (addr=%u idx=%u proto=%d, %d fields)",
            device->is_keyboard ? "keyboard" : device->is_mouse ? "mouse" : is_gamepad ? "gamepad" : "device",
            slot, dev_addr, idx, proto, fields);

    if (!tuh_hid_receive_report(dev_addr, idx))
        RG_LOGW("rg_usb_hid: receive_report queue failed (slot %d)", slot);
}


/* --- XInput driver (SN30 Pro wired, VID 045e PID 028e, interface 0) ---
 * The wired SN30 Pro auto-detects the host: it briefly presents as a
 * Switch Pro HID, then re-enumerates as an XInput (Xbox 360) vendor
 * device. Input reports (20 bytes) on interface 0 interrupt IN:
 *   [0]=0x00 [1]=0x14, buttons LE16 @2, LT @4, RT @5,
 *   LX/LY/RX/RY s16LE @6/8/10/12. Sent after an init OUT packet. */
#define RG_XINPUT_VID 0x045E
#define RG_XINPUT_PID 0x028E

static uint8_t s_xin_daddr;
static uint8_t s_xin_ep_in;
static uint8_t s_xin_ep_out;
static int s_xin_slot = -1;
static uint8_t s_xin_buf[64];
static uint8_t s_xout_packet[20] = {0x05, 0xff, 0x00, 0xff};
static bool s_xin_active;

static void rg_xinput_release(void)
{
    if (s_xin_slot >= 0)
    {
        rg_usb_hid_release_device(&s_devices[s_xin_slot]);
        s_xin_slot = -1;
    }
    s_xin_active = false;
}

static void rg_xinput_process(const uint8_t *data, uint32_t length)
{
    if (s_xin_slot < 0 || length < 14)
        return;

    uint16_t buttons = (uint16_t)data[2] | ((uint16_t)data[3] << 8);
    uint32_t state = 0;
    if (buttons & 0x0001) state |= RG_KEY_UP;
    if (buttons & 0x0002) state |= RG_KEY_DOWN;
    if (buttons & 0x0004) state |= RG_KEY_LEFT;
    if (buttons & 0x0008) state |= RG_KEY_RIGHT;
    if (buttons & 0x0010) state |= RG_KEY_START;
    if (buttons & 0x0020) state |= RG_KEY_SELECT;
    if (buttons & 0x0100) state |= RG_KEY_L;
    if (buttons & 0x0200) state |= RG_KEY_R;
    if (buttons & 0x0400) state |= RG_KEY_MENU;
    if (buttons & 0x1000) state |= RG_KEY_A;
    if (buttons & 0x2000) state |= RG_KEY_B;
    if (buttons & 0x4000) state |= RG_KEY_X;
    if (buttons & 0x8000) state |= RG_KEY_Y;
    if (data[4] > 128) state |= RG_KEY_L; // LT trigger
    if (data[5] > 128) state |= RG_KEY_R; // RT trigger

    int32_t lx = (int16_t)((uint16_t)data[6] | ((uint16_t)data[7] << 8));
    int32_t ly = (int16_t)((uint16_t)data[8] | ((uint16_t)data[9] << 8));
    int32_t px = rg_hid_axis_percent(lx, -32768, 32767);
    int32_t py = rg_hid_axis_percent(ly, -32768, 32767);
    if (px > RG_USB_GAMEPAD_DEADZONE_PERCENT) state |= RG_KEY_RIGHT;
    else if (px < -RG_USB_GAMEPAD_DEADZONE_PERCENT) state |= RG_KEY_LEFT;
    // XInput LY is signed with up = positive (unlike HID unsigned Y).
    if (py > RG_USB_GAMEPAD_DEADZONE_PERCENT) state |= RG_KEY_UP;
    else if (py < -RG_USB_GAMEPAD_DEADZONE_PERCENT) state |= RG_KEY_DOWN;

    s_device_states[s_xin_slot] = state;
}

static void rg_xinput_in_cb(tuh_xfer_t *xfer);

static bool rg_xinput_arm_in(void)
{
    tuh_xfer_t xfer = {
        .daddr = s_xin_daddr,
        .ep_addr = s_xin_ep_in,
        .buffer = s_xin_buf,
        .complete_cb = rg_xinput_in_cb,
    };
    xfer.buflen = sizeof(s_xin_buf);
    return tuh_edpt_xfer(&xfer);
}

static void rg_xinput_in_cb(tuh_xfer_t *xfer)
{
    if (!s_xin_active)
        return;
    if (xfer->result != XFER_RESULT_SUCCESS)
    {
        RG_LOGW("rg_usb_hid: xinput IN failed result=%d", (int)xfer->result);
        rg_xinput_release();
        return;
    }
    rg_xinput_process(s_xin_buf, xfer->actual_len);
    if (!rg_xinput_arm_in())
    {
        RG_LOGW("rg_usb_hid: xinput re-arm failed");
        rg_xinput_release();
    }
}

static void rg_xinput_out_cb(tuh_xfer_t *xfer)
{
    RG_LOGI("rg_usb_hid: xinput OUT init done result=%d len=%u", (int)xfer->result, (unsigned)xfer->actual_len);
}

static void rg_xinput_start(uint8_t daddr, const tusb_desc_endpoint_t *ep_in, const tusb_desc_endpoint_t *ep_out)
{
    if (s_xin_active)
        return;

    int slot = rg_usb_hid_find_free_device();
    if (slot < 0)
    {
        RG_LOGW("rg_usb_hid: xinput no free device slot");
        return;
    }
    rg_usb_hid_device_t *device = &s_devices[slot];
    memset(device, 0, sizeof(*device));
    device->handle = ((rg_hid_handle_t)daddr << 8) | 0xFF;
    device->tiny_daddr = daddr;
    device->opened = true;

    s_xin_ep_out = 0;
    if (ep_out && tuh_edpt_open(daddr, ep_out))
    {
        s_xin_ep_out = ep_out->bEndpointAddress;
        RG_LOGI("rg_usb_hid: xinput opened OUT ep=%02x", ep_out->bEndpointAddress);
    }
    if (!tuh_edpt_open(daddr, ep_in))
    {
        RG_LOGW("rg_usb_hid: xinput open IN ep=%02x failed", ep_in->bEndpointAddress);
        rg_usb_hid_release_device(device);
        return;
    }

    s_xin_daddr = daddr;
    s_xin_ep_in = ep_in->bEndpointAddress;
    s_xin_slot = slot;
    s_xin_active = true;

    rg_usb_hid_register_gamepad(slot);
    device->started = true;
    RG_LOGI("rg_usb_hid: xinput gamepad %d connected (addr=%u ep=%02x)", slot, daddr, s_xin_ep_in);

    if (!rg_xinput_arm_in())
    {
        RG_LOGW("rg_usb_hid: xinput arm IN failed");
        rg_xinput_release();
        return;
    }
    if (s_xin_ep_out)
    {
        // XInput pads may not send input until this power/init packet (xpad sends it too).
        tuh_xfer_t out_xfer = {
            .daddr = daddr,
            .ep_addr = s_xin_ep_out,
            .buffer = s_xout_packet,
            .complete_cb = rg_xinput_out_cb,
        };
        out_xfer.buflen = sizeof(s_xout_packet);
        if (!tuh_edpt_xfer(&out_xfer))
            RG_LOGW("rg_usb_hid: xinput OUT init queue failed");
    }
}

static uint8_t s_cfg_desc_buf[512];

static void rg_cfg_desc_cb(tuh_xfer_t *xfer)
{
    uint8_t dev_addr = xfer->daddr;
    if (xfer->result != XFER_RESULT_SUCCESS)
    {
        RG_LOGW("rg_usb_hid: cfgdesc addr=%u failed result=%d", dev_addr, (int)xfer->result);
        return;
    }
    uint16_t total = xfer->actual_len;
    if (total >= 4)
        total = (uint16_t)(s_cfg_desc_buf[2] | (s_cfg_desc_buf[3] << 8));
    if (total > xfer->actual_len)
        total = xfer->actual_len;
    RG_LOGI("rg_usb_hid: cfgdesc addr=%u len=%u", dev_addr, (unsigned)total);
    uint16_t off = 0;
    uint8_t cur_itf = 0xFF;
    tusb_desc_endpoint_t ep_in = {0}, ep_out = {0};
    bool have_in = false, have_out = false;
    while (off + 2 <= total)
    {
        uint8_t len = s_cfg_desc_buf[off];
        uint8_t type = s_cfg_desc_buf[off + 1];
        if (len < 2 || off + len > total)
            break;
        if (type == 4 && len >= 9) // interface
        {
            cur_itf = s_cfg_desc_buf[off + 2];
            RG_LOGI("rg_usb_hid: cfgdesc itf num=%u alt=%u eps=%u class=%02x sub=%02x proto=%02x",
                    s_cfg_desc_buf[off + 2], s_cfg_desc_buf[off + 3], s_cfg_desc_buf[off + 4],
                    s_cfg_desc_buf[off + 5], s_cfg_desc_buf[off + 6], s_cfg_desc_buf[off + 7]);
        }
        else if (type == 5 && len >= 7) // endpoint
        {
            if (cur_itf == 0 && (s_cfg_desc_buf[off + 2] & 0x80) && !have_in)
            {
                memcpy(&ep_in, s_cfg_desc_buf + off, sizeof(ep_in));
                have_in = true;
            }
            else if (cur_itf == 0 && !(s_cfg_desc_buf[off + 2] & 0x80) && !have_out)
            {
                memcpy(&ep_out, s_cfg_desc_buf + off, sizeof(ep_out));
                have_out = true;
            }
            RG_LOGI("rg_usb_hid: cfgdesc ep addr=%02x attr=%02x mps=%u int=%u",
                    s_cfg_desc_buf[off + 2], s_cfg_desc_buf[off + 3],
                    (unsigned)(s_cfg_desc_buf[off + 4] | (s_cfg_desc_buf[off + 5] << 8)),
                    s_cfg_desc_buf[off + 6]);
        }
        else if (type == 0x21 && len >= 9) // HID
        {
            RG_LOGI("rg_usb_hid: cfgdesc hidclass len=%u reportlen=%u", len,
                    (unsigned)(s_cfg_desc_buf[off + 7] | (s_cfg_desc_buf[off + 8] << 8)));
        }
        off += len;
    }

    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(dev_addr, &vid, &pid);
    if (have_in && vid == RG_XINPUT_VID && pid == RG_XINPUT_PID)
        rg_xinput_start(dev_addr, &ep_in, have_out ? &ep_out : NULL);
}

void tuh_mount_cb(uint8_t dev_addr)
{
    uint16_t vid = 0, pid = 0;
    tuh_vid_pid_get(dev_addr, &vid, &pid);
    RG_LOGI("rg_usb_hid: USB device mounted addr=%u speed=%u vid=%04x pid=%04x",
            dev_addr, (unsigned)tuh_speed_get(dev_addr), vid, pid);
    if (!tuh_descriptor_get_configuration(dev_addr, 0, s_cfg_desc_buf, sizeof(s_cfg_desc_buf), rg_cfg_desc_cb, 0))
        RG_LOGW("rg_usb_hid: cfgdesc queue failed addr=%u", dev_addr);
}

void tuh_umount_cb(uint8_t dev_addr)
{
    RG_LOGI("rg_usb_hid: USB device unmounted addr=%u", dev_addr);
    if (s_xin_active && s_xin_daddr == dev_addr)
        rg_xinput_release();
}

void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t idx)
{
    int slot = rg_usb_hid_find_tiny(dev_addr, idx);
    RG_LOGI("rg_usb_hid: HID unmounted addr=%u idx=%u slot=%d", dev_addr, idx, slot);
    if (slot >= 0)
        rg_usb_hid_release_device(&s_devices[slot]);
}

void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t idx, const uint8_t *report, uint16_t len)
{
    int slot = rg_usb_hid_find_tiny(dev_addr, idx);
    if (slot < 0)
        return;

    rg_usb_hid_process_report(&s_devices[slot], report, len);

    if (!tuh_hid_receive_report(dev_addr, idx))
        RG_LOGW("rg_usb_hid: re-arm receive failed (slot %d)", slot);
}

void tuh_hid_report_failed_cb(uint8_t dev_addr, uint8_t idx, xfer_result_t result)
{
    int slot = rg_usb_hid_find_tiny(dev_addr, idx);
    if (slot < 0)
        return;

    RG_LOGW("rg_usb_hid: report failed addr=%u idx=%u slot=%d result=%d", dev_addr, idx, slot, (int)result);
    rg_usb_hid_reset_report_state(&s_devices[slot]);
    if (result != XFER_RESULT_STALLED && result != XFER_RESULT_ABORTED)
        tuh_hid_receive_report(dev_addr, idx);
}

esp_err_t rg_usb_hid_init(void)
{
    // TinyUSB itself is initialized by rg_storage_usb_init()'s host task
    // (tusb_init on rhport 1) before calling us; HID devices arrive via callbacks.
    if (s_hid_installed)
        return ESP_OK;

    if (!s_key_queue)
    {
        s_key_queue = xQueueCreate(RG_USB_HID_KEY_EVENTS, sizeof(rg_usb_hid_key_event_t));
        if (!s_key_queue)
            return ESP_ERR_NO_MEM;
    }

    s_hid_queue = NULL; // esp-usb task queue unused on TinyUSB path
    s_keyboard_gamepad_state = 0;
    s_keyboard_modifiers = 0;

    s_hid_installed = true;
    RG_LOGI("rg_usb_hid: ready (TinyUSB)");
    return ESP_OK;
}

void rg_usb_hid_deinit(void)
{
    for (int i = 0; i < RG_USB_HID_MAX_DEVICES; ++i)
        rg_usb_hid_release_device(&s_devices[i]);

    if (s_key_queue)
    {
        vQueueDelete(s_key_queue);
        s_key_queue = NULL;
    }
    s_keyboard_gamepad_state = 0;
    s_keyboard_modifiers = 0;
    s_gamepad_count = 0;
    portENTER_CRITICAL(&s_mouse_mux);
    s_mouse_dx = 0;
    s_mouse_dy = 0;
    s_mouse_buttons = 0;
    s_mouse_count = 0;
    portEXIT_CRITICAL(&s_mouse_mux);
    s_hid_installed = false;
}

#else /* !CONFIG_IDF_TARGET_ESP32P4 */
esp_err_t rg_usb_hid_init(void)
{
    if (s_hid_installed)
        return ESP_OK;

    if (!s_hid_queue)
    {
        s_hid_queue = xQueueCreate(RG_USB_HID_QUEUE_SIZE, sizeof(rg_usb_hid_msg_t));
        if (!s_hid_queue)
            return ESP_ERR_NO_MEM;
    }

    if (!s_key_queue)
    {
        s_key_queue = xQueueCreate(RG_USB_HID_KEY_EVENTS, sizeof(rg_usb_hid_key_event_t));
        if (!s_key_queue)
            return ESP_ERR_NO_MEM;
    }

    s_keyboard_gamepad_state = 0;
    s_keyboard_modifiers = 0;

    const hid_host_driver_config_t config = {
        .create_background_task = true,
        .task_priority = 5,
        .stack_size = 4096,
        .core_id = tskNO_AFFINITY,
        .callback = rg_usb_hid_device_cb,
        .callback_arg = NULL,
    };

    esp_err_t err = hid_host_install(&config);
    if (err != ESP_OK)
    {
        RG_LOGE("rg_usb_hid: install failed: %s", esp_err_to_name(err));
        return err;
    }

    if (xTaskCreate(rg_usb_hid_task, "rg_usb_hid", 4096, NULL, 5, NULL) != pdPASS)
    {
        RG_LOGE("rg_usb_hid: task create failed");
        hid_host_uninstall();
        return ESP_ERR_NO_MEM;
    }

    s_hid_installed = true;
    RG_LOGI("rg_usb_hid: ready");
    return ESP_OK;
}

void rg_usb_hid_deinit(void)
{
    for (int i = 0; i < RG_USB_HID_MAX_DEVICES; ++i)
        rg_usb_hid_release_device(&s_devices[i]);

    if (s_hid_installed)
    {
        esp_err_t err = hid_host_uninstall();
        if (err != ESP_OK)
            RG_LOGW("rg_usb_hid: uninstall failed: %s", esp_err_to_name(err));
        s_hid_installed = false;
    }

    if (s_key_queue)
    {
        vQueueDelete(s_key_queue);
        s_key_queue = NULL;
    }
    s_keyboard_gamepad_state = 0;
    s_keyboard_modifiers = 0;
    s_gamepad_count = 0;
    portENTER_CRITICAL(&s_mouse_mux);
    s_mouse_dx = 0;
    s_mouse_dy = 0;
    s_mouse_buttons = 0;
    s_mouse_count = 0;
    portEXIT_CRITICAL(&s_mouse_mux);
}

#endif /* CONFIG_IDF_TARGET_ESP32P4 */

static uint32_t rg_usb_hid_gamepad_state(int index)
{
    if (index < 0 || index >= s_gamepad_count)
        return 0;
    int slot = s_gamepad_slots[index];
    if (slot < 0 || slot >= RG_USB_HID_MAX_DEVICES)
        return 0;
    return s_device_states[slot];
}

uint32_t rg_usb_hid_get_state(void)
{
    return rg_usb_hid_gamepad_state(0) | s_keyboard_gamepad_state;
}

uint32_t rg_usb_hid_get_state2(void)
{
    return rg_usb_hid_gamepad_state(1);
}

bool rg_usb_hid_get_key_event(uint8_t *usage, bool *pressed)
{
    rg_usb_hid_key_event_t event;
    if (!s_key_queue || xQueueReceive(s_key_queue, &event, 0) != pdTRUE)
        return false;
    if (usage)
        *usage = event.usage;
    if (pressed)
        *pressed = event.pressed;
    return true;
}

void rg_usb_hid_flush_key_events(void)
{
    rg_usb_hid_key_event_t event;
    while (s_key_queue && xQueueReceive(s_key_queue, &event, 0) == pdTRUE)
        ;
}

bool rg_usb_hid_keyboard_connected(void)
{
    for (int i = 0; i < RG_USB_HID_MAX_DEVICES; ++i)
        if (s_devices[i].handle && s_devices[i].is_keyboard)
            return true;
    return false;
}

bool rg_usb_hid_gamepad_connected(int index)
{
    return index >= 0 && index < s_gamepad_count;
}

bool rg_usb_hid_read_mouse(int *dx, int *dy, uint8_t *buttons)
{
    bool connected = s_mouse_count > 0;
    portENTER_CRITICAL(&s_mouse_mux);
    if (dx)
        *dx = (int)s_mouse_dx;
    if (dy)
        *dy = (int)s_mouse_dy;
    if (buttons)
        *buttons = s_mouse_buttons;
    s_mouse_dx = 0;
    s_mouse_dy = 0;
    portEXIT_CRITICAL(&s_mouse_mux);
    return connected;
}

uint8_t rg_usb_hid_keyboard_modifiers(void)
{
    return s_keyboard_modifiers;
}

void rg_usb_hid_set_keyboard_gamepad(bool enabled)
{
    s_keyboard_gamepad_enabled = enabled;

    uint32_t state = 0;
    if (enabled)
    {
        for (int i = 0; i < RG_USB_HID_MAX_DEVICES; ++i)
            if (s_devices[i].handle && s_devices[i].is_keyboard)
                state |= rg_usb_hid_keyboard_gamepad_state(s_devices[i].keyboard_keys);
    }
    s_keyboard_gamepad_state = state;
}

#endif
