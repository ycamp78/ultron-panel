// altheon_home.c — Home Assistant states -> home page items (no network here).
#include "altheon_home.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

static bool has_word(const char *h, const char *const *w) {
    char low[96]; size_t i = 0;
    for (; h && h[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)h[i]);
    low[i] = 0;
    for (; *w; w++) if (strstr(low, *w)) return true;
    return false;
}
// Heater words in the 12 languages (a smart plug called "Stufa bagno" is a heater).
static const char *const HEAT[] = { "heat", "radiator", "boiler", "stufa", "termo", "riscald", "calorif",
    "chauff", "radiateur", "calefac", "estufa", "heiz", "θερμ", "καλορ", "σόμπα", "تدفئة", "مدفأة", "暖", "加热",
    "ヒーター", "暖房", "aquec", "отоп", "обогрев", "радиатор", "난방", "히터", NULL };

static const char *jstr(const cJSON *o, const char *k) {
    const cJSON *v = cJSON_GetObjectItem(o, k); return cJSON_IsString(v) ? v->valuestring : NULL;
}
static float jnum(const cJSON *o, const char *k) {
    const cJSON *v = cJSON_GetObjectItem(o, k);
    if (cJSON_IsNumber(v)) return (float)v->valuedouble;
    if (cJSON_IsString(v)) { char *e; double d = strtod(v->valuestring, &e); if (e != v->valuestring) return (float)d; }
    return NAN;
}
// Order on the home page: thermostats, heater plugs, lights, switches, media, wireless devices.
static int rank(const altheon_home_item_t *it, const char *id) {
    switch (it->kind) { case AH_HEATER: return strncmp(id, "switch.", 7) ? 0 : 1; case AH_LIGHT: return 2;
                        case AH_SWITCH: return 3; case AH_MEDIA: return 4; default: return 5; }
}

int altheon_home_parse(const char *js, altheon_home_item_t *out, int max) {
    cJSON *a = js ? cJSON_Parse(js) : NULL;
    int n = 0;
    if (!cJSON_IsArray(a) || !out || max <= 0) { cJSON_Delete(a); return 0; }
    for (int pass = 0; pass < 6; pass++) {
        const cJSON *e;
        cJSON_ArrayForEach(e, a) {
            if (n >= max) break;
            const char *id = jstr(e, "entity_id"), *st = jstr(e, "state");
            const cJSON *at = cJSON_GetObjectItem(e, "attributes");
            if (!id || !st || !strcmp(st, "unavailable")) continue;
            const char *fn = jstr(at, "friendly_name"); if (!fn) fn = strchr(id, '.') ? strchr(id, '.') + 1 : id;
            altheon_home_item_t it = { .temp = NAN, .target = NAN, .people = -1 };
            bool take = false;
            if (!strncmp(id, "climate.", 8) || !strncmp(id, "water_heater.", 13)) {
                it.kind = AH_HEATER; take = true; it.controllable = true;
                it.on = strcmp(st, "off") != 0;
                it.temp = jnum(at, "current_temperature"); it.target = jnum(at, "temperature");
            } else if (!strncmp(id, "switch.", 7) && (has_word(id, HEAT) || has_word(fn, HEAT))) {
                it.kind = AH_HEATER; take = true; it.controllable = true; it.on = !strcmp(st, "on");
            } else if (!strncmp(id, "light.", 6)) {
                it.kind = AH_LIGHT; take = true; it.controllable = true; it.on = !strcmp(st, "on");
            } else if (!strncmp(id, "switch.", 7)) {
                it.kind = AH_SWITCH; take = true; it.controllable = true; it.on = !strcmp(st, "on");
            } else if (!strncmp(id, "media_player.", 13)) {
                it.kind = AH_MEDIA; take = strcmp(st, "off") && strcmp(st, "standby"); it.controllable = true; it.on = true;
            } else if (!strncmp(id, "device_tracker.", 15) && !strcmp(st, "home")) {
                const char *src = jstr(at, "source_type");
                it.kind = (src && !strncmp(src, "bluetooth", 9)) ? AH_BT : AH_WIFI;   // router / ping = Wi-Fi
                take = true; it.on = true; it.controllable = false;
                static const char *const PH[] = { "phone", "iphone", "pixel", "galaxy", "telefon", "cell", "watch", "mobile", NULL };
                it.phone = (src && !strcmp(src, "gps")) || has_word(id, PH) || has_word(fn, PH);
            }
            if (!take || rank(&it, id) != pass) continue;
            snprintf(it.entity, sizeof it.entity, "%s", id);
            snprintf(it.name, sizeof it.name, "%s", fn);
            out[n++] = it;
        }
    }
    cJSON_Delete(a);
    return n;
}

