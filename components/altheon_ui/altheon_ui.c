// altheon_ui.c — LVGL screens for Altheon (LVGL v8 API).
#include "altheon_ui.h"
#include "altheon_bsp.h"

#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "lvgl.h"
#include "altheon_emergency.h"  // for the Cancel button
#include "altheon_avatar.h"     // living avatars

#define TAG "altheon_ui"
void altheon_ui_wifi_tick(void);   // altheon_ui_wifi.c

// --- command queue (producers on any task; applied on LVGL task) -------------
typedef enum { CMD_STATUS, CMD_SKIN, CMD_NAME, CMD_MSG, CMD_EMERGENCY,
               CMD_PAIRING, CMD_NET, CMD_AVATAR, CMD_BACKDROP, CMD_DEVICES } cmd_op_t;
typedef struct {
    cmd_op_t op;
    int      i;          // status / seconds
    char     s[96];      // skin / name / message / phase / net status / code
    char     s2[96];     // secondary (pairing relay url)
} ui_cmd_t;
static uint8_t *s_bd_jpg; static size_t s_bd_len;   // handed over with atomic exchanges
// Devices strip
static altheon_home_item_t s_dev_new[ALTHEON_HOME_MAX], s_dev[ALTHEON_HOME_MAX];
static int s_dev_new_n, s_dev_n; static volatile int s_dev_pending;
static lv_obj_t *s_dev_row;
static void (*s_dev_cb)(const char *, const char *, float, void *); static void *s_dev_ctx;

static QueueHandle_t s_q;

// --- widgets -----------------------------------------------------------------
static lv_obj_t *s_main;
static lv_obj_t *s_avatar;     // tap target: plain orb, or the living avatar inside it
static bool      s_has_avatar; // avatars partition found
static lv_obj_t *s_name_lbl;
static lv_obj_t *s_status_lbl;
static lv_obj_t *s_msg_lbl;

static lv_obj_t *s_emg;        // emergency overlay (hidden by default)
static lv_obj_t *s_emg_title;
static lv_obj_t *s_emg_arc;
static lv_obj_t *s_emg_secs;
static lv_obj_t *s_emg_cancel;

static lv_obj_t *s_net_lbl;    // small connectivity line
static lv_obj_t *s_pair;       // pairing overlay (hidden by default)
static lv_obj_t *s_pair_relay;
static lv_obj_t *s_pair_code;

// skin -> accent color
static lv_color_t skin_color(const char *skin) {
    if (!skin) return lv_color_hex(0x3AA0FF);
    if (strstr(skin, "amber"))   return lv_color_hex(0xFFB300); // yellow override
    if (strstr(skin, "cyan") || strstr(skin, "buddy")) return lv_color_hex(0x00E5C0);
    if (strstr(skin, "red"))     return lv_color_hex(0xFF3B30);
    return lv_color_hex(0x3AA0FF); // sentinel blue
}

static void cancel_cb(lv_event_t *e) {
    (void)e;
    ESP_LOGW(TAG, "emergency CANCEL pressed");
    altheon_emergency_cancel();   // thread-safe (posts to emergency queue)
}

