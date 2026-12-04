#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t rg_usb_hid_init(void);
void rg_usb_hid_deinit(void);
uint32_t rg_usb_hid_get_state(void);
uint32_t rg_usb_hid_get_state2(void);

#ifdef __cplusplus
}
#endif
