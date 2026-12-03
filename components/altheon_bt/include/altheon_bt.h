// altheon_bt.h — Bluetooth audio output (headphones, speakers, car).
//
// HARDWARE REALITY — READ THIS
// ----------------------------
// The ESP32-S3 has **BLE only — no Classic Bluetooth (BR/EDR)**. A2DP (music)
// and HFP (hands-free/mic) are Classic profiles, so the S3 CANNOT stream to
// Bluetooth headphones/speakers/car stereos by itself.
//
// The supported path on this board is a small EXTERNAL Bluetooth-audio
// transmitter module (e.g. a BM83 / KCX-BT-EMITTER / BK3266-class board):
//   * Altheon's I2S speaker output feeds the module's I2S/analog input.
//   * The module pairs with the headphone/speaker/car and streams A2DP.
//   * The S3 controls it (scan/pair/connect) over UART with AT commands.
// For talking to Altheon through a car/headset mic (HFP), the module routes the
// remote mic back over I2S into Altheon's capture path.
//
// This component drives that control link and exposes a clean connect API. Swap
// the AT command strings in altheon_bt.c for your module's exact command set.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ALTHEON_BT_DISCONNECTED = 0,
    ALTHEON_BT_SCANNING,
    ALTHEON_BT_CONNECTING,
    ALTHEON_BT_CONNECTED,
} altheon_bt_state_t;

// Device category, inferred from the Bluetooth Class of Device.
typedef enum {
    ALTHEON_BT_KIND_UNKNOWN = 0,
    ALTHEON_BT_KIND_HEADPHONES,  // headset / headphones / earbuds
    ALTHEON_BT_KIND_SPEAKER,
    ALTHEON_BT_KIND_CAR,
} altheon_bt_kind_t;

typedef struct {
    char name[32];
    char addr[18];   // "AA:BB:CC:DD:EE:FF"
    uint32_t cod;    // raw Class of Device (0 if the module didn't report it)
    altheon_bt_kind_t kind;
} altheon_bt_device_t;

typedef struct {
    int uart, tx_gpio, rx_gpio, baud;   // control link to the transmitter module
    bool auto_reconnect;                // reconnect last device on boot (car use)
    bool headphones_only;              // ignore non-headphone devices when scanning
    void (*on_state)(altheon_bt_state_t s, const altheon_bt_device_t *dev, void *ctx);
    void (*on_device_found)(const altheon_bt_device_t *dev, void *ctx); // scan result
    void *ctx;
} altheon_bt_config_t;

esp_err_t altheon_bt_init(const altheon_bt_config_t *cfg);

// Scan for nearby audio devices for `seconds`; each hit fires on_device_found.
esp_err_t altheon_bt_scan(uint16_t seconds);

// Connect by MAC ("AA:BB:...") or by a case-insensitive name substring
// ("car", "jbl", "airpods"). The last successful device is remembered in NVS.
esp_err_t altheon_bt_connect(const char *name_or_addr);

// Reconnect the last paired device (e.g. the car when you get in).
esp_err_t altheon_bt_connect_last(void);

// Pair with only ONE kind of device: scans and auto-connects the first match of
// that kind (classified from the Bluetooth Class of Device), ignoring the rest.
// Great for "pair my headphones" without grabbing a nearby speaker or car.
esp_err_t altheon_bt_pair_kind(altheon_bt_kind_t kind, uint16_t scan_seconds);
esp_err_t altheon_bt_pair_headphones(void); // = pair_kind(HEADPHONES, 8)
esp_err_t altheon_bt_pair_speaker(void);    // = pair_kind(SPEAKER, 8)
esp_err_t altheon_bt_pair_car(void);        // = pair_kind(CAR, 8)

esp_err_t altheon_bt_disconnect(void);
altheon_bt_state_t altheon_bt_state(void);

// Name of the currently connected device, or "" if none.
const char *altheon_bt_connected_name(void);

#ifdef __cplusplus
}
#endif
