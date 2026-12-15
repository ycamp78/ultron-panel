// altheon_config.c — NVS-backed settings with an in-RAM cache.
#include "altheon_config.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "esp_log.h"
#include "nvs.h"
#include "altheon_gemini.h"

#define TAG    "altheon_cfg"
#define NVS_NS "altheon_cfg"

static const char *KEYS[] = { "gemini_key","relay_url","device_token","device_id",
                              "home_name","address","region","home_lang","ha_url","ha_token","setup_pass",
                              "voice_altheon","voice_buddy","voice_bob","voice_faye","voice_maya","voice_cassie",
                              "skin_altheon","skin_buddy","skin_bob","skin_faye","skin_maya","skin_cassie","altheon_style","fx_altheon",
                              "el_key","el_voice","altheon_engine",
                              "el_buddy","el_bob","el_faye","el_maya","el_cassie",
                              "vision_url","vision_token","backdrop","backdrop_cam",
                              "heat_auto","heat_comfort","heat_eco","heat_away",
                              "door_mode","owner_phone","security_phone","voice_out","flirt","growth","stage","projector_voice","tz", NULL };
#define NK 50
static char VAL[NK][192];
static bool HAVE[NK];

// Gemini's built-in voices (altheon_gemini.h). "default" = the character's own.
static bool voice_ok(const char *v) { return !strcmp(v, "default") || altheon_gemini_voice_find(v); }

static int idx(const char *k) { for (int i = 0; KEYS[i]; i++) if (k && !strcmp(KEYS[i], k)) return i; return -1; }

esp_err_t altheon_config_init(void) {
    nvs_handle_t h;
    memset(HAVE, 0, sizeof HAVE);
    if (nvs_open(NVS_NS, NVS_READONLY, &h) == ESP_OK) {               // nothing saved yet = skip
        for (int i = 0; i < NK; i++) {
            size_t len = sizeof VAL[i];
            if (nvs_get_str(h, KEYS[i], VAL[i], &len) == ESP_OK && VAL[i][0]) HAVE[i] = true;
        }
        nvs_close(h);
    }
    // Panels used with OpenAI before: erase that key and its settings, and
    // forget character voices that only OpenAI had.
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        static const char *const OLD[] = { "openai_key","ai_base","ai_model","voice_engine","stt_model" };
        for (int i = 0; i < 5; i++) nvs_erase_key(h, OLD[i]);
        for (int i = 0; i < NK; i++)
            if (HAVE[i] && !strncmp(KEYS[i], "voice_", 6) && strcmp(KEYS[i], "voice_out") && !voice_ok(VAL[i])) { nvs_erase_key(h, KEYS[i]); VAL[i][0] = 0; HAVE[i] = false; }
        nvs_commit(h); nvs_close(h);
    }
    char m[24]; altheon_config_masked("gemini_key", m, sizeof m);
    char e[24]; altheon_config_masked("el_key", e, sizeof e);
    ESP_LOGI(TAG, "settings loaded (Gemini key %s, ElevenLabs key %s, region %s)", m, e, altheon_config_get("region", "EU"));
    return ESP_OK;
}

const char *altheon_config_get(const char *key, const char *fallback) {
    int i = idx(key);
    return (i >= 0 && HAVE[i]) ? VAL[i] : (fallback ? fallback : "");
}

esp_err_t altheon_config_set(const char *key, const char *value) {
    int i = idx(key);
    if (i < 0 || !value) return ESP_ERR_INVALID_ARG;
    if (strlen(value) >= sizeof VAL[i]) return ESP_ERR_INVALID_SIZE;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return ESP_FAIL;
    esp_err_t e = value[0] ? nvs_set_str(h, key, value) : nvs_erase_key(h, key);
    if (e == ESP_OK || e == ESP_ERR_NVS_NOT_FOUND) e = nvs_commit(h);
    nvs_close(h);
    if (e == ESP_OK) { strcpy(VAL[i], value); HAVE[i] = value[0] != 0; }
    return e;
}

static void urldecode(char *s) {
    char *o = s;
    for (char *p = s; *p; p++) {
        if (*p == '+') *o++ = ' ';
        else if (*p == '%' && p[1] && p[2]) { char hx[3] = { p[1], p[2], 0 }; *o++ = (char)strtol(hx, NULL, 16); p += 2; }
        else *o++ = *p;
    }
    *o = '\0';
}

