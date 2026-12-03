// altheon_flight.c — parsing and replies for flight tracking (no network here).
#include "altheon_flight.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "cJSON.h"

// Airline designators: IATA (on tickets, "AZ 610") -> ICAO (on the radio, "AZA610").
static const char *const AIRLINES[][2] = {
    {"AZ","ITY"},{"FR","RYR"},{"U2","EZY"},{"EC","EJU"},{"DS","EZS"},{"W6","WZZ"},{"W4","WMT"},{"VY","VLG"},
    {"LH","DLH"},{"LX","SWR"},{"OS","AUA"},{"SN","BEL"},{"EW","EWG"},{"4Y","OCN"},{"DE","CFG"},{"X3","TUI"},
    {"AF","AFR"},{"KL","KLM"},{"HV","TRA"},{"TO","TVF"},{"BA","BAW"},{"VS","VIR"},{"LS","EXS"},{"EI","EIN"},
    {"IB","IBE"},{"UX","AEA"},{"I2","IBS"},{"TP","TAP"},{"A3","AEE"},{"OA","OAL"},{"SK","SAS"},{"AY","FIN"},
    {"DY","NOZ"},{"D8","NSZ"},{"LO","LOT"},{"OK","CSA"},{"RO","ROT"},{"JU","ASL"},{"TK","THY"},{"PC","PGT"},
    {"V7","VOE"},{"NO","NOS"},{"BT","BTI"},{"SU","AFL"},{"PS","AUI"},{"LY","ELY"},
    {"EK","UAE"},{"QR","QTR"},{"EY","ETD"},{"SV","SVA"},{"MS","MSR"},{"RJ","RJA"},{"AT","RAM"},{"ET","ETH"},
    {"G9","ABY"},{"FZ","FDB"},{"WY","OMA"},{"GF","GFA"},{"KU","KAC"},{"ME","MEA"},{"TU","TAR"},
    {"AA","AAL"},{"UA","UAL"},{"DL","DAL"},{"WN","SWA"},{"B6","JBU"},{"AS","ASA"},{"NK","NKS"},{"F9","FFT"},
    {"AC","ACA"},{"WS","WJA"},{"AM","AMX"},{"Y4","VOI"},{"LA","LAN"},{"AR","ARG"},{"G3","GLO"},{"AD","AZU"},
    {"AV","AVA"},{"CM","CMP"},
    {"CA","CCA"},{"MU","CES"},{"CZ","CSN"},{"HU","CHH"},{"CX","CPA"},{"BR","EVA"},{"CI","CAL"},
    {"NH","ANA"},{"JL","JAL"},{"KE","KAL"},{"OZ","AAR"},{"SQ","SIA"},{"TG","THA"},{"MH","MAS"},{"GA","GIA"},
    {"VN","HVN"},{"PR","PAL"},{"AI","AIC"},{"6E","IGO"},{"QF","QFA"},{"VA","VOZ"},{"NZ","ANZ"},{"SA","SAA"},
    {NULL,NULL}
};

static void squeeze_upper(const char *in, char *o, size_t n) {
    size_t k = 0;
    for (; in && *in && k + 1 < n; in++) if (isalnum((unsigned char)*in) || *in == '-') o[k++] = (char)toupper((unsigned char)*in);
    o[k] = '\0';
}

