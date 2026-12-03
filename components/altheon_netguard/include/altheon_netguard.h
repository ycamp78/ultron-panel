// altheon_netguard.h — defensive network agent for Altheon.
//
// SCOPE: YOUR OWN network only. Everything here manages devices on a network
// you control, through your router's own admin interface. There is NO packet
// injection / deauth, NO cracking, NO scanning of other networks.
//
// Features:
//   * Pause / resume a device on a schedule (e.g. a kid's iPad at bedtime) or
//     on voice command, with a spoken reminder before it goes offline.
//   * Alert when an UNKNOWN device joins your network.
//   * Check YOUR OWN passwords against known breach corpora (HIBP, k-anonymity
//     — the password never leaves the device in the clear).
//
// Router control goes through a pluggable backend. A Home Assistant backend
// acts as the universal path (it integrates FRITZ!Box, MikroTik, OpenWRT,
// ASUS, UniFi, etc.), with direct backends available for specific routers.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef ALTHEON_MAX_DEVICES
#define ALTHEON_MAX_DEVICES 24
#endif
#ifndef ALTHEON_MAX_WINDOWS
#define ALTHEON_MAX_WINDOWS 4
#endif
#ifndef ALTHEON_MAX_KNOWN_MACS
#define ALTHEON_MAX_KNOWN_MACS 64
#endif

// A client seen on the network.
typedef struct {
    char mac[18];   // "AA:BB:CC:DD:EE:FF"
    char name[32];
    char ip[16];
} altheon_client_t;

// Pluggable router backend. Implement against your router / Home Assistant.
typedef struct altheon_router_backend {
    const char *name;
    esp_err_t (*pause)(const struct altheon_router_backend *self, const char *mac);
    esp_err_t (*resume)(const struct altheon_router_backend *self, const char *mac);
    int (*list_clients)(const struct altheon_router_backend *self,
                        altheon_client_t *out, int max);
    void *user;
} altheon_router_backend_t;

// Days bitmask (bit0=Sun .. bit6=Sat).
#define ALTHEON_DAY(d) (1u << (d))
#define ALTHEON_WEEKDAYS 0x3E  // Mon..Fri
#define ALTHEON_EVERYDAY 0x7F

typedef struct {
    altheon_router_backend_t backend_copy; // set via altheon_netguard_set_backend
    uint16_t scan_interval_s;    // unknown-device scan cadence (e.g. 60)
    uint16_t pause_grace_s;      // spoken-warning grace before a scheduled pause
    void (*speak)(const char *text, void *ctx);          // reminders
    void (*alert)(const char *title, const char *body, void *ctx); // push/caregiver
    void *ctx;
} altheon_netguard_config_t;

esp_err_t altheon_netguard_init(const altheon_netguard_config_t *cfg);
esp_err_t altheon_netguard_set_backend(const altheon_router_backend_t *backend);

// Register a controllable device by friendly name + MAC.
esp_err_t altheon_netguard_add_device(const char *name, const char *mac);

// Add a recurring pause window to a device (e.g. bedtime 21:30 -> 07:00).
// Overnight windows (start_min > end_min) are supported.
esp_err_t altheon_netguard_add_pause_window(const char *name, uint8_t days_mask,
                                           uint16_t start_min, uint16_t end_min);

// Voice commands: "disconnect the iPad" / "let the iPad back on".
esp_err_t altheon_netguard_pause_now(const char *name, uint16_t minutes);
esp_err_t altheon_netguard_resume_now(const char *name);

// Known-device allowlist for unknown-device alerts.
esp_err_t altheon_netguard_add_known_mac(const char *mac);

// Check one of YOUR passwords against HIBP. Returns breach count (0 = not
// found), or -1 on error. The plaintext never leaves the device.
int altheon_netguard_check_password(const char *password);

#ifdef __cplusplus
}
#endif
