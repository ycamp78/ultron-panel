// altheon_daily.c — timers, alarms, reminders, lists, routines.
#define _GNU_SOURCE
#include "altheon_daily.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cJSON.h"

int altheon_daily_hhmm(const char *s) {
    if (!s) return -1;
    while (*s == ' ') s++;
    int h = 0, m = 0, nd = 0;
    while (isdigit((unsigned char)*s) && nd < 2) { h = h * 10 + (*s++ - '0'); nd++; }
    if (!nd) return -1;
    if (*s == ':' || *s == '.' || *s == 'h') {
        s++; int md = 0;
        while (isdigit((unsigned char)*s) && md < 2) { m = m * 10 + (*s++ - '0'); md++; }
        if (md != 2 && md != 0) return -1;
    }
    while (*s == ' ') s++;
    if (!strncasecmp(s, "pm", 2) && h < 12) h += 12;
    if (!strncasecmp(s, "am", 2) && h == 12) h = 0;
    return (h > 23 || m > 59) ? -1 : h * 60 + m;
}

uint8_t altheon_daily_days(const char *s) {
    if (!s || !*s) return 0;
    char t[128]; size_t i = 0;
    for (; s[i] && i < sizeof t - 1; i++) t[i] = (char)tolower((unsigned char)s[i]);
    t[i] = 0;
    if (strstr(t, "every day") || strstr(t, "daily") || strstr(t, "ogni giorno") || strstr(t, "tutti i giorni")) return 0x7F;
    if (strstr(t, "weekday") || strstr(t, "feriali") || strstr(t, "lavorativ")) return 0x3E;
    if (strstr(t, "weekend")) return 0x41;
    static const char *const D[7][3] = { {"sun","dom",NULL}, {"mon","lun",NULL}, {"tue","mar",NULL}, {"wed","mer",NULL},
                                         {"thu","gio",NULL}, {"fri","ven",NULL}, {"sat","sab",NULL} };
    uint8_t m = 0;
    for (int d = 0; d < 7; d++) for (int k = 0; D[d][k]; k++) if (strstr(t, D[d][k])) m |= (uint8_t)(1 << d);
    return m;
}

time_t altheon_daily_next(time_t now, int mod, uint8_t days) {
    if (mod < 0) return 0;
    struct tm lt; localtime_r(&now, &lt);
    for (int add = 0; add < 8; add++) {
        struct tm c = lt;
        c.tm_mday += add; c.tm_hour = mod / 60; c.tm_min = mod % 60; c.tm_sec = 0; c.tm_isdst = -1;
        time_t t = mktime(&c);
        struct tm chk; localtime_r(&t, &chk);
        if (t > now && (!days || (days & (1 << chk.tm_wday)))) return t;
    }
    return 0;
}

