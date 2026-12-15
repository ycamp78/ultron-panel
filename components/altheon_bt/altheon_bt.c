// altheon_bt.c — control an external BT-audio transmitter module over UART.
//
// AT command set is module-specific; the strings below follow a common
// transmitter convention. Adapt them to your module's datasheet.
#include "altheon_bt.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"

#define TAG "altheon_bt"
#define NVS_NS "altheon_bt"

static struct {
    altheon_bt_config_t cfg;
    altheon_bt_state_t  state;
    altheon_bt_device_t connected;
    TaskHandle_t reader;
    bool inited;
    altheon_bt_kind_t want_kind;   // during pair_kind: only auto-connect this kind
} B;

// Classify a device from its Bluetooth Class of Device.
// Major class 0x04 = Audio/Video; minor (bits 2..7) names the device.
static altheon_bt_kind_t classify_cod(uint32_t cod) {
    uint32_t major = (cod >> 8) & 0x1F;
    uint32_t minor = (cod >> 2) & 0x3F;
    if (major != 0x04) return ALTHEON_BT_KIND_UNKNOWN;
    switch (minor) {
        case 0x01: case 0x02: case 0x06: return ALTHEON_BT_KIND_HEADPHONES; // headset/hands-free/headphones
        case 0x05: return ALTHEON_BT_KIND_SPEAKER;                          // loudspeaker
        case 0x08: return ALTHEON_BT_KIND_CAR;                              // car audio
        default:   return ALTHEON_BT_KIND_UNKNOWN;
    }
}

// Fallback when the module reports no CoD: guess from the name.
static altheon_bt_kind_t classify_name(const char *n) {
    char l[40]; int i=0; for (; n[i] && i<39; i++) l[i]=(char)tolower((unsigned char)n[i]); l[i]=0;
    if (strstr(l,"headphone")||strstr(l,"buds")||strstr(l,"airpod")||strstr(l,"headset")||
        strstr(l,"wh-")||strstr(l,"qc")||strstr(l,"earphone")) return ALTHEON_BT_KIND_HEADPHONES;
    if (strstr(l,"car")||strstr(l,"auto")||strstr(l,"vw")||strstr(l,"bmw")) return ALTHEON_BT_KIND_CAR;
    if (strstr(l,"speaker")||strstr(l,"soundbar")||strstr(l,"boom")||strstr(l,"flip")) return ALTHEON_BT_KIND_SPEAKER;
    return ALTHEON_BT_KIND_UNKNOWN;
}

static const char *kind_name(altheon_bt_kind_t k) {
    switch (k) { case ALTHEON_BT_KIND_HEADPHONES: return "headphones";
        case ALTHEON_BT_KIND_SPEAKER: return "speaker"; case ALTHEON_BT_KIND_CAR: return "car";
        default: return "device"; }
}

static void set_state(altheon_bt_state_t s) {
    B.state = s;
    if (B.cfg.on_state) B.cfg.on_state(s, &B.connected, B.cfg.ctx);
    ESP_LOGI(TAG, "state=%d dev=%s", s, B.connected.name);
}

static void at(const char *cmd) {
    uart_write_bytes(B.cfg.uart, cmd, strlen(cmd));
    uart_write_bytes(B.cfg.uart, "\r\n", 2);
    ESP_LOGI(TAG, ">> %s", cmd);
}

// --- NVS: remember last device for auto-reconnect ---------------------------
static void save_last(const altheon_bt_device_t *d) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READWRITE, &h)!=ESP_OK) return;
    nvs_set_str(h,"name",d->name); nvs_set_str(h,"addr",d->addr);
    nvs_commit(h); nvs_close(h);
}
static bool load_last(altheon_bt_device_t *d) {
    nvs_handle_t h; if (nvs_open(NVS_NS, NVS_READONLY, &h)!=ESP_OK) return false;
    size_t n=sizeof d->name, a=sizeof d->addr;
    bool ok = nvs_get_str(h,"name",d->name,&n)==ESP_OK && nvs_get_str(h,"addr",d->addr,&a)==ESP_OK;
    nvs_close(h); return ok;
}

// --- parse module responses --------------------------------------------------
// Expected lines (adapt): "+DEV=<name>,<addr>", "+STATUS=CONNECTED",
// "+STATUS=DISCONNECTED", "+PAIR=<addr> OK".
static void handle_line(char *line) {
    ESP_LOGI(TAG, "<< %s", line);
    if (strncmp(line, "+DEV=", 5) == 0) {
        // format: +DEV=<name>,<addr>[,<cod>]
        altheon_bt_device_t d = {0};
        char *p = line+5, *c1 = strchr(p, ',');
        if (c1) {
            size_t nl = c1-p; if (nl<sizeof d.name){memcpy(d.name,p,nl);d.name[nl]=0;}
            char *addr = c1+1, *c2 = strchr(addr, ',');
            size_t al = c2 ? (size_t)(c2-addr) : strlen(addr);
            if (al<sizeof d.addr){memcpy(d.addr,addr,al);d.addr[al]=0;}
            if (c2) d.cod = (uint32_t)strtoul(c2+1, NULL, 0);
        }
        d.kind = d.cod ? classify_cod(d.cod) : classify_name(d.name);

        // headphones-only (or any pair_kind) filter: ignore the wrong kind.
        altheon_bt_kind_t want = B.want_kind;
        if (B.cfg.headphones_only && want == ALTHEON_BT_KIND_UNKNOWN) want = ALTHEON_BT_KIND_HEADPHONES;
        if (want != ALTHEON_BT_KIND_UNKNOWN && d.kind != want) {
            ESP_LOGI(TAG, "skip %s (%s) — want %s", d.name, kind_name(d.kind), kind_name(want));
            return;
        }
        if (B.cfg.on_device_found) B.cfg.on_device_found(&d, B.cfg.ctx);
        // During a pair_kind scan, auto-connect the first match of that kind.
        if (B.want_kind != ALTHEON_BT_KIND_UNKNOWN && d.kind == B.want_kind) {
            B.want_kind = ALTHEON_BT_KIND_UNKNOWN;
            B.connected = d;
            altheon_bt_connect(d.addr[0]?d.addr:d.name);
        }
    } else if (strstr(line, "CONNECTED") && !strstr(line, "DISCONNECTED")) {
        save_last(&B.connected);
        set_state(ALTHEON_BT_CONNECTED);
    } else if (strstr(line, "DISCONNECTED")) {
        set_state(ALTHEON_BT_DISCONNECTED);
    }
}