const altheon_home_item_t *altheon_home_find(const altheon_home_item_t *it, int n, const char *words, altheon_home_kind_t kind) {
    const altheon_home_item_t *first = NULL;
    for (int i = 0; i < n; i++) {
        if (it[i].kind != kind) continue;
        if (!first) first = &it[i];
        if (!words || !*words) continue;
        char lw[64], ln[48]; size_t k;
        for (k = 0; words[k] && k < sizeof lw - 1; k++) lw[k] = (char)tolower((unsigned char)words[k]);
        lw[k] = 0;
        for (k = 0; it[i].name[k] && k < sizeof ln - 1; k++) ln[k] = (char)tolower((unsigned char)it[i].name[k]);
        ln[k] = 0;
        if (strstr(ln, lw) || strstr(lw, ln) || strstr(it[i].entity, lw)) return &it[i];
    }
    return (words && *words) ? NULL : first;
}

int altheon_home_service(const altheon_home_item_t *it, const char *action, float v, char *path, size_t n, char **body) {
    if (!it || !action || !path || !body || !it->controllable || !strncmp(it->entity, "bt:", 3)) return -1;
    char dom[24]; const char *dot = strchr(it->entity, '.');
    if (!dot || (size_t)(dot - it->entity) >= sizeof dom) return -1;
    memcpy(dom, it->entity, dot - it->entity); dom[dot - it->entity] = 0;
    for (const char *p = it->entity; *p; p++) if (!isalnum((unsigned char)*p) && *p != '_' && *p != '.') return -1;
    cJSON *b = cJSON_CreateObject(); cJSON_AddStringToObject(b, "entity_id", it->entity);
    const char *svc = NULL;
    bool climate = !strcmp(dom, "climate") || !strcmp(dom, "water_heater");
    if (!strcmp(action, "set")) {
        if (!climate || isnan(v) || v < 5 || v > 30) { cJSON_Delete(b); return -1; }   // sane room temperatures only
        svc = "set_temperature"; cJSON_AddNumberToObject(b, "temperature", roundf(v * 2) / 2);
        if (!strcmp(dom, "climate")) cJSON_AddStringToObject(b, "hvac_mode", "heat");
    } else if (!strcmp(action, "on")) svc = "turn_on";
    else if (!strcmp(action, "off")) svc = "turn_off";
    else if (!strcmp(action, "toggle")) svc = climate ? (it->on ? "turn_off" : "turn_on") : "toggle";
    if (!svc) { cJSON_Delete(b); return -1; }
    int w = snprintf(path, n, "/api/services/%s/%s", dom, svc);
    *body = cJSON_PrintUnformatted(b); cJSON_Delete(b);
    return (w > 0 && (size_t)w < n && *body) ? 0 : -1;
}

