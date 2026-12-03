// altheon_flight.h — live flight tracking ("Where is flight AZ610?").
//
// Data: adsb.lol (github.com/adsblol), the open, community-run ADS-B network.
// Open data (ODbL 1.0), no account or key needed (500 lookups a day per
// panel without a key). Positions come from aircraft transponders received by
// volunteers, so a plane over the ocean or on the ground may not be visible.
#pragma once
#include <stddef.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif

#define ALTHEON_FLIGHT_API "https://api.adsb.lol"

// What the user said -> what to look up.
typedef enum { ALTHEON_FL_CALLSIGN, ALTHEON_FL_REG, ALTHEON_FL_HEX, ALTHEON_FL_BAD } altheon_fl_kind_t;
// "AZ 610", "az610", "AZA610" -> callsign "AZA610" (airline code turned into
// the ICAO code radios use); "EI-DTB" -> registration; "4ca9b6" -> transponder hex.
altheon_fl_kind_t altheon_flight_parse(const char *query, char *out, size_t n);
// The lookup URL for it.
int altheon_flight_url(altheon_fl_kind_t k, const char *id, char *out, size_t n);
// The body asking adsb.lol for a plane's route (from / to).
char *altheon_flight_route_body(const char *callsign, double lat, double lon);   // caller frees
// Reply for the agent: JSON with what was found, in plain units (m, km/h).
// aircraft_json = /v2 answer, route_json = routeset answer (may be NULL).
int altheon_flight_summary(const char *query, const char *aircraft_json, const char *route_json, char *out, size_t n);

// Does the whole lookup over the internet (aircraft, then its route).
esp_err_t altheon_flight_track(const char *query, char *out, size_t n);

#ifdef __cplusplus
}
#endif