static void reader_task(void *arg) {
    (void)arg;
    char line[128]; int li=0; uint8_t ch;
    for (;;) {
        int r = uart_read_bytes(B.cfg.uart, &ch, 1, pdMS_TO_TICKS(200));
        if (r == 1) {
            if (ch=='\n' || li>=(int)sizeof line-1) { line[li]=0; if(li>1) handle_line(line); li=0; }
            else if (ch!='\r') line[li++]=ch;
        }
    }
}

// --- public API --------------------------------------------------------------
esp_err_t altheon_bt_init(const altheon_bt_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&B,0,sizeof B); B.cfg=*cfg;
    if (cfg->tx_gpio < 0 || cfg->rx_gpio < 0) { ESP_LOGI(TAG, "no Bluetooth audio module wired: off"); return ESP_ERR_NOT_SUPPORTED; }
    uart_config_t u = { .baud_rate=cfg->baud?cfg->baud:115200, .data_bits=UART_DATA_8_BITS,
        .parity=UART_PARITY_DISABLE, .stop_bits=UART_STOP_BITS_1, .flow_ctrl=UART_HW_FLOWCTRL_DISABLE };
    if (uart_driver_install(cfg->uart, 2048, 0, 0, NULL, 0)!=ESP_OK) return ESP_FAIL;
    uart_param_config(cfg->uart, &u);
    uart_set_pin(cfg->uart, cfg->tx_gpio, cfg->rx_gpio, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    at("AT+ROLE=TX");     // transmitter / source role
    at("AT+AUTOCONN=ON"); // reconnect known devices (good for the car)
    B.inited = true;
    xTaskCreate(reader_task, "altheon_bt", 4096, NULL, 5, &B.reader);
    ESP_LOGW(TAG, "init ok — external A2DP module expected on UART%d "
                  "(ESP32-S3 has no native Classic BT)", cfg->uart);
    if (cfg->auto_reconnect) altheon_bt_connect_last();
    return ESP_OK;
}

esp_err_t altheon_bt_scan(uint16_t seconds) {
    if (!B.inited) return ESP_ERR_INVALID_STATE;
    set_state(ALTHEON_BT_SCANNING);
    char c[24]; snprintf(c,sizeof c,"AT+SCAN=%u", seconds?seconds:8); at(c);
    return ESP_OK;
}

esp_err_t altheon_bt_connect(const char *name_or_addr) {
    if (!B.inited || !name_or_addr) return ESP_ERR_INVALID_STATE;
    set_state(ALTHEON_BT_CONNECTING);
    // Addr looks like AA:BB:...; otherwise treat as a name to match.
    bool is_addr = strlen(name_or_addr)==17 && name_or_addr[2]==':';
    strncpy(B.connected.name, is_addr?"":name_or_addr, sizeof B.connected.name-1);
    if (is_addr) strncpy(B.connected.addr, name_or_addr, sizeof B.connected.addr-1);
    char c[48];
    snprintf(c, sizeof c, is_addr ? "AT+CONN=%s" : "AT+CONNNAME=%s", name_or_addr);
    at(c);
    return ESP_OK;
}

esp_err_t altheon_bt_connect_last(void) {
    altheon_bt_device_t d;
    if (!load_last(&d)) { ESP_LOGW(TAG,"no last device"); return ESP_ERR_NOT_FOUND; }
    B.connected = d;
    return altheon_bt_connect(d.addr[0]?d.addr:d.name);
}

esp_err_t altheon_bt_disconnect(void) {
    if (!B.inited) return ESP_ERR_INVALID_STATE;
    at("AT+DISC");
    set_state(ALTHEON_BT_DISCONNECTED);
    return ESP_OK;
}

esp_err_t altheon_bt_pair_kind(altheon_bt_kind_t kind, uint16_t scan_seconds) {
    if (!B.inited) return ESP_ERR_INVALID_STATE;
    B.want_kind = kind;
    ESP_LOGI(TAG, "pairing: only %s", kind_name(kind));
    return altheon_bt_scan(scan_seconds ? scan_seconds : 8);
}
esp_err_t altheon_bt_pair_headphones(void){ return altheon_bt_pair_kind(ALTHEON_BT_KIND_HEADPHONES, 8); }
esp_err_t altheon_bt_pair_speaker(void)   { return altheon_bt_pair_kind(ALTHEON_BT_KIND_SPEAKER, 8); }
esp_err_t altheon_bt_pair_car(void)       { return altheon_bt_pair_kind(ALTHEON_BT_KIND_CAR, 8); }

altheon_bt_state_t altheon_bt_state(void) { return B.state; }
const char *altheon_bt_connected_name(void) {
    return B.state==ALTHEON_BT_CONNECTED ? B.connected.name : "";
}
