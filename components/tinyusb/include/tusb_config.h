#ifndef TUSB_CONFIG_H_
#define TUSB_CONFIG_H_

#ifdef __cplusplus
 extern "C" {
#endif

#ifndef CFG_TUSB_MCU
#define CFG_TUSB_MCU OPT_MCU_ESP32P4
#endif

#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS OPT_OS_FREERTOS
#endif

#define CFG_TUSB_OS_INC_PATH freertos/

#ifndef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG 0
#define CFG_TUSB_DEBUG_PRINTF rg_tusb_printf
#endif

// Host stack on ESP32-P4 high-speed OTG port (rhport 1, UTMI HS PHY on USB connector).
// Port 0 is the OTG11 FSLS controller whose pads are GPIO26/27 on Martendo32 (buttons A/B),
// so it must NOT be used for the USB connector. Splits/TT for LS/FS devices behind an
// HS hub require high-speed mode + hub: TUH_OPT_HIGH_SPEED && CFG_TUH_HUB -> HCD_SPLIT.
#define CFG_TUH_ENABLED 1
#define CFG_TUD_ENABLED 0
#define CFG_TUSB_RHPORT1_MODE (OPT_MODE_HOST | OPT_MODE_HIGH_SPEED)
#define CFG_TUH_MAX_SPEED OPT_MODE_HIGH_SPEED
#define BOARD_TUH_RHPORT 1
#define BOARD_TUH_MAX_SPEED OPT_MODE_HIGH_SPEED

// Must exceed the HID report descriptor length: TinyUSB passes NULL to
// tuh_hid_mount_cb() when wReportLength > this, and we would fall back to
// synthesized boot fields (wrong layout for report-protocol mice).
#define CFG_TUH_ENUMERATION_BUFSIZE 1024

// Hub + HID are the focus (TT/split transactions for 1.5M/12M devices behind an HS hub).
// MSC host is compiled but not yet wired to VFS in rg_storage.c (/usb0 stubbed for now).
#define CFG_TUH_HUB 2
#define CFG_TUH_DEVICE_MAX 8
#define CFG_TUH_ENUM_ATTEMPT_MAX 5
#define CFG_TUH_HID 12
#define CFG_TUH_MSC 1
#define CFG_TUH_MSC_MAXLUN 4
// Vendor endpoints (e.g. XInput) have no class driver; app callbacks via tuh_edpt_xfer need this.
#define CFG_TUH_API_EDPT_XFER 1

// Do not force BOOT protocol at enumeration (TinyUSB default): we parse the
// report descriptor, so devices must send report-format reports. rg_usb_hid
// explicitly sets REPORT protocol at mount (except boot-synth fallback).
#define CFG_TUH_HID_SET_PROTOCOL_ON_ENUM 0

#define CFG_TUH_HID_EPIN_BUFSIZE 128
#define CFG_TUH_HID_EPOUT_BUFSIZE 64

#ifdef __cplusplus
 }
#endif

#endif
