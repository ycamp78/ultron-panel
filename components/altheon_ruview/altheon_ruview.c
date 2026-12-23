// altheon_ruview.c — see altheon_ruview.h for the why. This file only captures
// and streams raw CSI; it does no sensing of its own (RuView's Rust server does
// that), and it only ever runs while altheon_ruview_enter() is active.

#include "altheon_ruview.h"
#include "altheon_config.h"

#include "esp_wifi.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static const char *TAG = "ruview";

// RuView's own documented wire format (ADR-018 in ruvnet/ruview), verified
// against the actual current csi_serialize_frame() in that repo's
// firmware/esp32-csi-node/main/csi_collector.c on 2026-12-23 -- not guessed
// from the README alone.
#define CSI_MAGIC        0xC5110001u
#define CSI_HEADER_SIZE  20
#define CSI_MAX_FRAME    (CSI_HEADER_SIZE + 4 * 256 * 2)
#define RUVIEW_UDP_PORT  5005
// Altheon only ever has one CSI node (itself); 0 is as good as any id, but
// kept configurable in case the user later adds a real separate RuView node
// on the same server and needs the two to disagree.
#define RUVIEW_NODE_ID   0

static bool s_active = false;
static int  s_sock = -1;
static struct sockaddr_in s_dest = {0};
static uint32_t s_seq = 0;
static int64_t s_last_send_us = 0;
// Matches RuView's own 20-50 Hz target: cheap to stream, plenty for presence.
#define MIN_SEND_INTERVAL_US (1000000 / 20)

static char s_server_ip[64] = {0};

static uint32_t freq_mhz_for_channel(uint8_t ch) {
    if (ch >= 1 && ch <= 13)  return 2412 + (ch - 1) * 5;
    if (ch == 14)             return 2484;
    if (ch >= 36 && ch <= 177) return 5000 + (uint32_t)ch * 5;
    return 0;
}

// Builds RuView's exact frame layout. See altheon_ruview.h for why this must
// match byte-for-byte rather than invent our own.
static size_t serialize_frame(const wifi_csi_info_t *info, uint8_t *buf, size_t buf_len) {
    if (!info || !info->buf) return 0;

    uint16_t iq_len = (uint16_t)info->len;
    size_t frame_size = CSI_HEADER_SIZE + iq_len;
    if (frame_size > buf_len) {
        ESP_LOGW(TAG, "frame too big for buffer: need %u have %u", (unsigned)frame_size, (unsigned)buf_len);
        return 0;
    }

    uint8_t n_antennas = 1; // ESP32-S3 reports one antenna's worth of CSI
    uint16_t n_subcarriers = iq_len / (uint16_t)(2 * n_antennas);
    uint32_t magic = CSI_MAGIC;
    uint32_t freq = freq_mhz_for_channel(info->rx_ctrl.channel);
    uint32_t seq = s_seq++;

    memcpy(&buf[0], &magic, 4);
    buf[4] = RUVIEW_NODE_ID;
    buf[5] = n_antennas;
    memcpy(&buf[6], &n_subcarriers, 2);
    memcpy(&buf[8], &freq, 4);
    memcpy(&buf[12], &seq, 4);
    buf[16] = (uint8_t)(int8_t)info->rx_ctrl.rssi;
    buf[17] = (uint8_t)(int8_t)info->rx_ctrl.noise_floor;
    buf[18] = 0;
    buf[19] = 0; // no HE tagging: this chip has no 802.11ax hardware

    memcpy(&buf[CSI_HEADER_SIZE], info->buf, iq_len);
    return frame_size;
}

static void IRAM_ATTR csi_rx_cb(void *ctx, wifi_csi_info_t *info) {
    (void)ctx;
    if (!s_active || s_sock < 0 || !info) return;

    int64_t now = esp_timer_get_time();
    if (now - s_last_send_us < MIN_SEND_INTERVAL_US) return; // matches RuView's own rate limit

    uint8_t frame[CSI_MAX_FRAME];
    size_t len = serialize_frame(info, frame, sizeof(frame));
    if (len == 0) return;

    if (sendto(s_sock, frame, len, 0, (struct sockaddr *)&s_dest, sizeof(s_dest)) > 0) {
        s_last_send_us = now;
    }
    // A failed send is dropped silently, same as upstream RuView: CSI frames
    // are a continuous stream, not a transaction worth retrying.
}

