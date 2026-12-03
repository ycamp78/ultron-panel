// ultron_glasses.h — BLE link to AR / smart glasses for direct interaction.
//
// Two ways glasses connect to Ultron:
//   * AUDIO glasses (Ray-Ban Meta, Bose Frames) are just a Bluetooth headset —
//     use ultron_bt (voice out + mic in). Nothing here needed.
//   * AR / HUD glasses need a DATA link to show text on the lens and send taps,
//     gestures, and dictation back. This component is that link.
//
// Ultron runs a BLE GATT server (the S3 has BLE) that the glasses — or their
// companion app, or a small custom glasses app — connect to:
//   * RX  (write):  glasses -> Ultron  — commands/opcodes (wake, tap, gesture,
//                   dictated text).
//   * TX  (notify): Ultron -> glasses  — text to show on the HUD (captions of
//                   what Ultron says, status, short answers).
//
// So you can tap the glasses to wake Ultron, speak, hear the reply through the
// glasses' speakers (via ultron_bt), and read it on the lens.

#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Commands the glasses send to Ultron (parsed from the RX characteristic).
// Wire format is a short line: "wake", "tap", "gesture:next", "say:<text>".
typedef enum {
    ULTRON_GLASS_WAKE = 0,  // start listening
    ULTRON_GLASS_TAP,       // confirm / select
    ULTRON_GLASS_GESTURE,   // swipe/next (detail in arg)
    ULTRON_GLASS_DICTATION, // the glasses already did STT; arg is the text
    ULTRON_GLASS_UNKNOWN,
} ultron_glass_cmd_t;

typedef struct {
    const char *device_name;  // BLE advertised name, e.g. "Ultron"
    void (*on_command)(ultron_glass_cmd_t cmd, const char *arg, void *ctx);
    void (*on_connection)(bool connected, void *ctx);
    void *ctx;
} ultron_glasses_config_t;

esp_err_t ultron_glasses_init(const ultron_glasses_config_t *cfg);

// Enter pairing mode: make Ultron discoverable and bondable so a new pair of
// glasses can connect. Call from "Ultron, pair my glasses" / a Settings action.
esp_err_t ultron_glasses_start_pairing(uint16_t seconds);

// Push text to the glasses HUD (notify). Safe to call from any task.
esp_err_t ultron_glasses_send_hud(const char *text);

bool ultron_glasses_connected(void);

#ifdef __cplusplus
}
#endif
