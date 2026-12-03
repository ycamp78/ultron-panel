#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
typedef struct { uint8_t type; } ble_uuid_t;
typedef struct { ble_uuid_t u; uint8_t value[16]; } ble_uuid128_t;
#define BLE_UUID128_INIT(...) { .u = { .type = 128 }, .value = { __VA_ARGS__ } }
struct os_mbuf { uint8_t *om_data; uint16_t om_len; };
#define OS_MBUF_PKTLEN(om) ((om)->om_len)
struct ble_gatt_access_ctxt { uint8_t op; struct os_mbuf *om; };
typedef int ble_gatt_access_fn(uint16_t, uint16_t, struct ble_gatt_access_ctxt*, void*);
struct ble_gatt_chr_def { const ble_uuid_t *uuid; ble_gatt_access_fn *access_cb; void *arg; void *descriptors; uint16_t flags; uint8_t min_key_size; uint16_t *val_handle; };
struct ble_gatt_svc_def { uint8_t type; const ble_uuid_t *uuid; const struct ble_gatt_svc_def **includes; const struct ble_gatt_chr_def *characteristics; };
#define BLE_GATT_SVC_TYPE_PRIMARY 1
#define BLE_GATT_ACCESS_OP_WRITE_CHR 1
#define BLE_GATT_ACCESS_OP_READ_CHR 0
#define BLE_GATT_CHR_F_READ 0x02
#define BLE_GATT_CHR_F_WRITE_NO_RSP 0x04
#define BLE_GATT_CHR_F_WRITE 0x08
#define BLE_GATT_CHR_F_NOTIFY 0x10
struct ble_gap_event { uint8_t type; union { struct { int status; uint16_t conn_handle; } connect; struct { int reason; } disconnect; }; };
#define BLE_GAP_EVENT_CONNECT 0
#define BLE_GAP_EVENT_DISCONNECT 1
#define BLE_GAP_EVENT_ADV_COMPLETE 9
struct ble_gap_adv_params { uint8_t conn_mode, disc_mode; uint16_t itvl_min, itvl_max; };
#define BLE_GAP_CONN_MODE_UND 2
#define BLE_GAP_DISC_MODE_GEN 2
struct ble_hs_adv_fields { uint8_t flags; const uint8_t *name; uint8_t name_len; unsigned name_is_complete:1; const ble_uuid128_t *uuids128; uint8_t num_uuids128; unsigned uuids128_is_complete:1; int8_t tx_pwr_lvl; unsigned tx_pwr_lvl_is_present:1; };
#define BLE_HS_ADV_F_DISC_GEN 0x02
#define BLE_HS_ADV_F_BREDR_UNSUP 0x04
#define BLE_HS_FOREVER 0x7fffffff
#define BLE_HS_CONN_HANDLE_NONE 0xffff
#define BLE_SM_PAIR_KEY_DIST_ENC 1
#define BLE_SM_PAIR_KEY_DIST_ID 2
struct ble_hs_cfg { void (*sync_cb)(void); void (*reset_cb)(int); unsigned sm_bonding:1, sm_mitm:1, sm_sc:1; uint8_t sm_our_key_dist, sm_their_key_dist, sm_io_cap; };
extern struct ble_hs_cfg ble_hs_cfg;
struct os_mbuf *ble_hs_mbuf_from_flat(const void*, uint16_t);
