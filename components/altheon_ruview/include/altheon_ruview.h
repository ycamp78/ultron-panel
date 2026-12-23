// altheon_ruview.h — RuView WiFi-CSI presence sensing, as a switchable mode.
//
// GOAL: let the panel act as a RuView CSI sensor node, feeding the user's own
// RuView Rust sensing server (run separately, e.g. on a PC that stays on).
//
// WHY A MODE SWITCH, NOT A BACKGROUND SERVICE: RuView's own firmware captures
// CSI via promiscuous Wi-Fi mode, and its own developers documented a real
// crash ("crashes Core 0 in wDev_ProcessFiq") under a heavy rate of ordinary
// WiFi data traffic -- exactly what Altheon's own voice streaming to Gemini
// generates. Rather than risk that collision, RuView sensing and Altheon's
// normal operation never run at the same time on this chip: the user picks
// one mode or the other from the settings panel, never both at once.
//
// WIRE FORMAT: streams raw CSI as RuView's own documented 20-byte-header UDP
// frame (magic 0xC5110001, little-endian fields; see csi_serialize_frame() in
// ruvnet/ruview's firmware/esp32-csi-node/main/csi_collector.c, which this
// mirrors byte-for-byte) so it is understood as-is by RuView's existing Rust
// aggregator -- nothing on the server side needs to change.

#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Call once at boot, alongside the other altheon_*_init() calls. Reads any
// saved server IP from settings; does not touch Wi-Fi or start sensing.
esp_err_t altheon_ruview_init(void);

// Switch into RuView sensing mode: the caller is responsible for having
// already quieted Altheon's own activity (stop listening, let any in-flight
// Gemini exchange finish) before calling this -- see altheon_ui_panel.c's
// ruview toggle for the expected sequence. Enables Wi-Fi promiscuous capture
// (management frames only) and CSI reporting, and starts streaming frames by
// UDP to the configured server.
esp_err_t altheon_ruview_enter(void);

// Switch back to normal Altheon operation: disables CSI/promiscuous capture
// and closes the UDP socket. Safe to call even if not currently active.
esp_err_t altheon_ruview_exit(void);

bool altheon_ruview_is_active(void);

// The RuView sensing server's address, as entered on the panel (empty string
// if never set). Stored via altheon_config, key "ruview_server_ip".
const char *altheon_ruview_server_ip(void);
esp_err_t   altheon_ruview_set_server_ip(const char *ip);

#ifdef __cplusplus
}
#endif