altheon_fl_kind_t altheon_flight_parse(const char *q, char *out, size_t n) {
    if (!q || !out || n < 12) return ALTHEON_FL_BAD;
    char s[24]; squeeze_upper(q, s, sizeof s);
    size_t L = strlen(s);
    if (L < 3 || L > 10) return ALTHEON_FL_BAD;
    if (strchr(s, '-')) { snprintf(out, n, "%s", s); return ALTHEON_FL_REG; }     // EI-DTB, D-AIZZ
    // Callsign with the ICAO airline code already (ITY610): 3 letters, then a digit.
    if (L >= 4 && isalpha((unsigned char)s[0]) && isalpha((unsigned char)s[1]) && isalpha((unsigned char)s[2]) && isdigit((unsigned char)s[3])) {
        snprintf(out, n, "%s", s); return ALTHEON_FL_CALLSIGN;
    }
    // US registration N123AB (before flight numbers: "N1..." is no airline).
    if (s[0] == 'N' && isdigit((unsigned char)s[1])) { snprintf(out, n, "%s", s); return ALTHEON_FL_REG; }
    // Flight number with the IATA airline code (AZ610, U21234, 6E203).
    if (isalnum((unsigned char)s[0]) && isalnum((unsigned char)s[1]) && isdigit((unsigned char)s[2]) && !(isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]))) {
        char air[3] = { s[0], s[1], 0 };
        const char *num = s + 2;
        while (*num == '0' && num[1]) num++;          // AZ0610 -> 610
        for (int i = 0; AIRLINES[i][0]; i++) if (!strcmp(AIRLINES[i][0], air)) { snprintf(out, n, "%s%s", AIRLINES[i][1], num); return ALTHEON_FL_CALLSIGN; }
        snprintf(out, n, "%s", s); return ALTHEON_FL_CALLSIGN;   // airline not in the list: try as said
    }
    // 24-bit transponder address (4CA9B6).
    if (L == 6) {
        bool hex = true; for (const char *p = s; *p; p++) if (!isxdigit((unsigned char)*p)) hex = false;
        if (hex) { for (size_t i = 0; i < L && i + 1 < n; i++) out[i] = (char)tolower((unsigned char)s[i]); out[L] = 0; return ALTHEON_FL_HEX; }
    }
    snprintf(out, n, "%s", s);
    return ALTHEON_FL_CALLSIGN;
}

int altheon_flight_url(altheon_fl_kind_t k, const char *id, char *out, size_t n) {
    if (!id || !*id || !out) return -1;
    for (const char *p = id; *p; p++) if (!isalnum((unsigned char)*p) && *p != '-') return -1;
    const char *path = k == ALTHEON_FL_CALLSIGN ? "callsign" : k == ALTHEON_FL_REG ? "reg" : k == ALTHEON_FL_HEX ? "hex" : NULL;
    if (!path) return -1;
    int w = snprintf(out, n, ALTHEON_FLIGHT_API "/v2/%s/%s", path, id);
    return (w > 0 && (size_t)w < n) ? 0 : -1;
}

char *altheon_flight_route_body(const char *callsign, double lat, double lon) {
    cJSON *r = cJSON_CreateObject(), *pl = cJSON_AddArrayToObject(r, "planes"), *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "callsign", callsign ? callsign : "");
    cJSON_AddNumberToObject(p, "lat", lat);
    cJSON_AddNumberToObject(p, "lng", lon);
    cJSON_AddItemToArray(pl, p);
    char *j = cJSON_PrintUnformatted(r); cJSON_Delete(r); return j;
}

static const char *str(const cJSON *o, const char *k) {
    const cJSON *v = cJSON_GetObjectItem(o, k); return cJSON_IsString(v) ? v->valuestring : NULL;
}
static void trim(char *s) { size_t L = strlen(s); while (L && s[L - 1] == ' ') s[--L] = 0; }

