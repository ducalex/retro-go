#include "rg_system.h"
#include "rg_btlink.h"

#include <string.h>

#if defined(RG_BLUETOOTH_WROOM)

#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdio.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#define RX_BUF_SIZE   1024
#define TX_BUF_SIZE   512
#define EVENT_QUEUE_LEN 32
#define BTLINK_LINE_MAX 192

static QueueHandle_t s_queue;
static SemaphoreHandle_t s_lock;
static btlink_device_t s_devices[BTLINK_MAX_DEVS];
static int s_device_count;
static btlink_status_t s_status;
static bool s_inited;

/* ---- small parsing helpers ------------------------------------------- */

/* Copy value of "key=" (must be at line start or after a space) up to the
 * next space or end of line. Returns false if key not present. */
static bool field_token(const char *line, const char *key, char *out, size_t out_len)
{
    const char *p = line;
    size_t klen = strlen(key);
    while (p) {
        p = strstr(p, key);
        if (!p) return false;
        if (p == line || p[-1] == ' ') break;
        p += klen;
    }
    p += klen;
    size_t n = 0;
    while (p[n] && p[n] != ' ' && p[n] != '\n' && n + 1 < out_len) {
        out[n] = p[n];
        n++;
    }
    out[n] = '\0';
    return n > 0;
}

/* Copy the rest of the line after "name=" (free text, may contain spaces). */
static bool field_name(const char *line, char *out, size_t out_len)
{
    const char *p = strstr(line, "name=");
    if (!p) return false;
    p += 5;
    strncpy(out, p, out_len - 1);
    out[out_len - 1] = '\0';
    /* strip trailing CR/LF */
    size_t n = strlen(out);
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) out[--n] = '\0';
    return true;
}

static void parse_line(const char *line, btlink_event_t *ev)
{
    memset(ev, 0, sizeof(*ev));
    strncpy(ev->raw, line, sizeof(ev->raw) - 1);
    ev->device.rssi = -127;

    if (strncmp(line, "EVT ", 4) == 0) {
        const char *kind = line + 4;
        if      (strncmp(kind, "READY", 5) == 0)          { ev->type = BTLINK_EVT_READY; }
        else if (strncmp(kind, "CONNECTED", 9) == 0)      { ev->type = BTLINK_EVT_CONNECTED; }
        else if (strncmp(kind, "CONNECTING", 10) == 0)    { ev->type = BTLINK_EVT_CONNECTING; }
        else if (strncmp(kind, "DISCONNECTED", 12) == 0)  { ev->type = BTLINK_EVT_DISCONNECTED; }
        else if (strncmp(kind, "DISCONNECTING", 13) == 0) { ev->type = BTLINK_EVT_DISCONNECTING; }
        else if (strncmp(kind, "SCAN_END", 8) == 0)       { ev->type = BTLINK_EVT_SCAN_END; }
        else if (strncmp(kind, "CONNECT_FAILED", 14) == 0){ ev->type = BTLINK_EVT_CONNECT_FAILED; }
        else if (strncmp(kind, "CONNECT_TIMEOUT", 15) == 0){ ev->type = BTLINK_EVT_CONNECT_TIMEOUT; }
        else ev->type = BTLINK_EVT_RAW;
    } else if (strncmp(line, "DEV ", 4) == 0) {
        ev->type = BTLINK_EVT_DEV;
    } else if (strncmp(line, "STATUS ", 7) == 0) {
        ev->type = BTLINK_EVT_STATUS;
    } else if (strcmp(line, "PONG") == 0) {
        ev->type = BTLINK_EVT_PONG;
    } else if (strncmp(line, "OK ", 3) == 0) {
        ev->type = BTLINK_EVT_OK;
    } else if (strncmp(line, "ERR", 3) == 0) {
        ev->type = BTLINK_EVT_ERR;
    } else {
        ev->type = BTLINK_EVT_RAW;
    }

    char tok[24];
    if (field_token(line, "mac=", tok, sizeof(tok)))
        strncpy(ev->mac, tok, sizeof(ev->mac) - 1);
    strncpy(ev->device.mac, ev->mac, sizeof(ev->device.mac) - 1);
    if (field_name(line, ev->name, sizeof(ev->name)))
        strncpy(ev->device.name, ev->name, sizeof(ev->device.name) - 1);
    if (field_token(line, "rssi=", tok, sizeof(tok)))
        ev->device.rssi = atoi(tok);
    if (ev->type == BTLINK_EVT_SCAN_END || strstr(line, "ENDLIST")) {
        if (field_token(line, "n=", tok, sizeof(tok)))
            ev->n = atoi(tok);
    }
    if (field_token(line, "scanned=", tok, sizeof(tok)))
        ev->n = atoi(tok);
    if (ev->type == BTLINK_EVT_STATUS) {
        field_token(line, "bt=", ev->bt_state, sizeof(ev->bt_state));
        field_token(line, "mode=", ev->mode, sizeof(ev->mode));
    }
    if (ev->type == BTLINK_EVT_CONNECTED)
        strncpy(ev->device.name, ev->name, sizeof(ev->device.name) - 1);
}

