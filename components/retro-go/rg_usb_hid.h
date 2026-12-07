#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t rg_usb_hid_init(void);
void rg_usb_hid_deinit(void);

uint32_t rg_usb_hid_get_state(void);
uint32_t rg_usb_hid_get_state2(void);

// Keyboard events (HID usage IDs, press/release). The keyboard is not exposed
// as a gamepad slot; get_state() only reports it through the optional mapping.
bool rg_usb_hid_get_key_event(uint8_t *usage, bool *pressed);
void rg_usb_hid_flush_key_events(void);
bool rg_usb_hid_keyboard_connected(void);
bool rg_usb_hid_gamepad_connected(int index);
uint8_t rg_usb_hid_keyboard_modifiers(void);

// Mouse state. read_mouse() returns whether a mouse is connected and consumes
// the movement accumulated since the previous call; buttons stay current.
// Button bits: 0 = left, 1 = right, 2 = middle.
bool rg_usb_hid_read_mouse(int *dx, int *dy, uint8_t *buttons);

// Map a keyboard's arrows/Enter/Escape/emulator keys onto player 1 (default on).
// Applications that use the keyboard as a keyboard (e.g. amiga-go) disable it.
void rg_usb_hid_set_keyboard_gamepad(bool enabled);

#ifdef __cplusplus
}
#endif
