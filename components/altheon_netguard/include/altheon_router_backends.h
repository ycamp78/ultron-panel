// altheon_router_backends.h — ready-made router backends.
#pragma once

#include "altheon_netguard.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- Home Assistant (universal) ----------------------------------------------
// The portable path: Home Assistant already integrates FRITZ!Box, MikroTik,
// OpenWRT, ASUS, UniFi and more, so one backend reaches essentially any router.
//
// Convention: register each controllable device with its HA *switch* entity_id
// as the "mac" argument (e.g. "switch.ipad_internet_access"). pause -> turn_off,
// resume -> turn_on. list_clients reads device_tracker states.
typedef struct {
    const char *base_url;  // "http://homeassistant.local:8123"
    const char *token;     // long-lived access token
} altheon_ha_cfg_t;

altheon_router_backend_t altheon_router_homeassistant(altheon_ha_cfg_t *cfg);

// --- Direct backends (stubs to fill for a specific router) -------------------
// If you prefer talking to the router directly instead of via Home Assistant:
//   * FRITZ!Box : TR-064 SOAP (X_AVM-DE_HostFilter / set internet access).
//   * MikroTik  : RouterOS REST/API (add address-list or firewall rule by MAC).
//   * OpenWRT   : ubus / LuCI RPC (firewall rule or nftables set by MAC).
// Each only needs pause(mac)/resume(mac)/list_clients() implemented against
// that router's own admin API. See README for endpoint notes.

#ifdef __cplusplus
}
#endif