int altheon_dues_add(altheon_dues_t *d, altheon_due_kind_t kind, time_t at, uint8_t days, const char *label) {
    if (!d || d->n >= ALTHEON_DAILY_ITEMS || at <= 0) return -1;
    altheon_due_t *x = &d->item[d->n++];
    memset(x, 0, sizeof *x);
    x->id = ++d->next_id; x->kind = kind; x->at = at; x->days = days;
    snprintf(x->label, sizeof x->label, "%s", label ? label : "");
    return x->id;
}
altheon_due_t *altheon_dues_get(altheon_dues_t *d, int id) {
    for (int i = 0; d && i < d->n; i++) if (d->item[i].id == id) return &d->item[i];
    return NULL;
}
bool altheon_dues_remove(altheon_dues_t *d, int id) {
    for (int i = 0; d && i < d->n; i++) if (d->item[i].id == id) {
        memmove(&d->item[i], &d->item[i + 1], (size_t)(d->n - i - 1) * sizeof d->item[0]); d->n--; return true;
    }
    return false;
}
int altheon_dues_find(const altheon_dues_t *d, altheon_due_kind_t kind, const char *label) {
    for (int i = 0; d && label && i < d->n; i++)
        if (d->item[i].kind == kind && !strcasecmp(d->item[i].label, label)) return d->item[i].id;
    return 0;
}
int altheon_dues_fire(altheon_dues_t *d, time_t now, int *ids, int max) {
    int k = 0;
    for (int i = 0; d && i < d->n; i++) {
        altheon_due_t *x = &d->item[i];
        if (x->ringing || x->at > now) continue;
        if (k < max) ids[k++] = x->id;
        x->ringing = (x->kind != AD_ROUTINE); x->rings = 0;
        if (x->days) {                                            // repeating: schedule the next one
            struct tm lt; localtime_r(&x->at, &lt);
            x->at = altheon_daily_next(now, lt.tm_hour * 60 + lt.tm_min, x->days);
        }
    }
    return k;
}
int altheon_dues_stop_ringing(altheon_dues_t *d) {
    int n = 0;
    for (int i = d ? d->n - 1 : -1; i >= 0; i--) {
        altheon_due_t *x = &d->item[i];
        if (!x->ringing) continue;
        n++; x->ringing = false;
        if (!x->days) altheon_dues_remove(d, x->id);              // once: done
    }
    return n;
}
bool altheon_dues_snooze(altheon_dues_t *d, time_t now, int minutes) {
    if (minutes <= 0) minutes = 9;
    for (int i = 0; d && i < d->n; i++) {
        altheon_due_t *x = &d->item[i];
        if (!x->ringing) continue;
        x->ringing = false;
        if (x->days) altheon_dues_add(d, x->kind, now + minutes * 60, 0, x->label);   // keep the repeat, add a one-off
        else x->at = now + minutes * 60;
        return true;
    }
    return false;
}
static const char *KIND[] = { "timer", "alarm", "reminder", "routine" };
int altheon_dues_to_json(const altheon_dues_t *d, char *out, size_t n) {
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; d && i < d->n; i++) {
        const altheon_due_t *x = &d->item[i];
        if (x->ringing && !x->days) continue;                    // a ringing one-off isn't kept over a restart
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "k", x->kind); char ts[24]; snprintf(ts, sizeof ts, "%lld", (long long)x->at); cJSON_AddStringToObject(o, "t", ts);   // exact, any JSON lib
        cJSON_AddNumberToObject(o, "d", x->days); cJSON_AddStringToObject(o, "l", x->label);
        cJSON_AddItemToArray(a, o);
    }
    char *s = cJSON_PrintUnformatted(a); cJSON_Delete(a);
    int ok = s && strlen(s) < n; if (ok) strcpy(out, s);
    cJSON_free(s);
    return ok ? 0 : -1;
}
bool altheon_dues_from_json(altheon_dues_t *d, const char *json) {
    memset(d, 0, sizeof *d);
    cJSON *a = json ? cJSON_Parse(json) : NULL, *o;
    if (!a) return false;
    cJSON_ArrayForEach(o, a) {
        cJSON *k = cJSON_GetObjectItem(o, "k"), *dy = cJSON_GetObjectItem(o, "d");
        const char *ts = cJSON_GetStringValue(cJSON_GetObjectItem(o, "t"));
        time_t at = ts ? (time_t)strtoll(ts, NULL, 10) : 0;
        if (cJSON_IsNumber(k) && at > 0 && k->valueint >= 0 && k->valueint <= AD_ROUTINE)
            altheon_dues_add(d, (altheon_due_kind_t)k->valueint, at, cJSON_IsNumber(dy) ? (uint8_t)dy->valueint : 0,
                             cJSON_GetStringValue(cJSON_GetObjectItem(o, "l")));
    }
    cJSON_Delete(a);
    return true;
}
int altheon_dues_describe(const altheon_dues_t *d, time_t now, char *out, size_t n) {
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; d && i < d->n; i++) {
        const altheon_due_t *x = &d->item[i];
        cJSON *o = cJSON_CreateObject(); struct tm lt; char hm[8];
        localtime_r(&x->at, &lt); strftime(hm, sizeof hm, "%H:%M", &lt);
        cJSON_AddNumberToObject(o, "id", x->id); cJSON_AddStringToObject(o, "kind", KIND[x->kind]);
        cJSON_AddStringToObject(o, "label", x->label); cJSON_AddStringToObject(o, "at", hm);
        cJSON_AddNumberToObject(o, "in_min", (double)((x->at - now + 59) / 60));
        if (x->days) cJSON_AddNumberToObject(o, "days_mask", x->days);
        if (x->ringing) cJSON_AddBoolToObject(o, "ringing", 1);
        cJSON_AddItemToArray(a, o);
    }
    char *s = cJSON_PrintUnformatted(a); cJSON_Delete(a);
    int ok = s && strlen(s) < n; if (ok) strcpy(out, s); else if (n) snprintf(out, n, "[]");
    cJSON_free(s);
    return ok ? 0 : -1;
}

