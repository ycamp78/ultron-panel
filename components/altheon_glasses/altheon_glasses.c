// altheon_glasses.c — BLE GATT server (NimBLE) for AR/HUD glasses.
#include "altheon_glasses.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#define TAG "altheon_glasses"

// 128-bit UUIDs for the Altheon Glasses service + characteristics.
// Service  : 55D7xxxx...  TX (notify): ...0002  RX (write): ...0003
static const ble_uuid128_t SVC_UUID = BLE_UUID128_INIT(
    0x55,0xD7,0x10,0x01,0x00,0x00,0x40,0x00,0x80,0x00,0x55,0x4C,0x54,0x52,0x4F,0x4E);
static const ble_uuid128_t TX_UUID = BLE_UUID128_INIT(
    0x55,0xD7,0x10,0x02,0x00,0x00,0x40,0x00,0x80,0x00,0x55,0x4C,0x54,0x52,0x4F,0x4E);
static const ble_uuid128_t RX_UUID = BLE_UUID128_INIT(
    0x55,0xD7,0x10,0x03,0x00,0x00,0x40,0x00,0x80,0x00,0x55,0x4C,0x54,0x52,0x4F,0x4E);

static struct {
    altheon_glasses_config_t cfg;
    uint16_t conn_handle;
    uint16_t tx_val_handle;
    bool connected;
    uint8_t own_addr_type;
} G;

static void start_advertising(void);

// Parse "wake" / "tap" / "gesture:next" / "say:hello there".
static void parse_command(const char *buf, int len) {
    char line[160]; int n = len < (int)sizeof(line)-1 ? len : (int)sizeof(line)-1;
    memcpy(line, buf, n); line[n] = '\0';
    char *colon = strchr(line, ':');
    const char *arg = colon ? colon+1 : "";
    if (colon) *colon = '\0';

    altheon_glass_cmd_t c = ALTHEON_GLASS_UNKNOWN;
    if (!strcmp(line,"wake"))      c = ALTHEON_GLASS_WAKE;
    else if (!strcmp(line,"tap"))  c = ALTHEON_GLASS_TAP;
    else if (!strcmp(line,"gesture")) c = ALTHEON_GLASS_GESTURE;
    else if (!strcmp(line,"say"))  c = ALTHEON_GLASS_DICTATION;

    ESP_LOGI(TAG, "glass cmd '%s' arg '%s'", line, arg);
    if (G.cfg.on_command) G.cfg.on_command(c, arg, G.cfg.ctx);
}

// RX characteristic write handler.
static int rx_access(uint16_t ch, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)ch;(void)attr;(void)arg;
    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR) {
        uint16_t len = OS_MBUF_PKTLEN(ctxt->om);
        char buf[160]; if (len > sizeof(buf)) len = sizeof(buf);
        ble_hs_mbuf_to_flat(ctxt->om, buf, len, NULL);
        parse_command(buf, len);
    }
    return 0;
}
static int tx_access(uint16_t ch, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg) {
    (void)ch;(void)attr;(void)ctxt;(void)arg; return 0; // notify-only
}

static const struct ble_gatt_svc_def SVCS[] = {
    { .type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = &SVC_UUID.u,
      .characteristics = (struct ble_gatt_chr_def[]){
        { .uuid = &TX_UUID.u, .access_cb = tx_access,
          .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &G.tx_val_handle },
        { .uuid = &RX_UUID.u, .access_cb = rx_access,
          .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP },
        { 0 } } },
    { 0 }
};

static int gap_event(struct ble_gap_event *event, void *arg) {
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            G.conn_handle = event->connect.conn_handle; G.connected = true;
            if (G.cfg.on_connection) G.cfg.on_connection(true, G.cfg.ctx);
            ESP_LOGI(TAG, "glasses connected");
        } else start_advertising();
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        G.connected = false;
        if (G.cfg.on_connection) G.cfg.on_connection(false, G.cfg.ctx);
        ESP_LOGI(TAG, "glasses disconnected");
        start_advertising();
        break;
    default: break;
    }
    return 0;
}

static void start_advertising(void) {
    struct ble_gap_adv_params adv = {0};
    adv.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv.disc_mode = BLE_GAP_DISC_MODE_GEN;

    struct ble_hs_adv_fields f = {0};
    const char *name = G.cfg.device_name ? G.cfg.device_name : "Altheon";
    f.name = (uint8_t*)name; f.name_len = strlen(name); f.name_is_complete = 1;
    f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    ble_gap_adv_set_fields(&f);
    ble_gap_adv_start(G.own_addr_type, NULL, BLE_HS_FOREVER, &adv, gap_event, NULL);
    ESP_LOGI(TAG, "advertising as '%s'", name);
}

static void on_sync(void) {
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &G.own_addr_type);
    start_advertising();
}

esp_err_t altheon_glasses_start_pairing(uint16_t seconds) {
    (void)seconds; // advertising runs continuously; this re-arms it + bonding
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_sc = 1;                 // secure connections
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    if (!G.connected) { ble_gap_adv_stop(); start_advertising(); }
    ESP_LOGW(TAG, "glasses pairing mode — connect from your glasses now");
    return ESP_OK;
}
static void host_task(void *param) { (void)param; nimble_port_run(); nimble_port_freertos_deinit(); }

esp_err_t altheon_glasses_init(const altheon_glasses_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    memset(&G, 0, sizeof(G)); G.cfg = *cfg;
    if (nvs_flash_init() == ESP_ERR_NVS_NO_FREE_PAGES) { nvs_flash_erase(); nvs_flash_init(); }

    if (nimble_port_init() != 0) { ESP_LOGE(TAG, "nimble init failed"); return ESP_FAIL; }
    ble_hs_cfg.sync_cb = on_sync;
    ble_svc_gap_init(); ble_svc_gatt_init();
    ble_gatts_count_cfg(SVCS); ble_gatts_add_svcs(SVCS);
    ble_svc_gap_device_name_set(cfg->device_name ? cfg->device_name : "Altheon");
    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "init ok");
    return ESP_OK;
}

esp_err_t altheon_glasses_send_hud(const char *text) {
    if (!G.connected || !text) return ESP_ERR_INVALID_STATE;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(text, strlen(text));
    if (!om) return ESP_ERR_NO_MEM;
    return ble_gatts_notify_custom(G.conn_handle, G.tx_val_handle, om) == 0 ? ESP_OK : ESP_FAIL;
}

bool altheon_glasses_connected(void) { return G.connected; }