int altheon_home_describe(const altheon_home_item_t *it, char *out, size_t n) {
    static const char *const K[] = { "heater", "light", "switch", "media", "Wi-Fi device", "Bluetooth device" };
    if (it->kind == AH_HEATER && !isnan(it->target)) {
        const char *why = it->mode == 'c' ? ", people in the room: comfort" : it->mode == 'e' ? ", room empty: eco" :
                          it->mode == 'a' ? ", nobody home: away" : it->mode == 'm' ? ", set by hand (kept 2 h)" : "";
        int k = snprintf(out, n, "%s (heater): %s, %.1f°C now, set to %.1f°C%s", it->name, it->on ? "heating" : "off",
                         isnan(it->temp) ? it->target : it->temp, it->target, why);
        if (it->people >= 0 && k > 0 && (size_t)k < n) k += snprintf(out + k, n - k, ", %d %s in view", it->people, it->people == 1 ? "person" : "people");
        return k;
    }
    if (it->kind == AH_WIFI || it->kind == AH_BT) return snprintf(out, n, "%s (%s): connected", it->name, K[it->kind]);
    return snprintf(out, n, "%s (%s): %s", it->name, K[it->kind], it->on ? "on" : "off");
}

float altheon_heat_target(const altheon_heat_cfg_t *c, long seen, bool home, long manual, float mt, char *mode) {
    float t; char m;
    if (manual >= 0 && manual < (long)c->hold_min * 60000L && !isnan(mt)) { t = mt; m = 'm'; }
    else if (seen >= 0 && seen < (long)c->empty_min * 60000L)          { t = c->comfort; m = 'c'; }
    else if (home)                                                        { t = c->eco; m = 'e'; }
    else                                                                  { t = c->away; m = 'a'; }
    if (t < 7) t = 7;                      // never below frost protection
    if (t > 30) t = 30;
    if (mode) *mode = m;
    return roundf(t * 2) / 2;
}

// Room names in the 12 languages, so "Living room" matches a camera zone "salotto".
static const char *const ROOMS[][8] = {
    { "living", "salotto", "soggiorno", "salon", "wohnzimmer", "σαλόνι", "sala", "гостин" },
    { "kitchen", "cucina", "cuisine", "cocina", "küche", "κουζίνα", "cozinha", "кухн" },
    { "bed", "camera", "chambre", "dormitorio", "schlafzimmer", "υπνοδωμάτιο", "quarto", "спальн" },
    { "bath", "bagno", "salle de bain", "baño", "bad", "μπάνιο", "banheiro", "ванн" },
    { "office", "studio", "bureau", "oficina", "büro", "γραφείο", "escritório", "кабинет" },
    { "kid", "bambin", "enfant", "niño", "kinder", "παιδ", "criança", "детск" },
};
static int room_of(const char *s) {
    char low[96]; size_t i = 0;
    for (; s && s[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)s[i]);
    low[i] = 0;
    for (int r = 0; r < (int)(sizeof ROOMS / sizeof ROOMS[0]); r++)
        for (int w = 0; w < 8 && ROOMS[r][w]; w++) if (strstr(low, ROOMS[r][w])) return r;
    return -1;
}
bool altheon_heat_zone_match(const altheon_home_item_t *h, const char *zone) {
    if (!h || !zone || !*zone) return false;
    int a = room_of(h->name), b = room_of(zone);
    if (a < 0) a = room_of(h->entity);
    if (a >= 0 && a == b) return true;
    char lz[32], ln[48]; size_t i;
    for (i = 0; zone[i] && i < sizeof lz - 1; i++) lz[i] = (char)tolower((unsigned char)zone[i]);
    lz[i] = 0;
    for (i = 0; h->name[i] && i < sizeof ln - 1; i++) ln[i] = (char)tolower((unsigned char)h->name[i]);
    ln[i] = 0;
    return strstr(ln, lz) || strstr(h->entity, lz);
}

int altheon_home_play_body(const char *entity, const char *url, char *out, size_t n) {
    return altheon_home_play_body_ex(entity, url, true, out, n);
}
int altheon_home_play_body_ex(const char *entity, const char *url, bool announce, char *out, size_t n) {
    if (!entity || strncmp(entity, "media_player.", 13) || !url || strncmp(url, "http", 4) || !out) return -1;
    for (const char *q = entity; *q; q++) if (!isalnum((unsigned char)*q) && *q != '_' && *q != '.') return -1;
    for (const char *q = url; *q; q++) if (*q == '"' || *q == '\\' || (unsigned char)*q < 0x20) return -1;
    int w = snprintf(out, n, "{\"entity_id\":\"%s\",\"media_content_id\":\"%s\",\"media_content_type\":\"music\"%s}", entity, url,
                     announce ? ",\"announce\":true" : "");
    return (w < 0 || (size_t)w >= n) ? -1 : 0;
}

