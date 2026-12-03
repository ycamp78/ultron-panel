// altheon_glasses.h — BLE link to AR / smart glasses for direct interaction.
//
// Two ways glasses connect to Altheon:
//   * AUDIO glasses (Ray-Ban Meta, Bose Frames) are just a Bluetooth headset —
//     use altheon_bt (voice out + mic in). Nothing here needed.
//   * AR / HUD glasses need a DATA link to show text on the lens and send taps,
//     gestures, and dictation back. This component is that link.
//
// Altheon runs a BLE GATT server (the S3 has BLE) that the glasses — or their
// companion app, or a small custom glasses app — connect to:
//   * RX  (write):  glasses -> Altheon  — commands/opcodes (wake, tap, gesture,
//                   dictated text).
//   * TX  (notify): Altheon -> glasses  — text to show on the HUD (captions of
//                   what Altheon says, status, short answers).
//
// So you can tap the glasses to wake Altheon, speak, hear the reply through the
// glasses' speakers (via altheon_bt), and read it on the lens.

#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Commands the glasses send to Altheon (parsed from the RX characteristic).
// Wire format is a short line: "wake", "tap", "gesture:next", "say:<text>".
typedef enum {
    ALTHEON_GLASS_WAKE = 0,  // start listening
    ALTHEON_GLASS_TAP,       // confirm / select
    ALTHEON_GLASS_GESTURE,   // swipe/next (detail in arg)
    ALTHEON_GLASS_DICTATION, // the glasses already did STT; arg is the text
    ALTHEON_GLASS_UNKNOWN,
} altheon_glass_cmd_t;

typedef struct {
    const char *device_name;  // BLE advertised name, e.g. "Altheon"
    void (*on_command)(altheon_glass_cmd_t cmd, const char *arg, void *ctx);
    void (*on_connection)(bool connected, void *ctx);
    void *ctx;
} altheon_glasses_config_t;

esp_err_t altheon_glasses_init(const altheon_glasses_config_t *cfg);

// Enter pairing mode: make Altheon discoverable and bondable so a new pair of
// glasses can connect. Call from "Altheon, pair my glasses" / a Settings action.
esp_err_t altheon_glasses_start_pairing(uint16_t seconds);

// Push text to the glasses HUD (notify). Safe to call from any task.
esp_err_t altheon_glasses_send_hud(const char *text);

bool altheon_glasses_connected(void);

#ifdef __cplusplus
}
#endif
