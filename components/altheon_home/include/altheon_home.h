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
} altheon_home_item_t;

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

// Network side (Home Assistant base URL + long-lived token).
esp_err_t altheon_home_refresh(const char *base, const char *token, altheon_home_item_t *out, int max, int *count);
esp_err_t altheon_home_call(const char *base, const char *token, const altheon_home_item_t *it, const char *action, float value);

#ifdef __cplusplus
}
#endif