esp_err_t altheon_ruview_init(void) {
    const char *saved = altheon_config_get("ruview_server_ip", "");
    strncpy(s_server_ip, saved, sizeof(s_server_ip) - 1);
    return ESP_OK;
}

const char *altheon_ruview_server_ip(void) { return s_server_ip; }

esp_err_t altheon_ruview_set_server_ip(const char *ip) {
    if (!ip) return ESP_ERR_INVALID_ARG;
    strncpy(s_server_ip, ip, sizeof(s_server_ip) - 1);
    s_server_ip[sizeof(s_server_ip) - 1] = '\0';
    return altheon_config_set("ruview_server_ip", s_server_ip);
}

bool altheon_ruview_is_active(void) { return s_active; }

esp_err_t altheon_ruview_enter(void) {
    if (s_active) return ESP_OK;
    if (s_server_ip[0] == '\0') {
        ESP_LOGW(TAG, "no server IP set; cannot start sensing");
        return ESP_ERR_INVALID_STATE;
    }

    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) {
        ESP_LOGE(TAG, "socket() failed");
        return ESP_FAIL;
    }
    memset(&s_dest, 0, sizeof(s_dest));
    s_dest.sin_family = AF_INET;
    s_dest.sin_port = htons(RUVIEW_UDP_PORT);
    if (inet_pton(AF_INET, s_server_ip, &s_dest.sin_addr) <= 0) {
        ESP_LOGE(TAG, "bad server IP: %s", s_server_ip);
        close(s_sock); s_sock = -1;
        return ESP_ERR_INVALID_ARG;
    }

    // Matches RuView's own init sequence exactly (verified against
    // csi_collector.c, not reinvented): modem sleep off, promiscuous capture
    // filtered to management frames only (their #396 crash workaround: a
    // high rate of DATA frames in promiscuous mode crashed their WiFi driver;
    // MGMT-only is the fix they shipped), then CSI reporting on top of that.
    esp_err_t err;
    if ((err = esp_wifi_set_ps(WIFI_PS_NONE)) != ESP_OK) {
        ESP_LOGW(TAG, "esp_wifi_set_ps failed: %s", esp_err_to_name(err));
    }

    if ((err = esp_wifi_set_promiscuous(true)) != ESP_OK) goto fail;
    wifi_promiscuous_filter_t filt = { .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT };
    if ((err = esp_wifi_set_promiscuous_filter(&filt)) != ESP_OK) goto fail;

    wifi_csi_config_t csi_cfg = {
        .lltf_en = true,
        .htltf_en = true,
        .stbc_htltf2_en = true,
        .ltf_merge_en = true,
        .channel_filter_en = false,
        .manu_scale = false,
        .shift = false,
    };
    if ((err = esp_wifi_set_csi_config(&csi_cfg)) != ESP_OK) goto fail;
    if ((err = esp_wifi_set_csi_rx_cb(csi_rx_cb, NULL)) != ESP_OK) goto fail;
    if ((err = esp_wifi_set_csi(true)) != ESP_OK) goto fail;

    s_seq = 0;
    s_last_send_us = 0;
    s_active = true;
    ESP_LOGI(TAG, "RuView sensing started -> %s:%d", s_server_ip, RUVIEW_UDP_PORT);
    return ESP_OK;

fail:
    ESP_LOGE(TAG, "failed to start CSI capture: %s", esp_err_to_name(err));
    esp_wifi_set_csi(false);
    esp_wifi_set_promiscuous(false);
    close(s_sock); s_sock = -1;
    return err;
}

esp_err_t altheon_ruview_exit(void) {
    if (!s_active) return ESP_OK;
    s_active = false;

    esp_wifi_set_csi(false);
    esp_wifi_set_csi_rx_cb(NULL, NULL);
    esp_wifi_set_promiscuous(false);
    // Altheon's own net component runs full-speed (WIFI_PS_NONE) too, via
    // altheon_net_full_speed(), so leaving power-save off here is consistent
    // with its normal operation rather than something this mode must undo.

    if (s_sock >= 0) { close(s_sock); s_sock = -1; }

    ESP_LOGI(TAG, "RuView sensing stopped");
    return ESP_OK;
}