int altheon_flight_summary(const char *query, const char *aj, const char *rj, char *out, size_t n) {
    cJSON *a = aj ? cJSON_Parse(aj) : NULL, *r = rj ? cJSON_Parse(rj) : NULL;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "asked", query ? query : "");
    const cJSON *ac = cJSON_GetObjectItem(a, "ac");
    const cJSON *p = cJSON_IsArray(ac) ? cJSON_GetArrayItem(ac, 0) : NULL;
    if (!p) {
        cJSON_AddBoolToObject(o, "found", 0);
        cJSON_AddStringToObject(o, "note", "Not in the air right now, or out of receiver range (over the sea, or on the ground). Try again later, or check the airline's app for gate and delay times.");
    } else {
        cJSON_AddBoolToObject(o, "found", 1);
        char cs[16] = ""; if (str(p, "flight")) { snprintf(cs, sizeof cs, "%s", str(p, "flight")); trim(cs); }
        if (cs[0]) cJSON_AddStringToObject(o, "callsign", cs);
        if (str(p, "r")) cJSON_AddStringToObject(o, "registration", str(p, "r"));
        if (str(p, "desc")) cJSON_AddStringToObject(o, "aircraft", str(p, "desc"));
        else if (str(p, "t")) cJSON_AddStringToObject(o, "aircraft_type", str(p, "t"));
        const cJSON *lat = cJSON_GetObjectItem(p, "lat"), *lon = cJSON_GetObjectItem(p, "lon");
        if (cJSON_IsNumber(lat) && cJSON_IsNumber(lon)) {
            cJSON_AddNumberToObject(o, "lat", (double)(long)(lat->valuedouble * 1000) / 1000);
            cJSON_AddNumberToObject(o, "lon", (double)(long)(lon->valuedouble * 1000) / 1000);
        }
        const cJSON *alt = cJSON_GetObjectItem(p, "alt_baro");
        if (cJSON_IsString(alt) && !strcmp(alt->valuestring, "ground")) cJSON_AddStringToObject(o, "status", "on the ground");
        else if (cJSON_IsNumber(alt)) {
            cJSON_AddNumberToObject(o, "altitude_m", (int)(alt->valuedouble * 0.3048 / 10) * 10);
            cJSON_AddNumberToObject(o, "altitude_ft", (int)alt->valuedouble);
            const cJSON *vr = cJSON_GetObjectItem(p, "baro_rate");
            if (cJSON_IsNumber(vr)) cJSON_AddStringToObject(o, "status", vr->valuedouble > 500 ? "climbing" : vr->valuedouble < -500 ? "descending" : "cruising");
        }
        const cJSON *gs = cJSON_GetObjectItem(p, "gs");
        if (cJSON_IsNumber(gs)) cJSON_AddNumberToObject(o, "speed_kmh", (int)(gs->valuedouble * 1.852));
        const cJSON *tr = cJSON_GetObjectItem(p, "track");
        if (cJSON_IsNumber(tr)) {
            static const char *const D[] = {"north","north-east","east","south-east","south","south-west","west","north-west"};
            cJSON_AddStringToObject(o, "heading", D[(int)((tr->valuedouble + 22.5) / 45) % 8]);
        }
        const cJSON *seen = cJSON_GetObjectItem(p, "seen_pos");
        if (cJSON_IsNumber(seen)) cJSON_AddNumberToObject(o, "position_age_s", (int)seen->valuedouble);
        // Route: first plausible answer
        const cJSON *rt = cJSON_IsArray(r) ? cJSON_GetArrayItem(r, 0) : NULL;
        if (rt) {
            const char *codes = str(rt, "_airport_codes_iata"); if (!codes) codes = str(rt, "airport_codes");
            if (codes && strcmp(codes, "unknown")) cJSON_AddStringToObject(o, "route", codes);
            const cJSON *aps = cJSON_GetObjectItem(rt, "_airports");
            if (cJSON_IsArray(aps) && cJSON_GetArraySize(aps) >= 2) {
                const cJSON *f = cJSON_GetArrayItem(aps, 0), *t = cJSON_GetArrayItem(aps, cJSON_GetArraySize(aps) - 1);
                char b[120];
                snprintf(b, sizeof b, "%s%s%s", str(f, "name") ? str(f, "name") : "", str(f, "location") ? ", " : "", str(f, "location") ? str(f, "location") : "");
                cJSON_AddStringToObject(o, "from", b);
                snprintf(b, sizeof b, "%s%s%s", str(t, "name") ? str(t, "name") : "", str(t, "location") ? ", " : "", str(t, "location") ? str(t, "location") : "");
                cJSON_AddStringToObject(o, "to", b);
            }
            const cJSON *pl = cJSON_GetObjectItem(rt, "plausible");
            if (pl && !cJSON_IsTrue(pl) && !(cJSON_IsNumber(pl) && pl->valuedouble)) cJSON_AddStringToObject(o, "route_note", "route is a best guess");
        }
        cJSON_AddStringToObject(o, "source", "adsb.lol open ADS-B data");
    }
    char *j = cJSON_PrintUnformatted(o);
    int ok = j && strlen(j) < n;
    snprintf(out, n, "%s", ok ? j : "{\"found\":false,\"note\":\"answer too long\"}");
    free(j); cJSON_Delete(o); cJSON_Delete(a); cJSON_Delete(r);
    return ok ? 0 : -1;
}