/* ---- shared state (mirrored device list + status snapshot) ------------ */

static bool lock_take(void)
{
    return s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE;
}

static void mirror_add(const btlink_device_t *dev)
{
    if (!dev->mac[0]) return;
    if (!lock_take()) return;
    for (int i = 0; i < s_device_count; i++) {
        if (strcmp(s_devices[i].mac, dev->mac) == 0) {
            s_devices[i].rssi = dev->rssi;
            if (dev->name[0]) strncpy(s_devices[i].name, dev->name, sizeof(s_devices[i].name) - 1);
            xSemaphoreGive(s_lock);
            return;
        }
    }
    if (s_device_count < BTLINK_MAX_DEVS)
        s_devices[s_device_count++] = *dev;
    xSemaphoreGive(s_lock);
}

static void mirror_clear(void)
{
    if (!lock_take()) return;
    s_device_count = 0;
    xSemaphoreGive(s_lock);
}

/* Fold one parsed line into the cached status snapshot. Called from the
 * receive task for every line, before the event is queued, so the snapshot
 * stays current even if nobody drains the queue. */
static void status_update(const btlink_event_t *ev)
{
    if (!lock_take()) return;

    switch (ev->type) {
    case BTLINK_EVT_READY:
    case BTLINK_EVT_PONG:
        s_status.ready = true;
        break;
    case BTLINK_EVT_STATUS:
        s_status.ready = true;
        if (ev->bt_state[0]) strncpy(s_status.bt_state, ev->bt_state, sizeof(s_status.bt_state) - 1);
        if (ev->mode[0]) strncpy(s_status.mode, ev->mode, sizeof(s_status.mode) - 1);
        if (ev->mac[0]) strncpy(s_status.mac, ev->mac, sizeof(s_status.mac) - 1);
        if (ev->name[0]) strncpy(s_status.name, ev->name, sizeof(s_status.name) - 1);
        if (ev->n > 0 || strstr(ev->raw, "scanned=")) s_status.scanned = ev->n;
        break;
    case BTLINK_EVT_CONNECTING:
        strncpy(s_status.bt_state, "CONNECTING", sizeof(s_status.bt_state) - 1);
        if (ev->mac[0]) strncpy(s_status.mac, ev->mac, sizeof(s_status.mac) - 1);
        break;
    case BTLINK_EVT_CONNECTED:
        strncpy(s_status.bt_state, "CONNECTED", sizeof(s_status.bt_state) - 1);
        if (ev->mac[0]) strncpy(s_status.mac, ev->mac, sizeof(s_status.mac) - 1);
        if (ev->name[0]) strncpy(s_status.name, ev->name, sizeof(s_status.name) - 1);
        else s_status.name[0] = '\0';
        break;
    case BTLINK_EVT_DISCONNECTING:
        strncpy(s_status.bt_state, "DISCONNECTING", sizeof(s_status.bt_state) - 1);
        break;
    case BTLINK_EVT_DISCONNECTED:
    case BTLINK_EVT_CONNECT_FAILED:
    case BTLINK_EVT_CONNECT_TIMEOUT:
        strncpy(s_status.bt_state, "DISCONNECTED", sizeof(s_status.bt_state) - 1);
        if (ev->type == BTLINK_EVT_DISCONNECTED) {
            s_status.mac[0] = '\0';
            s_status.name[0] = '\0';
        }
        break;
    case BTLINK_EVT_SCAN_END:
        s_status.scanning = false;
        s_status.scanned = ev->n;
        break;
    case BTLINK_EVT_OK:
        if (strncmp(ev->raw, "OK SCANNING", 11) == 0)
            s_status.scanning = true;
        else if (strstr(ev->raw, "ENDLIST"))
            s_status.scanned = ev->n;
        break;
    default:
        break;
    }
    xSemaphoreGive(s_lock);
}

/* ---- receive task ----------------------------------------------------- */

static void btlink_task(void *arg)
{
    (void)arg;
    char line[BTLINK_LINE_MAX];
    int len = 0;
    uint8_t buf[256];

    for (;;) {
        int n = uart_read_bytes(BTLINK_UART_NUM, buf, sizeof(buf), pdMS_TO_TICKS(200));
        for (int i = 0; i < n; i++) {
            char c = (char)buf[i];
            if (c == '\n' || c == '\r') {
                if (len > 0) {
                    line[len] = '\0';
                    btlink_event_t ev;
                    parse_line(line, &ev);
                    status_update(&ev);
                    if (ev.type == BTLINK_EVT_DEV)
                        mirror_add(&ev.device);
                    if (xQueueSend(s_queue, &ev, 0) != pdTRUE)
                        RG_LOGW("btlink: event queue full, dropping: %s", line);
                    len = 0;
                }
            } else if (len < (int)sizeof(line) - 1) {
                line[len++] = c;
            }
        }
    }
}

/* ---- public API -------------------------------------------------------- */

