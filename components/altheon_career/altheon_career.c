// altheon_career.c — profile store, job search, CV/cover-letter writing rules.
#include "altheon_career.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "esp_log.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"   // verify HTTPS servers (OpenAI, relay, Meta…)
#include "nvs.h"
#include "cJSON.h"

#define TAG    "altheon_career"
#define NVS_NS "altheon_car"

static altheon_career_config_t C;

esp_err_t altheon_career_init(const altheon_career_config_t *cfg) {
    if (!cfg) return ESP_ERR_INVALID_ARG;
    C = *cfg;
    ESP_LOGI(TAG, "career assistant ready (jobs via %s)", C.jobs_url ? C.jobs_url : "none");
    return ESP_OK;
}

// ── profile storage: one blob per person ─────────────────────────────────────
static void nvs_key(const char *pid, char *k) {           // NVS keys max 15 chars
    snprintf(k, 16, "p_%.13s", pid && pid[0] ? pid : "guest");
}

esp_err_t altheon_career_get_profile(const char *pid, altheon_career_profile_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof *out);
    if (pid) strncpy(out->person_id, pid, sizeof out->person_id - 1);
    nvs_handle_t h; char k[16]; nvs_key(pid, k);
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return ESP_ERR_NOT_FOUND;
    size_t len = sizeof *out;
    esp_err_t e = nvs_get_blob(h, k, out, &len);
    nvs_close(h);
    return (e == ESP_OK && len == sizeof *out) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static esp_err_t save_profile(const altheon_career_profile_t *p) {
    nvs_handle_t h; char k[16]; nvs_key(p->person_id, k);
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return ESP_FAIL;
    esp_err_t e = nvs_set_blob(h, k, p, sizeof *p);
    if (e == ESP_OK) e = nvs_commit(h);
    nvs_close(h);
    return e;
}

#define COPY_FIELD(js, key, dst) do { \
    const char *v_ = cJSON_GetStringValue(cJSON_GetObjectItem(js, key)); \
    if (v_) { strncpy(dst, v_, sizeof(dst) - 1); dst[sizeof(dst) - 1] = '\0'; } } while (0)

esp_err_t altheon_career_update_profile(const char *pid, const char *json_fields) {
    if (!pid || !pid[0] || !json_fields) return ESP_ERR_INVALID_ARG;
    altheon_career_profile_t p;
    altheon_career_get_profile(pid, &p);                    // start from what we have
    strncpy(p.person_id, pid, sizeof p.person_id - 1);
    cJSON *j = cJSON_Parse(json_fields);
    if (!j) return ESP_ERR_INVALID_ARG;
    COPY_FIELD(j, "name", p.name);
    COPY_FIELD(j, "title", p.title);
    COPY_FIELD(j, "skills", p.skills);
    COPY_FIELD(j, "experience", p.experience);
    COPY_FIELD(j, "education", p.education);
    COPY_FIELD(j, "languages", p.languages);
    COPY_FIELD(j, "location", p.location);
    COPY_FIELD(j, "target_role", p.target_role);
    COPY_FIELD(j, "contact", p.contact);
    cJSON *y = cJSON_GetObjectItem(j, "years");
    if (y && cJSON_IsNumber(y)) p.years = y->valueint < 0 ? 0 : (y->valueint > 60 ? 60 : y->valueint);
    cJSON_Delete(j);
    ESP_LOGI(TAG, "profile updated for %s", pid);
    return save_profile(&p);
}

esp_err_t altheon_career_forget(const char *pid) {
    nvs_handle_t h; char k[16]; nvs_key(pid, k);
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return ESP_FAIL;
    nvs_erase_key(h, k); nvs_commit(h); nvs_close(h);
    ESP_LOGI(TAG, "career data deleted for %s", pid ? pid : "?");
    return ESP_OK;
}