int altheon_home_control_body(const char *entity, const char *action, float v, char *path, size_t pn, char *body, size_t bn) {
    if (!entity || !action || !path || !body) return -1;
    const char *dot = strchr(entity, '.');
    char dom[24];
    if (!dot || dot == entity || (size_t)(dot - entity) >= sizeof dom || strlen(entity) > 80) return -1;
    for (const char *p = entity; *p; p++) if (!isalnum((unsigned char)*p) && *p != '_' && *p != '.') return -1;
    memcpy(dom, entity, (size_t)(dot - entity)); dom[dot - entity] = 0;
    const char *svc = NULL; char extra[64] = "";
    bool has_v = !isnan(v);
    if (!strcmp(dom, "scene") || !strcmp(dom, "script")) { if (!strcmp(action, "activate") || !strcmp(action, "on")) svc = "turn_on"; }
    else if (!strcmp(dom, "cover")) {
        if (!strcmp(action, "open")) svc = "open_cover"; else if (!strcmp(action, "close")) svc = "close_cover";
        else if (!strcmp(action, "stop")) svc = "stop_cover";
        else if (!strcmp(action, "position") && has_v && v >= 0 && v <= 100) { svc = "set_cover_position"; snprintf(extra, sizeof extra, ",\"position\":%d", (int)v); }
    } else if (!strcmp(dom, "media_player")) {
        if (!strcmp(action, "play")) svc = "media_play"; else if (!strcmp(action, "pause")) svc = "media_pause";
        else if (!strcmp(action, "stop")) svc = "media_stop"; else if (!strcmp(action, "next")) svc = "media_next_track";
        else if (!strcmp(action, "previous")) svc = "media_previous_track";
        else if (!strcmp(action, "on")) svc = "turn_on"; else if (!strcmp(action, "off")) svc = "turn_off";
        else if (!strcmp(action, "volume") && has_v && v >= 0 && v <= 100) { svc = "volume_set"; snprintf(extra, sizeof extra, ",\"volume_level\":%.2f", v / 100.0f); }
    } else if (!strcmp(dom, "lock")) {
        if (!strcmp(action, "lock")) svc = "lock";                     // unlock: never by voice
    } else if (!strcmp(dom, "light")) {
        if (!strcmp(action, "on")) svc = "turn_on"; else if (!strcmp(action, "off")) svc = "turn_off"; else if (!strcmp(action, "toggle")) svc = "toggle";
        else if (!strcmp(action, "brightness") && has_v && v >= 0 && v <= 100) { svc = "turn_on"; snprintf(extra, sizeof extra, ",\"brightness_pct\":%d", (int)v); }
        else if (!strcmp(action, "warmth") && has_v && v >= 2000 && v <= 6500) { svc = "turn_on"; snprintf(extra, sizeof extra, ",\"color_temp_kelvin\":%d", (int)v); }
    } else if (!strcmp(dom, "switch") || !strcmp(dom, "fan") || !strcmp(dom, "input_boolean") || !strcmp(dom, "humidifier")) {
        if (!strcmp(action, "on")) svc = "turn_on"; else if (!strcmp(action, "off")) svc = "turn_off"; else if (!strcmp(action, "toggle")) svc = "toggle";
    }
    if (!svc) return -1;
    int a = snprintf(path, pn, "/api/services/%s/%s", dom, svc);
    int b = snprintf(body, bn, "{\"entity_id\":\"%s\"%s}", entity, extra);
    return (a > 0 && (size_t)a < pn && b > 0 && (size_t)b < bn) ? 0 : -1;
}
