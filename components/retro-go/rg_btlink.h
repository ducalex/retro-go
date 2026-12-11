#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * P4 <-> WROOM-32 Bluetooth bridge link (see ../../../../i2s2bt_speaker/DOCS/P4_SIDE.md).
 * Plain-text, '\n'-terminated lines over UART2 at 115200 8N1:
 *   P4 IO8 (TX) -> WROOM GPIO18 (RX),  P4 IO9 (RX) <- WROOM GPIO23 (TX).
 * UART0 (IO37/38) is the P4 console/download port and must not be used for this.
 * The driver is only active when the target defines RG_BLUETOOTH_WROOM
 * (Martendo32 targets); otherwise all calls are harmless stubs.
 */
#define BTLINK_UART_NUM   2
#ifdef RG_GPIO_BTLINK_TX
#define BTLINK_TX_GPIO    RG_GPIO_BTLINK_TX  // P4 IO8  -> WROOM GPIO18 (RX)
#else
#define BTLINK_TX_GPIO    8
#endif
#ifdef RG_GPIO_BTLINK_RX
#define BTLINK_RX_GPIO    RG_GPIO_BTLINK_RX  // P4 IO9  <- WROOM GPIO23 (TX)
#else
#define BTLINK_RX_GPIO    9
#endif
#define BTLINK_BAUD       115200
#define BTLINK_MAX_DEVS   16

typedef enum {
    BTLINK_EVT_NONE = 0,
    BTLINK_EVT_READY,
    BTLINK_EVT_DEV,              // new device found (also mirrored in device list)
    BTLINK_EVT_CONNECTED,
    BTLINK_EVT_CONNECTING,
    BTLINK_EVT_DISCONNECTED,
    BTLINK_EVT_DISCONNECTING,
    BTLINK_EVT_SCAN_END,
    BTLINK_EVT_CONNECT_FAILED,
    BTLINK_EVT_CONNECT_TIMEOUT,
    BTLINK_EVT_STATUS,
    BTLINK_EVT_PONG,
    BTLINK_EVT_OK,               // generic OK reply; check raw / n for details
    BTLINK_EVT_ERR,
    BTLINK_EVT_RAW,              // anything else (raw field holds the line)
} btlink_event_type_t;

typedef struct {
    char mac[18];                // "AA:BB:CC:DD:EE:FF"
    int  rssi;                   // dBm, DEV lines only
    char name[64];
} btlink_device_t;

typedef struct {
    btlink_event_type_t type;
    btlink_device_t device;      // valid for DEV / CONNECTED
    char mac[18];                // valid for CONNECTING / CONNECT_FAILED / CONNECT_TIMEOUT
    int  n;                      // SCAN_END / ENDLIST device count
    char bt_state[16];           // STATUS: CONNECTED/CONNECTING/DISCONNECTING/DISCONNECTED
    char mode[8];                // STATUS: AUTO/SCAN/TARGET/IDLE
    char name[64];               // STATUS / CONNECTED device name
    char raw[192];               // full line, always filled
} btlink_event_t;

/* Latest known WROOM state, maintained by the receive task as lines arrive.
 * Safe to read at any time (e.g. to fill a menu entry value) without having
 * to drain the event queue first. */
typedef struct {
    bool ready;                  // WROOM answered PING or sent EVT READY
    bool scanning;               // a SCAN is in progress (until EVT SCAN_END)
    char bt_state[16];           // CONNECTED/CONNECTING/DISCONNECTING/DISCONNECTED
    char mode[8];                // AUTO/SCAN/TARGET/IDLE (last STATUS)
    char mac[18];                // connected/connecting device MAC, if any
    char name[64];               // connected device name, if known
    int  scanned;                // device count from last STATUS/SCAN_END/ENDLIST
} btlink_status_t;

esp_err_t btlink_init(void);
/** True once the WROOM answered PING or sent EVT READY since boot. */
bool btlink_ready(void);
/** Copy the cached WROOM status snapshot. */
void btlink_get_status(btlink_status_t *out);

esp_err_t btlink_send_line(const char *line);
esp_err_t btlink_ping(void);
esp_err_t btlink_status(void);
esp_err_t btlink_scan(unsigned secs);          // 0 = WROOM default (30 s)
esp_err_t btlink_list(void);
esp_err_t btlink_connect_mac(const char *mac); // "AA:BB:..." or 12 hex digits
esp_err_t btlink_connect_index(int index);     // 0-based, into btlink_get_devices()
esp_err_t btlink_disconnect(void);
esp_err_t btlink_reconnect(void);
esp_err_t btlink_stop(void);
esp_err_t btlink_version(void);

/** Copy the mirrored device list. Returns number of entries copied. */
int btlink_get_devices(btlink_device_t *out, int max_out);

/** Non-blocking: pop one parsed event. Returns false if none pending.
 *  Call from a single consumer (e.g. the UI loop). */
bool btlink_poll(btlink_event_t *ev_out);

#ifdef __cplusplus
}
#endif