// JSON-escape into dst (quotes, backslashes, control chars). Returns bytes written.
static size_t jesc(char *dst, size_t n, const char *s) {
    size_t o = 0;
    for (; s && *s && o + 7 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { dst[o++] = '\\'; dst[o++] = (char)c; }
        else if (c == '\n') { dst[o++] = '\\'; dst[o++] = 'n'; }
        else if (c < 0x20) { o += (size_t)snprintf(dst + o, n - o, "\\u%04x", c); }
        else dst[o++] = (char)c;
    }
    dst[o] = '\0';
    return o;
}

int altheon_career_profile_json(const char *pid, char *out, size_t n) {
    if (!out || n < 16) return -1;
    altheon_career_profile_t p;
    if (altheon_career_get_profile(pid, &p) != ESP_OK) { snprintf(out, n, "{\"profile\":null}"); return 0; }
    static char e[10][520];
    const char *f[10] = { p.name, p.title, p.skills, p.experience, p.education,
                          p.languages, p.location, p.target_role, p.contact, "" };
    for (int i = 0; i < 9; i++) jesc(e[i], sizeof e[i], f[i]);
    int w = snprintf(out, n,
        "{\"name\":\"%s\",\"title\":\"%s\",\"years\":%d,\"skills\":\"%s\",\"experience\":\"%s\","
        "\"education\":\"%s\",\"languages\":\"%s\",\"location\":\"%s\",\"target_role\":\"%s\",\"contact\":\"%s\"}",
        e[0], e[1], p.years, e[2], e[3], e[4], e[5], e[6], e[7], e[8]);
    if (w < 0 || (size_t)w >= n) {
        // Too long for the caller's buffer: send the essentials, shrinking the
        // RAW text (never the escaped form) so the JSON always stays valid.
        for (int k = 160; k >= 0; k = (k > 8 ? k / 2 : k - 4)) {
            char t[3][176];
            const char *src[3] = { p.name, p.title, p.skills };
            for (int i = 0; i < 3; i++) {
                size_t m = strnlen(src[i], (size_t)k);
                while (m > 0 && ((unsigned char)src[i][m] & 0xC0) == 0x80) m--;  // UTF-8 boundary
                char raw[176]; memcpy(raw, src[i], m); raw[m] = '\0';
                jesc(t[i], sizeof t[i], raw);
            }
            w = snprintf(out, n, "{\"name\":\"%s\",\"title\":\"%s\",\"years\":%d,\"skills\":\"%s\",\"truncated\":true}",
                         t[0], t[1], p.years, t[2]);
            if (w > 0 && (size_t)w < n) return w;
            if (k <= 0) break;
        }
        w = snprintf(out, n, "{\"truncated\":true}");
    }
    return w;
}

// ── job search ───────────────────────────────────────────────────────────────
static size_t urlenc(char *dst, size_t n, const char *s) {
    static const char *hex = "0123456789ABCDEF";
    size_t o = 0;
    for (; s && *s && o + 4 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') dst[o++] = (char)c;
        else { dst[o++] = '%'; dst[o++] = hex[c >> 4]; dst[o++] = hex[c & 15]; }
    }
    dst[o] = '\0';
    return o;
}

int altheon_career_build_query(const char *base, const char *what, const char *where,
                              const char *lang, char *out, size_t n) {
    if (!base || !out) return -1;
    char w1[192], w2[128], w3[16];
    urlenc(w1, sizeof w1, what ? what : "");
    urlenc(w2, sizeof w2, where ? where : "");
    urlenc(w3, sizeof w3, lang ? lang : "en");
    int r = snprintf(out, n, "%s?what=%s&where=%s&lang=%s", base, w1, w2, w3);
    return (r < 0 || (size_t)r >= n) ? -1 : r;
}

#define COPY_JOB(js, key, dst) do { \
    const char *v_ = cJSON_GetStringValue(cJSON_GetObjectItem(js, key)); \
    snprintf(dst, sizeof(dst), "%s", v_ ? v_ : ""); } while (0)