// --- apply (runs on LVGL task) ----------------------------------------------
static void apply_status(int s) {
    const char *t = s == ALTHEON_UI_LISTENING ? "Listening"
                  : s == ALTHEON_UI_THINKING  ? "Thinking..."
                  : s == ALTHEON_UI_SPEAKING  ? "Speaking"
                  : "";
    lv_label_set_text(s_status_lbl, t);
}
static void apply_skin(const char *skin) {
    lv_color_t c = skin_color(skin);
    lv_obj_set_style_bg_color(s_avatar, c, 0);
    lv_obj_set_style_shadow_color(s_avatar, c, 0);
    lv_obj_set_style_text_color(s_name_lbl, c, 0);
    lv_obj_set_style_arc_color(s_emg_arc, c, LV_PART_INDICATOR);
}
static void apply_emergency(const char *phase, int secs) {
    bool active = phase && strcmp(phase, "idle") != 0 && *phase;
    if (!active) { lv_obj_add_flag(s_emg, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_clear_flag(s_emg, LV_OBJ_FLAG_HIDDEN);

    char title[48];
    if (strcmp(phase, "verify") == 0)       snprintf(title, sizeof(title), "Are you OK?");
    else if (strcmp(phase, "countdown") == 0) snprintf(title, sizeof(title), "Calling for help");
    else if (strcmp(phase, "escalating") == 0) snprintf(title, sizeof(title), "Contacting help...");
    else snprintf(title, sizeof(title), "Alert");
    lv_label_set_text(s_emg_title, title);

    if (secs > 0) {
        char b[12]; snprintf(b, sizeof(b), "%d", secs);
        lv_label_set_text(s_emg_secs, b);
        lv_arc_set_value(s_emg_arc, secs);
        lv_obj_clear_flag(s_emg_arc, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(s_emg_secs, "");
        lv_obj_add_flag(s_emg_arc, LV_OBJ_FLAG_HIDDEN);
    }
    // Hide the cancel button once we're actually dialing.
    if (strcmp(phase, "escalating") == 0)
        lv_obj_add_flag(s_emg_cancel, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_clear_flag(s_emg_cancel, LV_OBJ_FLAG_HIDDEN);
}

static void apply_pairing(const char *relay, const char *code) {
    if (!code || !code[0]) { lv_obj_add_flag(s_pair, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_clear_flag(s_pair, LV_OBJ_FLAG_HIDDEN);
    char relayline[128];
    snprintf(relayline, sizeof(relayline), "On your phone, open Altheon Bridge\n%s", relay ? relay : "");
    lv_label_set_text(s_pair_relay, relayline);
    lv_label_set_text(s_pair_code, code);
}

static void dev_tap(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= s_dev_n || !s_dev_cb || !s_dev[i].controllable) return;
    s_dev_cb(s_dev[i].entity, "toggle", NAN, s_dev_ctx);
}
static void dev_temp(lv_event_t *e) {
    int code = (int)(intptr_t)lv_event_get_user_data(e), i = code >> 1;
    if (i < 0 || i >= s_dev_n || !s_dev_cb || isnan(s_dev[i].target)) return;
    float t = s_dev[i].target + ((code & 1) ? 0.5f : -0.5f);
    if (t < 5 || t > 30) return;
    s_dev[i].target = t;                                   // show it at once; the next refresh confirms
    s_dev_cb(s_dev[i].entity, "set", t, s_dev_ctx);
}
static void build_devices(void) {
    if (!s_dev_row) {
        s_dev_row = lv_obj_create(s_main);
        lv_obj_set_size(s_dev_row, 464, 102);
        lv_obj_align(s_dev_row, LV_ALIGN_TOP_MID, 0, 314);
        lv_obj_set_flex_flow(s_dev_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_all(s_dev_row, 2, 0); lv_obj_set_style_pad_column(s_dev_row, 8, 0);
        lv_obj_set_style_bg_opa(s_dev_row, LV_OPA_TRANSP, 0); lv_obj_set_style_border_width(s_dev_row, 0, 0);
        lv_obj_set_scroll_dir(s_dev_row, LV_DIR_HOR);
        lv_obj_set_scrollbar_mode(s_dev_row, LV_SCROLLBAR_MODE_OFF);
        lv_obj_move_background(s_dev_row); lv_obj_move_foreground(s_emg); lv_obj_move_foreground(s_pair);
    }
    lv_obj_clean(s_dev_row);
    if (!s_dev_n) { lv_obj_add_flag(s_dev_row, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_clear_flag(s_dev_row, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < s_dev_n; i++) {
        const altheon_home_item_t *d = &s_dev[i];
        bool heat = d->kind == AH_HEATER;
        lv_obj_t *t = lv_obj_create(s_dev_row);
        lv_obj_set_size(t, heat ? 136 : 104, 96);
        lv_obj_clear_flag(t, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(t, 14, 0); lv_obj_set_style_pad_all(t, 6, 0); lv_obj_set_style_border_width(t, 0, 0);
        lv_obj_set_style_bg_color(t, d->on ? (heat ? lv_color_hex(0x5A2A12) : lv_color_hex(0x1C2C44)) : lv_color_hex(0x161A22), 0);
        lv_obj_set_style_bg_opa(t, LV_OPA_80, 0);
        lv_obj_add_event_cb(t, dev_tap, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        const char *sym = d->kind == AH_HEATER ? LV_SYMBOL_CHARGE : d->kind == AH_LIGHT ? LV_SYMBOL_EYE_OPEN :
                          d->kind == AH_SWITCH ? LV_SYMBOL_POWER : d->kind == AH_MEDIA ? LV_SYMBOL_AUDIO :
                          d->kind == AH_BT ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_WIFI;
        lv_obj_t *n = lv_label_create(t);
        char line[48]; snprintf(line, sizeof line, "%s %s", sym, d->name);
        lv_label_set_text(n, line); lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
        lv_obj_set_width(n, heat ? 116 : 92); lv_obj_align(n, LV_ALIGN_TOP_LEFT, 0, 0);
        lv_obj_set_style_text_color(n, lv_color_hex(0xE6EAF0), 0);
        lv_obj_t *v = lv_label_create(t);
        if (heat && !isnan(d->target)) snprintf(line, sizeof line, "%.1f° > %.1f°", isnan(d->temp) ? d->target : d->temp, d->target);
        else snprintf(line, sizeof line, "%s", (d->kind == AH_WIFI || d->kind == AH_BT) ? "connected" : d->on ? (heat ? "heating" : "on") : "off");
        lv_label_set_text(v, line); lv_obj_align(v, LV_ALIGN_TOP_LEFT, 0, 22);
        lv_obj_set_style_text_color(v, lv_color_hex(heat && d->on ? 0xFFB27A : 0x8A94A6), 0);
        if (heat && (d->people >= 0 || d->mode)) {              // why this temperature
            lv_obj_t *m = lv_label_create(t);
            char who[24] = "";
            if (d->people > 0) snprintf(who, sizeof who, "%d %s", d->people, d->people == 1 ? "person" : "people");
            else if (d->people == 0) snprintf(who, sizeof who, "empty");
            snprintf(line, sizeof line, "%s%s%s", who, who[0] && d->mode ? " - " : "",
                     d->mode == 'c' ? "comfort" : d->mode == 'e' ? "eco" : d->mode == 'a' ? "away" : d->mode == 'm' ? "manual" : "");
            lv_label_set_text(m, line); lv_obj_align(m, LV_ALIGN_TOP_LEFT, 0, 40);
            lv_obj_set_style_text_color(m, lv_color_hex(d->people > 0 ? 0x7FD6A0 : 0x8A94A6), 0);
        }
        if (heat && !isnan(d->target)) {
            for (int k = 0; k < 2; k++) {
                lv_obj_t *b = lv_btn_create(t); lv_obj_set_size(b, 50, 26);
                lv_obj_align(b, k ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_BOTTOM_LEFT, 0, 0);
                lv_obj_set_style_radius(b, 10, 0); lv_obj_set_style_bg_color(b, lv_color_hex(0x2A3140), 0);
                lv_obj_add_event_cb(b, dev_temp, LV_EVENT_CLICKED, (void *)(intptr_t)(i * 2 + k));
                lv_obj_t *bl = lv_label_create(b); lv_label_set_text(bl, k ? LV_SYMBOL_PLUS : LV_SYMBOL_MINUS); lv_obj_center(bl);
            }
        }
    }
}

static void apply(const ui_cmd_t *c) {
    switch (c->op) {
        case CMD_STATUS:    apply_status(c->i); break;
        case CMD_SKIN:      apply_skin(c->s); break;
        case CMD_AVATAR:    if (s_has_avatar) altheon_avatar_load(c->s, c->s2); break;
        case CMD_DEVICES:
            if (__atomic_load_n(&s_dev_pending, __ATOMIC_ACQUIRE)) {
                memcpy(s_dev, s_dev_new, sizeof s_dev); s_dev_n = s_dev_new_n;
                __atomic_store_n(&s_dev_pending, 0, __ATOMIC_RELEASE);   // copied: the next list may come in
                build_devices();
            } break;
        case CMD_BACKDROP: {
            uint8_t *j; size_t n;
            n = __atomic_load_n(&s_bd_len, __ATOMIC_ACQUIRE); j = __atomic_exchange_n(&s_bd_jpg, (uint8_t *)NULL, __ATOMIC_ACQ_REL);
            if (s_has_avatar) altheon_avatar_set_backdrop(c->i ? j : NULL, n, (480 - ALTHEON_AVATAR_SIZE) / 2, 20);
            free(j);
        } break;
        case CMD_NAME:      lv_label_set_text(s_name_lbl, c->s); break;
        case CMD_MSG:       lv_label_set_text(s_msg_lbl, c->s); break;
        case CMD_EMERGENCY: apply_emergency(c->s, c->i); break;
        case CMD_PAIRING:   apply_pairing(c->s2, c->s); break;
        case CMD_NET:       lv_label_set_text_fmt(s_net_lbl, LV_SYMBOL_WIFI "  %s", c->s); break;
    }
}

static void (*s_talk_cb)(void *ctx); static void *s_talk_ctx;
void altheon_ui_set_talk_cb(void (*cb)(void *ctx), void *ctx) { s_talk_cb = cb; s_talk_ctx = ctx; }
static void talk_cb(lv_event_t *e) { (void)e; if (s_talk_cb) s_talk_cb(s_talk_ctx); }
static void (*s_setup_cb)(void *ctx); static void *s_setup_ctx;
void altheon_ui_set_setup_cb(void (*cb)(void *ctx), void *ctx) { s_setup_cb = cb; s_setup_ctx = ctx; }
static void setup_cb(lv_event_t *e) { (void)e; if (s_setup_cb) s_setup_cb(s_setup_ctx); }

// --- build -------------------------------------------------------------------
// Runs inside the LVGL task (lock already held): apply queued UI commands.
static void net_tap(lv_event_t *e) { (void)e; altheon_ui_wifi_show(); }
static void ui_timer_cb(lv_timer_t *t) { (void)t; altheon_ui_tick(); altheon_ui_wifi_tick(); altheon_avatar_tick(lv_tick_get()); }

esp_err_t altheon_ui_init(void) {
    s_q = xQueueCreate(16, sizeof(ui_cmd_t));
    if (!s_q) return ESP_ERR_NO_MEM;
    if (!altheon_bsp_lock(2000)) return ESP_ERR_TIMEOUT;   // LVGL task is already running

    s_main = lv_scr_act();
    lv_obj_set_style_bg_color(s_main, lv_color_hex(0x0A0E14), 0);

    // avatar blob
    s_avatar = lv_obj_create(s_main);
    lv_obj_set_size(s_avatar, ALTHEON_AVATAR_SIZE, ALTHEON_AVATAR_SIZE);
    lv_obj_align(s_avatar, LV_ALIGN_TOP_MID, 0, 20);
    lv_obj_add_flag(s_avatar, LV_OBJ_FLAG_CLICKABLE);          // tap the orb to talk
    lv_obj_add_event_cb(s_avatar, talk_cb, LV_EVENT_SHORT_CLICKED, NULL);   // tap: talk
    lv_obj_add_event_cb(s_avatar, setup_cb, LV_EVENT_LONG_PRESSED, NULL);   // hold: setup page
    lv_obj_set_style_radius(s_avatar, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_avatar, skin_color("sentinel_blue"), 0);
    lv_obj_clear_flag(s_avatar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_all(s_avatar, 0, 0);
    lv_obj_set_style_border_width(s_avatar, 0, 0);
    lv_obj_set_style_clip_corner(s_avatar, true, 0);            // round face
    s_has_avatar = altheon_avatar_create(s_avatar);
    if (s_has_avatar) {
        lv_obj_set_style_shadow_width(s_avatar, 40, 0);         // soft glow in the character's colour
        lv_obj_set_style_shadow_opa(s_avatar, LV_OPA_50, 0);
        altheon_avatar_load("sentinel", "altheon");
    }

    s_name_lbl = lv_label_create(s_main);
    lv_label_set_text(s_name_lbl, "Altheon");
    lv_obj_align(s_name_lbl, LV_ALIGN_TOP_MID, 0, 270);
    lv_obj_set_style_text_color(s_name_lbl, skin_color("sentinel_blue"), 0);

    s_status_lbl = lv_label_create(s_main);
    lv_label_set_text(s_status_lbl, "");
    lv_obj_align(s_status_lbl, LV_ALIGN_TOP_MID, 0, 296);
    lv_obj_set_style_text_color(s_status_lbl, lv_color_hex(0x8A94A6), 0);

    s_msg_lbl = lv_label_create(s_main);
    lv_label_set_long_mode(s_msg_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_msg_lbl, 420);
    lv_obj_align(s_msg_lbl, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_obj_set_style_text_color(s_msg_lbl, lv_color_hex(0xE6EAF0), 0);
    lv_label_set_text(s_msg_lbl, "");

    // emergency overlay (hidden)
    s_emg = lv_obj_create(s_main);
    lv_obj_set_size(s_emg, 480, 480);
    lv_obj_center(s_emg);
    lv_obj_set_style_bg_color(s_emg, lv_color_hex(0x2A0000), 0);
    lv_obj_clear_flag(s_emg, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_emg, LV_OBJ_FLAG_HIDDEN);

    s_emg_title = lv_label_create(s_emg);
    lv_label_set_text(s_emg_title, "Alert");
    lv_obj_align(s_emg_title, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_set_style_text_color(s_emg_title, lv_color_hex(0xFFFFFF), 0);

    s_emg_arc = lv_arc_create(s_emg);
    lv_obj_set_size(s_emg_arc, 200, 200);
    lv_obj_align(s_emg_arc, LV_ALIGN_CENTER, 0, -10);
    lv_arc_set_range(s_emg_arc, 0, 30);
    lv_arc_set_rotation(s_emg_arc, 270);
    lv_arc_set_bg_angles(s_emg_arc, 0, 360);
    lv_obj_remove_style(s_emg_arc, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(s_emg_arc, LV_OBJ_FLAG_CLICKABLE);

    s_emg_secs = lv_label_create(s_emg);
    lv_label_set_text(s_emg_secs, "");
    lv_obj_align(s_emg_secs, LV_ALIGN_CENTER, 0, -10);
    lv_obj_set_style_text_color(s_emg_secs, lv_color_hex(0xFFFFFF), 0);

    s_emg_cancel = lv_btn_create(s_emg);
    lv_obj_set_size(s_emg_cancel, 240, 90);
    lv_obj_align(s_emg_cancel, LV_ALIGN_BOTTOM_MID, 0, -40);
    lv_obj_set_style_bg_color(s_emg_cancel, lv_color_hex(0x1E7A34), 0);
    lv_obj_add_event_cb(s_emg_cancel, cancel_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cl = lv_label_create(s_emg_cancel);
    lv_label_set_text(cl, "I'm OK — Cancel");
    lv_obj_center(cl);

    // connectivity line (bottom)
    s_net_lbl = lv_label_create(s_main);
    lv_label_set_text(s_net_lbl, LV_SYMBOL_WIFI "  Wi-Fi");
    lv_obj_add_flag(s_net_lbl, LV_OBJ_FLAG_CLICKABLE);          // tap: choose a network
    lv_obj_set_ext_click_area(s_net_lbl, 24);
    lv_obj_add_event_cb(s_net_lbl, net_tap, LV_EVENT_CLICKED, NULL);
    lv_obj_align(s_net_lbl, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_set_style_text_color(s_net_lbl, lv_color_hex(0x6A7486), 0);

    // pairing overlay (hidden)
    s_pair = lv_obj_create(s_main);
    lv_obj_set_size(s_pair, 480, 480);
    lv_obj_center(s_pair);
    lv_obj_set_style_bg_color(s_pair, lv_color_hex(0x0A0E14), 0);
    lv_obj_clear_flag(s_pair, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(s_pair, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *pt = lv_label_create(s_pair);
    lv_label_set_text(pt, "Pair your phone");
    lv_obj_align(pt, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_set_style_text_color(pt, lv_color_hex(0xE6EAF0), 0);
    s_pair_relay = lv_label_create(s_pair);
    lv_label_set_long_mode(s_pair_relay, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_pair_relay, 420);
    lv_obj_set_style_text_align(s_pair_relay, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_pair_relay, LV_ALIGN_TOP_MID, 0, 90);
    lv_obj_set_style_text_color(s_pair_relay, lv_color_hex(0x8A94A6), 0);
    lv_label_set_text(s_pair_relay, "");
    s_pair_code = lv_label_create(s_pair);
    lv_label_set_text(s_pair_code, "----");
    lv_obj_center(s_pair_code);
    lv_obj_set_style_text_color(s_pair_code, lv_color_hex(0x3AA0FF), 0);
    lv_obj_set_style_text_letter_space(s_pair_code, 8, 0);

    lv_timer_create(ui_timer_cb, 30, NULL);              // drain the command queue every 30 ms
    altheon_bsp_unlock();
    ESP_LOGI(TAG, "UI built");
    return ESP_OK;
}

void altheon_ui_tick(void) {
    if (!s_q) return;
    ui_cmd_t c;
    while (xQueueReceive(s_q, &c, 0) == pdTRUE) apply(&c);
}

// --- producers (thread-safe) -------------------------------------------------
static void post(cmd_op_t op, int i, const char *s) {
    if (!s_q) return;
    ui_cmd_t c = { .op = op, .i = i };
    if (s) { strncpy(c.s, s, sizeof(c.s)-1); c.s[sizeof(c.s)-1] = '\0'; }
    xQueueSend(s_q, &c, 0);
}
void altheon_ui_set_status(altheon_ui_status_t s) { post(CMD_STATUS, s, NULL); }
void altheon_ui_set_skin(const char *skin_key)   { post(CMD_SKIN, 0, skin_key); }
void altheon_ui_set_device_cb(void (*cb)(const char *, const char *, float, void *), void *ctx) { s_dev_cb = cb; s_dev_ctx = ctx; }
void altheon_ui_set_devices(const altheon_home_item_t *items, int count) {
    if (count > ALTHEON_HOME_MAX) count = ALTHEON_HOME_MAX;
    if (count < 0) count = 0;
    if (__atomic_load_n(&s_dev_pending, __ATOMIC_ACQUIRE)) return;    // last list not shown yet: skip this one
    if (count) memcpy(s_dev_new, items, sizeof(altheon_home_item_t) * count);
    s_dev_new_n = count;
    __atomic_store_n(&s_dev_pending, 1, __ATOMIC_RELEASE);
    ui_cmd_t c = { .op = CMD_DEVICES };
    if (s_q) xQueueSend(s_q, &c, 0);
}
// Takes ownership of jpg (heap). NULL = plain background.
void altheon_ui_set_backdrop(uint8_t *jpg, size_t len) {
    __atomic_store_n(&s_bd_len, len, __ATOMIC_RELEASE);
    uint8_t *old = __atomic_exchange_n(&s_bd_jpg, jpg, __ATOMIC_ACQ_REL);
    free(old);
    ui_cmd_t c = { .op = CMD_BACKDROP, .i = jpg != NULL };
    if (s_q) xQueueSend(s_q, &c, 0);
}
void altheon_ui_set_avatar(const char *skin, const char *character) {
    ui_cmd_t c = { .op = CMD_AVATAR };
    snprintf(c.s, sizeof c.s, "%s", skin ? skin : "");
    snprintf(c.s2, sizeof c.s2, "%s", character ? character : "");
    if (s_q) xQueueSend(s_q, &c, 0);
}
void altheon_ui_set_mouth_level(float level) { altheon_avatar_set_level(level); }
void altheon_ui_set_persona_name(const char *n)  { post(CMD_NAME, 0, n); }
void altheon_ui_show_message(const char *text)   { post(CMD_MSG, 0, text); }
void altheon_ui_set_language(const char *lang_name, bool rtl) {
    char m[48]; snprintf(m, sizeof m, "Language: %s%s", lang_name ? lang_name : "?", rtl ? " (RTL)" : "");
    post(CMD_MSG, 0, m);
}
void altheon_ui_emergency(const char *phase, int secs) { post(CMD_EMERGENCY, secs, phase); }
void altheon_ui_set_net(const char *status)      { post(CMD_NET, 0, status); }
void altheon_ui_show_pairing(const char *relay_url, const char *code) {
    if (!s_q) return;
    ui_cmd_t c = { .op = CMD_PAIRING, .i = 0 };
    if (code) { strncpy(c.s, code, sizeof(c.s)-1); c.s[sizeof(c.s)-1]='\0'; }
    if (relay_url) { strncpy(c.s2, relay_url, sizeof(c.s2)-1); c.s2[sizeof(c.s2)-1]='\0'; }
    xQueueSend(s_q, &c, 0);
}
