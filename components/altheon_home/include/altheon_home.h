// altheon_home.h — the home page's devices: heaters and every wireless device.
//
// Read from Home Assistant (one /api/states call), which already knows the
// thermostats, smart plugs and lights, and which phones, TVs and speakers are on
// the Wi-Fi (router integrations) or nearby over Bluetooth. New devices appear
// on the home page by themselves at the next refresh.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_HOME_MAX 24

typedef enum { AH_HEATER, AH_LIGHT, AH_SWITCH, AH_MEDIA, AH_WIFI, AH_BT } altheon_home_kind_t;

typedef struct {
    char  entity[48];            // "climate.living_room"; "bt:" + name for the panel's own Bluetooth
    char  name[32];              // "Living room"
    altheon_home_kind_t kind;
    bool  on;                    // heating / on / connected
    float temp, target;          // heaters: current and set temperature (NAN if unknown)
    bool  controllable;          // can be switched from the panel
    signed char people;          // heaters: people seen in this room now (-1 = no camera for it)
    bool  phone;                 // a phone / watch at home (counts as someone at home)
    char  mode;                  // heaters: 'c' comfort, 'e' eco (room empty), 'a' away, 'm' manual hold, 0 none
} altheon_home_item_t;

// --- Heating that follows people -------------------------------------------
// Each heater follows the people the cameras see in its room:
//   people in the room (or seen in the last empty_min minutes) -> comfort
//   room empty but someone at home                             -> eco
//   nobody at home (no one seen, no phone on the Wi-Fi)       -> away
// A temperature set by hand (tile -/+ or voice) is kept for hold_min minutes.
typedef struct {
    bool  on;                    // automatic heating on
    float comfort, eco, away;    // °C (default 21 / 18 / 16)
    int   empty_min;             // room counts as empty after this long (default 15)
    int   hold_min;              // manual temperature kept this long (default 120)
} altheon_heat_cfg_t;
// Which temperature a heater should have now, and why ('c','e','a','m').
// room_seen_ms_ago: last time a person was seen in its room (<0 = never / no camera).
float altheon_heat_target(const altheon_heat_cfg_t *c, long room_seen_ms_ago, bool anyone_home,
                          long manual_ms_ago, float manual_target, char *mode);
// Does a camera zone ("living", "salotto", "kitchen") belong to this heater?
bool altheon_heat_zone_match(const altheon_home_item_t *heater, const char *zone);

// Parse Home Assistant's /api/states answer: heaters first, then lights,
// switches, media players and connected wireless devices. Returns the count.
int altheon_home_parse(const char *states_json, altheon_home_item_t *out, int max);
// A heater by name or room words ("living room", "bagno"); NULL if none.
const altheon_home_item_t *altheon_home_find(const altheon_home_item_t *items, int n, const char *words, altheon_home_kind_t kind);
// The Home Assistant service call for an action on an item:
//   "on", "off", "toggle", or "set" (heaters: value = target temperature °C).
// Writes the path ("/api/services/climate/set_temperature") and a JSON body
// (caller frees). Returns 0, or -1 if the item can't do that.
int altheon_home_service(const altheon_home_item_t *it, const char *action, float value, char *path, size_t n, char **body);
// One-line summary for the agent / the home page.
int altheon_home_describe(const altheon_home_item_t *it, char *out, size_t n);

// Body for media_player.play_media: play a sound URL on a speaker entity.
int altheon_home_play_body(const char *entity, const char *url, char *out, size_t n);
int altheon_home_play_body_ex(const char *entity, const char *url, bool announce, char *out, size_t n);
// Any Home Assistant device by entity id: lights (on/off/toggle/brightness 0-100/colour temp),
// switches, plugs, fans, covers and blinds (open/close/stop/position), scenes and scripts
// (activate), media players (play/pause/stop/next/previous/volume 0-100), locks (lock only:
// unlocking a door is never done by voice). Fills the service path and JSON body.
int altheon_home_control_body(const char *entity, const char *action, float value, char *path, size_t pn, char *body, size_t bn);
// Network side (Home Assistant base URL + long-lived token).
esp_err_t altheon_home_refresh(const char *base, const char *token, altheon_home_item_t *out, int max, int *count);
esp_err_t altheon_home_call(const char *base, const char *token, const altheon_home_item_t *it, const char *action, float value);
esp_err_t altheon_home_play_url(const char *base, const char *token, const char *entity, const char *url);
esp_err_t altheon_home_play_media(const char *base, const char *token, const char *entity, const char *url);   // music: no announce ducking
esp_err_t altheon_home_post(const char *base, const char *token, const char *path, const char *body);

#ifdef __cplusplus
}
#endif