int altheon_config_apply_form(const char *body) {
    if (!body) return 0;
    int saved = 0;
    char *copy = strdup(body);
    if (!copy) return 0;
    for (char *tok = strtok(copy, "&"); tok; tok = strtok(NULL, "&")) {
        char *eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = tok, *v = eq + 1;
        urldecode(k); urldecode(v);
        if (idx(k) < 0) continue;              // ssid/pass are handled by altheon_net
        if (!v[0]) continue;                   // empty field = keep current value
        if (!strcmp(k, "setup_pass") && strlen(v) < 8) continue;
        if (!strcmp(k, "gemini_key")) {                 // pasted on a phone: drop stray spaces
            char *w = v; for (const char *q = v; *q; q++) if (!isspace((unsigned char)*q)) *w++ = *q;
            *w = 0;
            if (strlen(v) < 20) continue;
        }
        if (!strncmp(k, "skin_", 5)) {                // living-avatar skin keys (altheon_avatar.h)
            static const char *const SK[] = { "live","real","sentinel","companion","portrait","lumen","vector","oracle","orb","wireframe","holo", NULL };
            bool ok = false; for (int i = 0; SK[i]; i++) if (!strcmp(SK[i], v)) ok = true;
            if (!ok) continue;
        }
        if (!strcmp(k, "altheon_style") && strcmp(v, "cold") && strcmp(v, "current")) continue;
        if (!strcmp(k, "altheon_engine") && strcmp(v, "designed") && strcmp(v, "gemini")) continue;
        if (!strcmp(k, "el_voice") || (!strncmp(k, "el_", 3) && strcmp(k, "el_key"))) {
            // ElevenLabs voice: "auto" (native voice per language), "gemini", or a voice ID
            if (!strcmp(v, "auto") || (strcmp(k, "el_voice") && !strcmp(v, "gemini"))) { if (altheon_config_set(k, v) == ESP_OK) saved++; continue; }
            size_t L = strlen(v); bool ok = L >= 10 && L <= 40;
            for (const char *q = v; *q && ok; q++) ok = isalnum((unsigned char)*q);
            if (!ok) continue;
        }
        if (!strcmp(k, "el_key") && (strlen(v) < 20 || strchr(v, ' '))) continue;
        if (!strcmp(k, "fx_altheon") && strcmp(v, "on") && strcmp(v, "off")) continue;
        if ((!strcmp(k, "flirt") || !strcmp(k, "growth") || !strcmp(k, "stage")) && strcmp(v, "on") && strcmp(v, "off")) continue;
        if (!strcmp(k, "projector_voice") && strcmp(v, "panel") && strcmp(v, "projector") && strcmp(v, "both")) continue;
        if (!strcmp(k, "backdrop") && strcmp(v, "on") && strcmp(v, "off")) continue;
        if (!strcmp(k, "heat_auto") && strcmp(v, "on") && strcmp(v, "off")) continue;
        if (!strncmp(k, "heat_", 5) && strcmp(k, "heat_auto")) {   // temperatures: 7..30 °C
            char *e; double d = strtod(v, &e);
            if (e == v || *e || d < 7 || d > 30) continue;
        }
        if (!strcmp(k, "vision_url")) {                // http(s)://host[:port], no path, no spaces
            size_t L = strlen(v); while (L && v[L-1] == '/') v[--L] = 0;
            if (strncmp(v, "http://", 7) && strncmp(v, "https://", 8)) continue;
            if (strchr(v, ' ') || strchr(strstr(v, "://") + 3, '/')) continue;
        }
        if (!strcmp(k, "voice_out") && strcmp(v, "panel") && strcmp(v, "bluetooth") && strcmp(v, "everywhere")) continue;
        if (!strcmp(k, "door_mode") && strcmp(v, "auto") && strcmp(v, "greet") && strcmp(v, "guard") && strcmp(v, "off")) continue;
        if (!strcmp(k, "owner_phone") || !strcmp(k, "security_phone")) {
            // a person's number: +, digits (spaces/dashes dropped); at least 6 digits,
            // so short emergency numbers (112, 911...) can't be set as a contact
            char *w = v; int digits = 0; bool ok = true;
            for (const char *q = v; *q; q++) {
                if (isdigit((unsigned char)*q)) { *w++ = *q; digits++; }
                else if (*q == '+' && w == v) *w++ = *q;
                else if (*q != ' ' && *q != '-' && *q != '.' && *q != '(' && *q != ')') ok = false;
            }
            *w = 0;
            if (!ok || digits < 6 || digits > 15) continue;
        }
        if (!strcmp(k, "backdrop_cam")) {
            bool ok = strlen(v) < 24; for (const char *q = v; *q && ok; q++) ok = isalnum((unsigned char)*q) || *q == '_' || *q == '-';
            if (!ok) continue;
        }
        if (!strncmp(k, "voice_", 6) && strcmp(k, "voice_out")) {
            if (!voice_ok(v)) continue;
            if (!strcmp(v, "default")) v[0] = '\0';          // back to the character's own voice
        }
        if (altheon_config_set(k, v) == ESP_OK) saved++;
    }
    free(copy);
    ESP_LOGI(TAG, "setup page saved %d setting(s)", saved);
    return saved;
}

bool altheon_config_ready(void) { return strlen(altheon_config_get("gemini_key", "")) >= 20; }

void altheon_config_masked(const char *key, char *out, int n) {
    const char *v = altheon_config_get(key, "");
    size_t l = strlen(v);
    if (!l) snprintf(out, n, "not set");
    else if (l <= 8) snprintf(out, n, "set");
    else snprintf(out, n, "%.3s…%s", v, v + l - 4);
}