int altheon_career_parse_jobs(const char *json, altheon_job_t *jobs, int max) {
    if (!json || !jobs || max <= 0) return 0;
    cJSON *root = cJSON_Parse(json);
    cJSON *arr = root ? cJSON_GetObjectItem(root, "results") : NULL;
    int n = 0;
    if (arr && cJSON_IsArray(arr)) {
        int total = cJSON_GetArraySize(arr);
        for (int i = 0; i < total && n < max; i++) {
            cJSON *it = cJSON_GetArrayItem(arr, i);
            if (!it || !cJSON_GetStringValue(cJSON_GetObjectItem(it, "title"))) continue;
            altheon_job_t *j = &jobs[n++];
            COPY_JOB(it, "title", j->title);
            COPY_JOB(it, "company", j->company);
            COPY_JOB(it, "location", j->location);
            COPY_JOB(it, "salary", j->salary);
            COPY_JOB(it, "url", j->url);
        }
    }
    cJSON_Delete(root);
    return n;
}

int altheon_career_find_jobs(const char *what, const char *where, const char *lang,
                            altheon_job_t *jobs, int max) {
    if (!C.jobs_url) return -1;
    char url[512];
    if (altheon_career_build_query(C.jobs_url, what, where, lang, url, sizeof url) < 0) return -1;
    esp_http_client_config_t hc = { .crt_bundle_attach = esp_crt_bundle_attach, .url = url, .method = HTTP_METHOD_GET, .timeout_ms = 15000 };
    esp_http_client_handle_t h = esp_http_client_init(&hc);
    if (!h) return -1;
    char auth[160]; snprintf(auth, sizeof auth, "Bearer %s", C.token ? C.token : "");
    esp_http_client_set_header(h, "Authorization", auth);
    int n = -1;
    if (esp_http_client_open(h, 0) == ESP_OK) {
        esp_http_client_fetch_headers(h);
        const int MAX = 12288;
        char *buf = malloc(MAX);
        if (buf) {
            int r = esp_http_client_read_response(h, buf, MAX - 1);
            if (r > 0 && esp_http_client_get_status_code(h) == 200) {
                buf[r] = '\0';
                n = altheon_career_parse_jobs(buf, jobs, max);
            }
            free(buf);
        }
    }
    esp_http_client_cleanup(h);
    ESP_LOGI(TAG, "find_jobs '%s' in '%s' -> %d", what ? what : "", where ? where : "", n);
    return n;
}

// ── writing rules handed to the LLM with the profile ─────────────────────────
static const char RULES_CV[] =
    "Write a CV for the user from the saved profile ONLY. Never invent employers, dates, "
    "degrees, certifications or skills; if something important is missing, ask the user "
    "instead of guessing. Write it in the language the user is speaking, using that "
    "country's usual CV conventions (e.g. Europass-style headings in the EU). Sections: "
    "contact, short profile (3 lines), experience (newest first, achievements with numbers "
    "the user gave), skills, education, languages. If a target job is given, order and word "
    "the content to match it honestly. Keep it to one or two pages. Then call "
    "send_career_document so it reaches the user's own phone/email; read only a 2-sentence "
    "summary aloud.";

static const char RULES_LETTER[] =
    "Write a cover letter for the job the user chose, from the saved profile ONLY: never "
    "claim experience or skills the user did not state. Language: the one the user is "
    "speaking (or the job ad's language if the user asks). 250-350 words: why this role and "
    "company, two or three concrete matches between the ad and the user's real experience, "
    "a polite close. Address the hiring manager by name only if the ad gives it. Then call "
    "send_career_document. Never send it to the employer or apply for the user: the user "
    "reviews it and sends it themselves.";

const char *altheon_career_writing_rules(const char *kind) {
    return (kind && !strcmp(kind, "cover_letter")) ? RULES_LETTER : RULES_CV;
}