esp_err_t btlink_init(void)
{
    if (s_inited) return ESP_OK;

    uart_config_t cfg = {
        .baud_rate = BTLINK_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
    };
    ESP_ERROR_CHECK(uart_param_config(BTLINK_UART_NUM, &cfg));
    /* UART2: no IO_MUX fixed pins on ESP32-P4, routed via GPIO matrix. */
    ESP_ERROR_CHECK(uart_set_pin(BTLINK_UART_NUM, BTLINK_TX_GPIO, BTLINK_RX_GPIO,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    esp_err_t err = uart_driver_install(BTLINK_UART_NUM, RX_BUF_SIZE, TX_BUF_SIZE, 0, NULL, 0);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) ESP_ERROR_CHECK(err);

    s_queue = xQueueCreate(EVENT_QUEUE_LEN, sizeof(btlink_event_t));
    s_lock = xSemaphoreCreateMutex();
    if (!s_queue || !s_lock) return ESP_ERR_NO_MEM;

    memset(&s_status, 0, sizeof(s_status));
    strncpy(s_status.bt_state, "DISCONNECTED", sizeof(s_status.bt_state) - 1);

    xTaskCreate(btlink_task, "btlink", 4096, NULL, 5, NULL);
    s_inited = true;
    RG_LOGI("btlink: UART%d TX=IO%d RX=IO%d @%d ready", BTLINK_UART_NUM,
            BTLINK_TX_GPIO, BTLINK_RX_GPIO, BTLINK_BAUD);
    return ESP_OK;
}

bool btlink_ready(void)
{
    return s_inited && s_status.ready;
}

void btlink_get_status(btlink_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    strncpy(out->bt_state, "DISCONNECTED", sizeof(out->bt_state) - 1);
    if (!s_lock || !lock_take()) return;
    *out = s_status;
    xSemaphoreGive(s_lock);
}

esp_err_t btlink_send_line(const char *line)
{
    if (!s_inited) return ESP_ERR_INVALID_STATE;
    size_t len = strlen(line);
    uart_write_bytes(BTLINK_UART_NUM, line, len);
    uart_write_bytes(BTLINK_UART_NUM, "\n", 1);
    return ESP_OK;
}

esp_err_t btlink_ping(void)     { return btlink_send_line("PING"); }
esp_err_t btlink_status(void)   { return btlink_send_line("STATUS"); }
esp_err_t btlink_list(void)     { return btlink_send_line("LIST"); }
esp_err_t btlink_disconnect(void){ return btlink_send_line("DISCONNECT"); }
esp_err_t btlink_reconnect(void){ return btlink_send_line("RECONNECT"); }
esp_err_t btlink_stop(void)     { return btlink_send_line("STOP"); }
esp_err_t btlink_version(void)  { return btlink_send_line("VERSION"); }

esp_err_t btlink_scan(unsigned secs)
{
    mirror_clear();   /* WROOM clears its list on SCAN too — keep indices in sync */
    btlink_status_t st;
    btlink_get_status(&st);
    if (lock_take()) {
        s_status.scanning = true;
        s_status.scanned = 0;
        xSemaphoreGive(s_lock);
    }
    char buf[32];
    if (secs == 0) return btlink_send_line("SCAN");
    snprintf(buf, sizeof(buf), "SCAN %u", secs);
    return btlink_send_line(buf);
}

esp_err_t btlink_connect_mac(const char *mac)
{
    char buf[48];
    snprintf(buf, sizeof(buf), "CONNECT %s", mac);
    return btlink_send_line(buf);
}

esp_err_t btlink_connect_index(int index)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "CONNECT %d", index);
    return btlink_send_line(buf);
}

int btlink_get_devices(btlink_device_t *out, int max_out)
{
    int copied = 0;
    if (!s_lock || !out || max_out <= 0) return 0;
    if (!lock_take()) return 0;
    copied = s_device_count < max_out ? s_device_count : max_out;
    memcpy(out, s_devices, copied * sizeof(btlink_device_t));
    xSemaphoreGive(s_lock);
    return copied;
}

bool btlink_poll(btlink_event_t *ev_out)
{
    return s_queue && ev_out && xQueueReceive(s_queue, ev_out, 0) == pdTRUE;
}

#else /* !RG_BLUETOOTH_WROOM: stubs so callers need no conditional compilation */

esp_err_t btlink_init(void) { return ESP_ERR_NOT_SUPPORTED; }
bool btlink_ready(void) { return false; }
void btlink_get_status(btlink_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    strncpy(out->bt_state, "DISCONNECTED", sizeof(out->bt_state) - 1);
}
esp_err_t btlink_send_line(const char *line) { (void)line; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_ping(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_status(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_scan(unsigned secs) { (void)secs; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_list(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_connect_mac(const char *mac) { (void)mac; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_connect_index(int index) { (void)index; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_disconnect(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_reconnect(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_stop(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t btlink_version(void) { return ESP_ERR_NOT_SUPPORTED; }
int btlink_get_devices(btlink_device_t *out, int max_out) { (void)out; (void)max_out; return 0; }
bool btlink_poll(btlink_event_t *ev_out) { (void)ev_out; return false; }

#endif