// ── Lists ──
static void norm(char *dst, size_t n, const char *s) {
    while (s && *s == ' ') s++;
    snprintf(dst, n, "%s", s ? s : "");
    size_t L = strlen(dst); while (L && (dst[L - 1] == ' ' || dst[L - 1] == '.')) dst[--L] = 0;
}
altheon_list_t *altheon_lists_get(altheon_lists_t *L, const char *name, bool create) {
    char nm[24]; norm(nm, sizeof nm, name && *name ? name : "shopping");
    for (char *p = nm; *p; p++) *p = (char)tolower((unsigned char)*p);
    if (!strcmp(nm, "spesa") || !strcmp(nm, "grocery") || !strcmp(nm, "groceries")) strcpy(nm, "shopping");
    if (!strcmp(nm, "todo") || !strcmp(nm, "to do") || !strcmp(nm, "cose da fare")) strcpy(nm, "to-do");
    for (int i = 0; i < L->n; i++) if (!strcmp(L->list[i].name, nm)) return &L->list[i];
    if (!create || L->n >= ALTHEON_LISTS) return NULL;
    altheon_list_t *l = &L->list[L->n++]; memset(l, 0, sizeof *l);
    snprintf(l->name, sizeof l->name, "%s", nm);
    return l;
}
int altheon_list_add(altheon_list_t *l, const char *item) {
    char it[64]; norm(it, sizeof it, item);
    if (!l || !it[0]) return -1;
    for (int i = 0; i < l->n; i++) if (!strcasecmp(l->item[i], it)) return 0;
    if (l->n >= ALTHEON_LIST_ITEMS) return -1;
    snprintf(l->item[l->n++], sizeof l->item[0], "%s", it);
    return 1;
}
bool altheon_list_remove(altheon_list_t *l, const char *item) {
    char it[64]; norm(it, sizeof it, item);
    if (!l || !it[0]) return false;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < l->n; i++) {
            bool hit = pass == 0 ? !strcasecmp(l->item[i], it) : strcasestr(l->item[i], it) != NULL;
            if (hit) { memmove(l->item[i], l->item[i + 1], (size_t)(l->n - i - 1) * sizeof l->item[0]); l->n--; return true; }
        }
    return false;
}
int altheon_lists_to_json(const altheon_lists_t *L, char *out, size_t n) {
    cJSON *o = cJSON_CreateObject();
    for (int i = 0; i < L->n; i++) {
        cJSON *a = cJSON_AddArrayToObject(o, L->list[i].name);
        for (int k = 0; k < L->list[i].n; k++) cJSON_AddItemToArray(a, cJSON_CreateString(L->list[i].item[k]));
    }
    char *s = cJSON_PrintUnformatted(o); cJSON_Delete(o);
    int ok = s && strlen(s) < n; if (ok) strcpy(out, s);
    cJSON_free(s);
    return ok ? 0 : -1;
}
bool altheon_lists_from_json(altheon_lists_t *L, const char *json) {
    memset(L, 0, sizeof *L);
    cJSON *o = json ? cJSON_Parse(json) : NULL, *a;
    if (!o) return false;
    cJSON_ArrayForEach(a, o) {
        altheon_list_t *l = altheon_lists_get(L, a->string, true);
        cJSON *it; if (l) cJSON_ArrayForEach(it, a) if (cJSON_IsString(it)) altheon_list_add(l, it->valuestring);
    }
    cJSON_Delete(o);
    return true;
}

// ── Routines ──
altheon_routine_t *altheon_routine_find(altheon_routines_t *R, const char *name) {
    char nm[32]; norm(nm, sizeof nm, name);
    for (int i = 0; R && i < R->n; i++) if (!strcasecmp(R->r[i].name, nm)) return &R->r[i];
    return NULL;
}
int altheon_routine_save(altheon_routines_t *R, const char *name, const char *steps) {
    char nm[32]; norm(nm, sizeof nm, name);
    if (!R || !nm[0] || !steps || !*steps) return -1;
    altheon_routine_t *r = altheon_routine_find(R, nm);
    if (!r) { if (R->n >= ALTHEON_ROUTINES) return -1; r = &R->r[R->n++]; }
    snprintf(r->name, sizeof r->name, "%s", nm);
    snprintf(r->steps, sizeof r->steps, "%s", steps);
    return (int)(r - R->r);
}
bool altheon_routine_delete(altheon_routines_t *R, const char *name) {
    altheon_routine_t *r = altheon_routine_find(R, name);
    if (!r) return false;
    int i = (int)(r - R->r);
    memmove(&R->r[i], &R->r[i + 1], (size_t)(R->n - i - 1) * sizeof R->r[0]); R->n--;
    return true;
}
int altheon_routines_to_json(const altheon_routines_t *R, char *out, size_t n) {
    cJSON *o = cJSON_CreateObject();
    for (int i = 0; i < R->n; i++) cJSON_AddStringToObject(o, R->r[i].name, R->r[i].steps);
    char *s = cJSON_PrintUnformatted(o); cJSON_Delete(o);
    int ok = s && strlen(s) < n; if (ok) strcpy(out, s);
    cJSON_free(s);
    return ok ? 0 : -1;
}
bool altheon_routines_from_json(altheon_routines_t *R, const char *json) {
    memset(R, 0, sizeof *R);
    cJSON *o = json ? cJSON_Parse(json) : NULL, *a;
    if (!o) return false;
    cJSON_ArrayForEach(a, o) if (cJSON_IsString(a)) altheon_routine_save(R, a->string, a->valuestring);
    cJSON_Delete(o);
    return true;
}
