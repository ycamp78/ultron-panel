// altheon_net.h — portable connectivity for Altheon.
//
// GOAL: install the device anywhere with internet — your phone hotspot, a hotel
// Wi-Fi, a friend's house — and keep full remote control of home.
//
// How it stays reachable from anywhere:
//   * Wi-Fi manager joins any network; credentials for several are stored in
//     NVS and it auto-reconnects / falls back.
//   * Captive-portal detection (hotels) flags when you must finish a login page.
//   * A single OUTBOUND long-poll to your relay keeps the device reachable
//     behind NAT with NO port-forwarding — the relay can push commands to it,
//     and it posts results back.
//   * Home-LAN things (router, cameras, Home Assistant) are reached through the
//     relay -> home-agent when away, or directly when on the home network.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ALTHEON_NET_DOWN = 0,     // no link
    ALTHEON_NET_CONNECTING,
    ALTHEON_NET_CAPTIVE,      // joined Wi-Fi but a portal login is required
    ALTHEON_NET_ONLINE,       // internet reachable
} altheon_net_state_t;

typedef struct {
    const char *relay_url;   // e.g. https://relay.yourdomain.com  (reachable anywhere)
    const char *device_id;
    const char *token;

    const char *ap_ssid;     // provisioning SoftAP name, e.g. "Altheon-Setup"
    const char *ap_pass;     // provisioning AP password (>=8 chars) or NULL for open

    void (*on_state)(altheon_net_state_t s, const char *ip, void *ctx);
    // A command pushed down from the relay (remote control of this device).
    void (*on_relay_command)(const char *json, void *ctx);
    // Setup page submitted: the whole urlencoded form (API keys, relay, home
    // details). Wi-Fi fields are saved by altheon_net itself.
    void (*on_setup_form)(const char *form_body, void *ctx);
    void *ctx;
} altheon_net_config_t;

esp_err_t altheon_net_init(const altheon_net_config_t *cfg);

// Save Wi-Fi credentials (persisted to NVS). Call for each network you want the
// device to be able to join (home, hotspot, office...).
esp_err_t altheon_net_add_network(const char *ssid, const char *pass);

// Connect using stored credentials and keep reconnecting; start the relay link.
esp_err_t altheon_net_start(void);

// Start SoftAP provisioning: the device hosts "Altheon-Setup" with a small web
// form to add a network. Use this for first setup or a brand-new hotel Wi-Fi
// (also configurable from the touch UI).
esp_err_t altheon_net_start_provisioning(void);

// The same, when someone is about to join it with a phone: for a while the panel stops
// looking for its own Wi-Fi, which would disturb the phone.
void altheon_net_setup_invite(void);

altheon_net_state_t altheon_net_state(void);
bool altheon_net_is_online(void);
// No radio naps: quicker answers. Never together with Bluetooth (the radio is shared).
void altheon_net_full_speed(void);
bool altheon_net_has_saved(void);          // at least one Wi-Fi network is stored

// Post an event/result up to the relay (outbound). Returns 0 on success.
int altheon_net_relay_post(const char *path, const char *json);

// ── Auto-switching (follow-the-phone) ────────────────────────────────────────
//
// When a paired phone moves onto a saved Wi-Fi network, the companion app sends
// a beacon to the relay.  The relay pushes {"type":"network_beacon",...} to the
// device.  altheon_net_on_beacon() is called by main's on_relay_command handler
// to feed that signal into the switcher.
//
// Network priority (highest wins):
//   PRIO_HOME      = 100  (explicitly marked home network)
//   PRIO_KNOWN     =  50  (any other saved network seen by the phone)
//   PRIO_HOTSPOT   =  10  (phone cellular hotspot — fallback)
//   PRIO_PROVISIONING = 0 (SoftAP — setup only)
//
// Rules:
//   • A switch only happens when the new network's priority > current + HYSTERESIS(20).
//   • If Altheon is already on a network it doesn't recognise as saved, it will
//     always accept a beacon for a saved one (phone is saying "I see this net").
//   • If the phone goes offline (no beacon for >BEACON_TIMEOUT_S seconds), Altheon
//     does NOT disconnect — it stays on the last good network. The human is assumed
//     to still be reachable via relay.

#define ALTHEON_NET_PRIO_HOME         100
#define ALTHEON_NET_PRIO_KNOWN         50
#define ALTHEON_NET_PRIO_HOTSPOT       10
#define ALTHEON_NET_PRIO_PROVISIONING   0

// Call when you receive a network beacon from the relay (on_relay_command sees
// {"type":"network_beacon","ssid":"...","pass":"...","priority":50}).
// If the target network is not yet stored, it is saved automatically (the user
// already gave consent on the phone side before the beacon was sent).
esp_err_t altheon_net_on_beacon(const char *ssid, const char *pass, int priority);

// Mark a saved network with an explicit priority (call after add_network).
// Use ALTHEON_NET_PRIO_HOME for the primary home network.
esp_err_t altheon_net_set_priority(const char *ssid, int priority);

// Returns the SSID Altheon is currently associated with (empty string if not connected).
const char *altheon_net_current_ssid(void);

// ── Free / open hotspot fallback ──────────────────────────────────────────────
//
// When all saved networks fail, Altheon can scan for open (unencrypted) Wi-Fi
// and connect to the strongest one, attempting a simple captive-portal bypass
// (submits the "accept terms" form found on most café/hotel/airport portals).
//
// SAFETY:
//  • Only OPEN networks (no WPA/WEP cracking or guessing).
//  • Portal bypass only submits generic "accept" fields — never credentials or
//    payment info.
//  • The user can disable this feature at any time (NVS or agent tool).
//
// Returns true if internet becomes reachable.
bool altheon_freespot_try(void);

// ── Choosing a network (Wi-Fi screen on the panel) ──────────────────────────
#define ALTHEON_NET_SCAN_MAX 24
typedef struct {
    char ssid[33];
    int  rssi;                // dBm
    bool secure;              // needs a password
    bool supported;           // false: company networks with a user name
    bool saved;               // password already stored on the panel
    bool current;             // connected to it now
} altheon_net_ap_t;
typedef enum { ALTHEON_JOIN_OK, ALTHEON_JOIN_BAD_PASSWORD, ALTHEON_JOIN_NOT_FOUND, ALTHEON_JOIN_FAILED } altheon_net_join_result_t;
typedef void (*altheon_net_scan_cb_t)(const altheon_net_ap_t *aps, int count, void *ctx);   // count -1 = scan failed
typedef void (*altheon_net_join_cb_t)(altheon_net_join_result_t r, const char *ssid, void *ctx);
typedef void (*altheon_net_share_cb_t)(const char *qr_text, void *ctx);                     // NULL = could not start
// All return at once; callbacks arrive on another task.
void      altheon_net_hold(bool on);      // true while the user is choosing: no automatic reconnecting
void      altheon_net_scan(altheon_net_scan_cb_t cb, void *ctx);
// pass NULL = use the password already saved on the panel. A new network is
// saved only after it has connected.
esp_err_t altheon_net_join(const char *ssid, const char *pass, altheon_net_join_cb_t cb, void *ctx);
// Wi-Fi Easy Connect: show qr_text as a QR code; an Android phone scans it and
// sends the password it has saved. Needs no typing.
void      altheon_net_share_start(altheon_net_share_cb_t qr, altheon_net_join_cb_t done, void *ctx);
void      altheon_net_share_stop(void);

// Enable / disable the free-hotspot fallback.
void altheon_freespot_set_enabled(bool enabled);

#ifdef __cplusplus
}
#endif
