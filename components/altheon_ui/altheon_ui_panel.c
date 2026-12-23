// altheon_ui_panel.c — the control panel (PWR side button) and the listening
// choice that appears when the face is tapped. LVGL v8.
#include "altheon_ui.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lvgl.h"
#define COL_BG    lv_color_hex(0x0A0E14)
#define COL_CARD  lv_color_hex(0x161C26)
#define COL_TEXT  lv_color_hex(0xE6EAF0)
#define COL_DIM   lv_color_hex(0x9AA4B5)
#define COL_BLUE  lv_color_hex(0x2F6FE0)
#define FONT      (&lv_font_montserrat_16)

static altheon_ui_panel_cbs_t s_cb;
typedef struct { int v; bool done; char code[176], text[240]; } in_t;
static lv_obj_t *s_sp, *s_sp_qr, *s_sp_text, *s_sp_url;
static QueueHandle_t s_in;                         // 1 = control panel, 2 = listening choice, 3 = linking page
static lv_obj_t *s_link, *s_link_code, *s_link_text; static lv_timer_t *s_link_tm;
static lv_obj_t *s_scr, *s_bar, *s_agent[ALTHEON_UI_AGENTS], *s_mode[2], *s_barmode[2], *s_vol;
static lv_timer_t *s_bar_tm;

static lv_obj_t *button(lv_obj_t *p, const char *t, int x, int y, int w, int h, lv_event_cb_t cb, intptr_t ud) {
    lv_obj_t *b = lv_btn_create(p);
    lv_obj_set_size(b, w, h); lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, 12, 0); lv_obj_set_style_shadow_width(b, 0, 0); lv_obj_set_style_bg_color(b, COL_CARD, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, t); lv_obj_set_style_text_font(l, FONT, 0); lv_obj_set_style_text_color(l, COL_TEXT, 0); lv_obj_center(l);
    return b;
}
static void heading(const char *t, int y) {
    lv_obj_t *l = lv_label_create(s_scr);
    lv_label_set_text(l, t); lv_obj_set_pos(l, 32, y); lv_obj_set_style_text_font(l, FONT, 0); lv_obj_set_style_text_color(l, COL_DIM, 0);
}
static void pick(lv_obj_t **b, int n, int on) { for (int i = 0; i < n; i++) lv_obj_set_style_bg_color(b[i], i == on ? COL_BLUE : COL_CARD, 0); }

static void close_cb(lv_event_t *e) { (void)e; if (s_scr) { lv_obj_del(s_scr); s_scr = NULL; } }
static void agent_cb(lv_event_t *e) { int i = (int)(intptr_t)lv_event_get_user_data(e); if (i == ALTHEON_UI_AGENTS - 1) close_cb(e); else pick(s_agent, ALTHEON_UI_AGENTS, i);
    if (s_cb.agent) s_cb.agent(i); }
static void mode_cb(lv_event_t *e) { int i = (int)(intptr_t)lv_event_get_user_data(e); pick(s_mode, 2, i); if (s_cb.always_listen) s_cb.always_listen(i == 1); }
static void wifi_cb(lv_event_t *e) { close_cb(e); altheon_ui_wifi_show(); }
static void phone_cb(lv_event_t *e) { close_cb(e); if (s_cb.phone_setup) s_cb.phone_setup(); }
static void spk_cb(lv_event_t *e) { close_cb(e); if (s_cb.speaker) s_cb.speaker(true); }
static void held_cb(lv_event_t *e) { int i = (int)(intptr_t)lv_event_get_user_data(e); close_cb(e); if (s_cb.agent_held) s_cb.agent_held(i); }
static lv_obj_t *s_brain; static bool s_brain_v;
static void brain_text(void) { lv_label_set_text(lv_obj_get_child(s_brain, 0), s_brain_v ? "AI: xiaozhi" : "AI: Gemini"); }
static void brain_cb(lv_event_t *e) { (void)e; s_brain_v = !s_brain_v; brain_text(); if (s_cb.brain) s_cb.brain(s_brain_v); }
static lv_obj_t *s_mic; static int s_mic_v;
static void mic_text(void) { static const char *const T[3] = { "Mic: near", "Mic: room", "Mic: far" }; lv_label_set_text(lv_obj_get_child(s_mic, 0), T[s_mic_v]); }
static void mic_cb(lv_event_t *e) { (void)e; s_mic_v = (s_mic_v + 1) % 3; mic_text(); if (s_cb.mic) s_cb.mic(s_mic_v); }
static void vol_cb(lv_event_t *e) { (void)e; if (s_cb.volume) s_cb.volume(lv_slider_get_value(s_vol)); }

// ---- RuView sensing: tap to switch modes, hold to type the server's address ----
static lv_obj_t *s_ruview; static bool s_ruview_active;
static lv_obj_t *s_rv_ip_box, *s_rv_ip_ta;
static void ruview_text(void) { lv_label_set_text(lv_obj_get_child(s_ruview, 0), s_ruview_active ? "RuView: ON" : "RuView sensing: off"); }
static void ruview_cb(lv_event_t *e) { (void)e; s_ruview_active = !s_ruview_active; ruview_text(); if (s_cb.ruview_toggle) s_cb.ruview_toggle(); }
static void rv_ip_close(void) { if (s_rv_ip_box) { lv_obj_del(s_rv_ip_box); s_rv_ip_box = NULL; s_rv_ip_ta = NULL; } }
static void rv_ip_submit(void) {
    const char *ip = lv_textarea_get_text(s_rv_ip_ta);
    if (ip[0] && s_cb.ruview_set_ip) s_cb.ruview_set_ip(ip);
    rv_ip_close();
}
static void rv_kb_cb(lv_event_t *e) { if (lv_event_get_code(e) == LV_EVENT_READY) rv_ip_submit(); }
static void rv_save_cb(lv_event_t *e) { (void)e; rv_ip_submit(); }
static void rv_ip_close_cb(lv_event_t *e) { (void)e; rv_ip_close(); }
static void ruview_held_cb(lv_event_t *e) {
    (void)e;
    if (s_rv_ip_box) return;
    altheon_ui_panel_info_t in = { 0 };
    if (s_cb.info) s_cb.info(&in);
    // Nearly full-screen, like the Wi-Fi password page: a 70px-tall keyboard
    // crammed into a small floating box was effectively invisible on real
    // hardware (too little room, and missing the Wi-Fi page's key styling).
    s_rv_ip_box = lv_obj_create(s_scr);
    lv_obj_set_size(s_rv_ip_box, 456, 456); lv_obj_center(s_rv_ip_box);
    lv_obj_clear_flag(s_rv_ip_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_rv_ip_box, COL_CARD, 0); lv_obj_set_style_radius(s_rv_ip_box, 12, 0);
    button(s_rv_ip_box, LV_SYMBOL_CLOSE, 404, 10, 40, 36, rv_ip_close_cb, 0);
    lv_obj_t *l = lv_label_create(s_rv_ip_box);
    lv_label_set_text(l, "RuView sensing server address (its IP on this network)");
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP); lv_obj_set_width(l, 390); lv_obj_set_pos(l, 12, 14);
    lv_obj_set_style_text_font(l, FONT, 0); lv_obj_set_style_text_color(l, COL_DIM, 0);
    s_rv_ip_ta = lv_textarea_create(s_rv_ip_box);
    lv_textarea_set_one_line(s_rv_ip_ta, true); lv_textarea_set_max_length(s_rv_ip_ta, 63);
    if (in.ruview_ip[0]) lv_textarea_set_text(s_rv_ip_ta, in.ruview_ip);
    lv_obj_set_size(s_rv_ip_ta, 300, 42); lv_obj_set_pos(s_rv_ip_ta, 12, 76);
    lv_obj_set_style_text_font(s_rv_ip_ta, FONT, 0); lv_obj_set_style_bg_color(s_rv_ip_ta, COL_BG, 0);
    lv_obj_set_style_text_color(s_rv_ip_ta, COL_TEXT, 0); lv_obj_set_style_border_color(s_rv_ip_ta, COL_BLUE, 0);
    lv_obj_t *go = button(s_rv_ip_box, "Save", 320, 76, 112, 42, rv_save_cb, 0);
    lv_obj_set_style_bg_color(go, COL_BLUE, 0);
    lv_obj_t *kb = lv_keyboard_create(s_rv_ip_box);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_NUMBER);
    lv_obj_set_size(kb, 432, 300); lv_obj_set_pos(kb, 12, 136);
    lv_keyboard_set_textarea(kb, s_rv_ip_ta);
    // Same key styling as the Wi-Fi password keyboard: without this, keys
    // render with no visible background/text against the dark theme.
    lv_obj_set_style_text_font(kb, FONT, 0); lv_obj_set_style_bg_color(kb, COL_BG, 0);
    lv_obj_set_style_bg_color(kb, COL_CARD, LV_PART_ITEMS); lv_obj_set_style_text_color(kb, COL_TEXT, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, COL_BLUE, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(kb, COL_TEXT, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, COL_BLUE, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(kb, 4, 0); lv_obj_set_style_pad_gap(kb, 5, 0);
    lv_obj_add_event_cb(kb, rv_kb_cb, LV_EVENT_READY, NULL);
}

static void open_panel(void) {
    if (s_scr) { close_cb(NULL); return; }                        // the button again: back
    altheon_ui_panel_info_t in = { 0 };
    if (s_cb.info) s_cb.info(&in);
    s_scr = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_scr, 480, 480); lv_obj_center(s_scr);
    lv_obj_set_style_bg_color(s_scr, COL_BG, 0); lv_obj_set_style_border_width(s_scr, 0, 0); lv_obj_set_style_radius(s_scr, 0, 0);
    lv_obj_set_style_pad_all(s_scr, 0, 0); lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = lv_label_create(s_scr);
    lv_label_set_text(t, "Control panel"); lv_obj_set_pos(t, 32, 34); lv_obj_set_style_text_font(t, &lv_font_montserrat_20, 0); lv_obj_set_style_text_color(t, COL_TEXT, 0);
    button(s_scr, LV_SYMBOL_CLOSE, 404, 26, 44, 38, close_cb, 0);
    s_brain_v = in.xiaozhi; s_brain = button(s_scr, "", 252, 26, 144, 38, brain_cb, 0); brain_text();
    heading("Agent (hold one for its own xiaozhi voice)", 76);
    for (int i = 0; i < ALTHEON_UI_AGENTS; i++) s_agent[i] = button(s_scr, in.agents[i] ? in.agents[i] : "?", 32 + (i % 4) * 105, 100 + (i / 4) * 46, 100, 40, agent_cb, i);
    for (int i = 0; i < ALTHEON_UI_AGENTS; i++) {
        lv_obj_remove_event_cb(s_agent[i], agent_cb);                // a long press is not a click
        lv_obj_add_event_cb(s_agent[i], agent_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(s_agent[i], held_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
        if (in.own[i]) lv_obj_set_style_text_color(lv_obj_get_child(s_agent[i], 0), lv_color_hex(0xFF9CCB), 0);
    }
    pick(s_agent, ALTHEON_UI_AGENTS, in.agent);
    heading("Listening", 198);
    s_mode[0] = button(s_scr, "Tap to listen", 32, 222, 204, 40, mode_cb, 0);
    s_mode[1] = button(s_scr, "Always listen", 244, 222, 204, 40, mode_cb, 1);
    pick(s_mode, 2, in.always_listen ? 1 : 0);
    heading("Volume", 282);
    s_vol = lv_slider_create(s_scr);
    lv_obj_set_size(s_vol, 168, 12); lv_obj_set_pos(s_vol, 112, 286); lv_obj_set_ext_click_area(s_vol, 16);
    lv_slider_set_range(s_vol, 0, 100); lv_slider_set_value(s_vol, in.volume, LV_ANIM_OFF);
    lv_obj_add_event_cb(s_vol, vol_cb, LV_EVENT_RELEASED, NULL);
    s_mic_v = in.mic < 0 || in.mic > 2 ? 1 : in.mic;
    s_mic = button(s_scr, "", 304, 272, 144, 40, mic_cb, 0); mic_text();
    button(s_scr, LV_SYMBOL_WIFI "  Wi-Fi", 32, 322, 112, 42, wifi_cb, 0);
    button(s_scr, "Phone setup", 152, 322, 144, 42, phone_cb, 0);
    button(s_scr, LV_SYMBOL_BLUETOOTH "  Speaker", 304, 322, 144, 42, spk_cb, 0);
    heading("RuView (hold to set its server address)", 370);
    s_ruview_active = in.ruview_active;
    s_ruview = button(s_scr, "", 32, 392, 416, 40, ruview_cb, 0); ruview_text();
    lv_obj_remove_event_cb(s_ruview, ruview_cb);                      // a long press is not a click
    lv_obj_add_event_cb(s_ruview, ruview_cb, LV_EVENT_SHORT_CLICKED, 0);
    lv_obj_add_event_cb(s_ruview, ruview_held_cb, LV_EVENT_LONG_PRESSED, 0);
    lv_obj_t *l = lv_label_create(s_scr);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP); lv_obj_set_width(l, 416); lv_obj_set_pos(l, 32, 440);
    lv_label_set_text(l, in.status); lv_obj_set_style_text_color(l, COL_DIM, 0);
}

static void bar_close(void) { if (s_bar_tm) { lv_timer_del(s_bar_tm); s_bar_tm = NULL; } if (s_bar) { lv_obj_del(s_bar); s_bar = NULL; } }
static void bar_tm(lv_timer_t *t) { (void)t; bar_close(); }
static void bar_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    pick(s_barmode, 2, i); if (s_cb.always_listen) s_cb.always_listen(i == 1);
    if (s_bar_tm) lv_timer_reset(s_bar_tm);
}
static void open_bar(void) {
    altheon_ui_panel_info_t in = { 0 };
    if (s_cb.info) s_cb.info(&in);
    if (!s_bar) {
        s_bar = lv_obj_create(lv_layer_top());
        lv_obj_set_size(s_bar, 400, 52); lv_obj_align(s_bar, LV_ALIGN_TOP_MID, 0, 308);
        lv_obj_set_style_bg_color(s_bar, COL_BG, 0); lv_obj_set_style_border_width(s_bar, 0, 0); lv_obj_set_style_pad_all(s_bar, 0, 0); lv_obj_set_style_radius(s_bar, 0, 0);
        lv_obj_clear_flag(s_bar, LV_OBJ_FLAG_SCROLLABLE);
        s_barmode[0] = button(s_bar, "Tap to listen", 8, 6, 188, 40, bar_cb, 0);
        s_barmode[1] = button(s_bar, "Always listen", 204, 6, 188, 40, bar_cb, 1);
        s_bar_tm = lv_timer_create(bar_tm, 6000, NULL);
    } else lv_timer_reset(s_bar_tm);
    pick(s_barmode, 2, in.always_listen ? 1 : 0);
}

static void link_close(void) {
    if (s_link_tm) { lv_timer_del(s_link_tm); s_link_tm = NULL; }
    if (s_link) { lv_obj_del(s_link); s_link = NULL; if (s_cb.link_closed) s_cb.link_closed(); }
}
static void link_x(lv_event_t *e) { (void)e; link_close(); }
static void link_tm(lv_timer_t *t) { (void)t; link_close(); }
static lv_obj_t *centred(const lv_font_t *f, lv_color_t c, int y) {
    lv_obj_t *l = lv_label_create(s_link);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP); lv_obj_set_width(l, 400); lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_text_font(l, f, 0); lv_obj_set_style_text_color(l, c, 0);
    return l;
}
static void link_show(const in_t *m) {
    if (!s_link) {
        if (m->v != 3) return;
        s_link = lv_obj_create(lv_layer_top());
        lv_obj_set_size(s_link, 480, 480); lv_obj_center(s_link); lv_obj_clear_flag(s_link, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(s_link, COL_BG, 0); lv_obj_set_style_border_width(s_link, 0, 0); lv_obj_set_style_radius(s_link, 0, 0); lv_obj_set_style_pad_all(s_link, 0, 0);
        lv_label_set_text(centred(&lv_font_montserrat_20, COL_TEXT, 36), "Add xiaozhi agent");
        button(s_link, LV_SYMBOL_CLOSE, 404, 26, 44, 38, link_x, 0);
        s_link_code = centred(&lv_font_montserrat_28, lv_color_hex(0xFF7AB8), 130);
        lv_obj_set_style_text_align(s_link_code, LV_TEXT_ALIGN_CENTER, 0); lv_obj_set_style_text_letter_space(s_link_code, 10, 0);
        s_link_text = centred(FONT, COL_TEXT, 210);
    }
    lv_label_set_text(s_link_code, m->code); lv_label_set_text(s_link_text, m->text);
    if (m->done && !s_link_tm) s_link_tm = lv_timer_create(link_tm, 2500, NULL);
}

// ---- task window: weather, shopping ----------------------------------------------------------
static lv_obj_t *s_tk, *s_tk_qr; static lv_timer_t *s_tk_tm;
static void tk_close(void) {
    if (s_tk_tm) { lv_timer_del(s_tk_tm); s_tk_tm = NULL; }
    if (s_tk) { lv_obj_del(s_tk); s_tk = s_tk_qr = NULL; }
}
static void tk_x(lv_event_t *e) { (void)e; tk_close(); }
static void tk_timeout(lv_timer_t *t) { (void)t; tk_close(); }
static void tk_show(const in_t *m) {
    tk_close();
    s_tk = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_tk, 480, 480); lv_obj_center(s_tk); lv_obj_clear_flag(s_tk, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_tk, COL_BG, 0); lv_obj_set_style_border_width(s_tk, 0, 0); lv_obj_set_style_radius(s_tk, 0, 0); lv_obj_set_style_pad_all(s_tk, 0, 0);
    char title[48]; const char *body = m->text; const char *nl = strchr(m->text, '\n');
    size_t tn = nl ? (size_t)(nl - m->text) : strlen(m->text); if (tn >= sizeof title) tn = sizeof title - 1;
    memcpy(title, m->text, tn); title[tn] = 0; if (nl) body = nl + 1; else body = "";
    lv_obj_t *t = lv_label_create(s_tk);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT); lv_obj_set_size(t, 360, 26);
    lv_label_set_text(t, title); lv_obj_set_pos(t, 32, 34); lv_obj_set_style_text_font(t, &lv_font_montserrat_20, 0); lv_obj_set_style_text_color(t, COL_TEXT, 0);
    button(s_tk, LV_SYMBOL_CLOSE, 404, 26, 44, 38, tk_x, 0);
    int y = 84;
    if (m->code[0]) {
        s_tk_qr = lv_qrcode_create(s_tk, 220, lv_color_black(), lv_color_white());
        if (s_tk_qr && lv_qrcode_update(s_tk_qr, m->code, strlen(m->code)) == LV_RES_OK) {
            lv_obj_set_style_border_width(s_tk_qr, 8, 0); lv_obj_set_style_border_color(s_tk_qr, lv_color_white(), 0); lv_obj_align(s_tk_qr, LV_ALIGN_TOP_MID, 0, 76); y = 330;
        } else if (s_tk_qr) { lv_obj_del(s_tk_qr); s_tk_qr = NULL; }
    }
    lv_obj_t *b = lv_label_create(s_tk);
    lv_label_set_long_mode(b, LV_LABEL_LONG_WRAP); lv_obj_set_width(b, 416); lv_obj_set_pos(b, 32, y);
    lv_obj_set_style_text_font(b, FONT, 0); lv_obj_set_style_text_color(b, COL_TEXT, 0); lv_obj_set_style_text_line_space(b, 6, 0);
    lv_label_set_text(b, body);
    s_tk_tm = lv_timer_create(tk_timeout, 120000, NULL);
}

static void sp_close(void) { if (s_sp) { lv_obj_del(s_sp); s_sp = s_sp_qr = NULL; } }
static void sp_x(lv_event_t *e) { (void)e; sp_close(); }
static void sp_off(lv_event_t *e) { (void)e; sp_close(); if (s_cb.speaker) s_cb.speaker(false); }
static void sp_show(const in_t *m) {
    if (!s_sp) {
        if (!m->done) return;
        s_sp = lv_obj_create(lv_layer_top());
        lv_obj_set_size(s_sp, 480, 480); lv_obj_center(s_sp); lv_obj_clear_flag(s_sp, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(s_sp, COL_BG, 0); lv_obj_set_style_border_width(s_sp, 0, 0); lv_obj_set_style_radius(s_sp, 0, 0); lv_obj_set_style_pad_all(s_sp, 0, 0);
        lv_obj_t *t = lv_label_create(s_sp);
        lv_label_set_text(t, "Bluetooth speaker"); lv_obj_set_pos(t, 32, 34); lv_obj_set_style_text_font(t, &lv_font_montserrat_20, 0); lv_obj_set_style_text_color(t, COL_TEXT, 0);
        button(s_sp, LV_SYMBOL_CLOSE, 404, 26, 44, 38, sp_x, 0);
        s_sp_text = lv_label_create(s_sp);
        lv_label_set_long_mode(s_sp_text, LV_LABEL_LONG_WRAP); lv_obj_set_width(s_sp_text, 416); lv_obj_set_pos(s_sp_text, 32, 288);
        lv_obj_set_style_text_font(s_sp_text, FONT, 0); lv_obj_set_style_text_color(s_sp_text, COL_TEXT, 0);
        s_sp_url = lv_label_create(s_sp);
        lv_obj_set_pos(s_sp_url, 32, 372); lv_obj_set_style_text_font(s_sp_url, FONT, 0); lv_obj_set_style_text_color(s_sp_url, COL_BLUE, 0);
        button(s_sp, "Turn off", 138, 406, 204, 42, sp_off, 0);
    }
    if (s_sp_qr) { lv_obj_del(s_sp_qr); s_sp_qr = NULL; }
    if (m->code[0]) {
        s_sp_qr = lv_qrcode_create(s_sp, 180, lv_color_black(), lv_color_white());
        if (s_sp_qr && lv_qrcode_update(s_sp_qr, m->code, strlen(m->code)) == LV_RES_OK) {
            lv_obj_set_style_border_width(s_sp_qr, 8, 0); lv_obj_set_style_border_color(s_sp_qr, lv_color_white(), 0); lv_obj_align(s_sp_qr, LV_ALIGN_TOP_MID, 0, 80);
        } else if (s_sp_qr) { lv_obj_del(s_sp_qr); s_sp_qr = NULL; }
    }
    lv_label_set_text(s_sp_url, strncmp(m->code, "http://", 7) ? m->code : m->code + 7);
    lv_label_set_text(s_sp_text, m->text);
}

void altheon_ui_panel_set_cbs(const altheon_ui_panel_cbs_t *c) { if (c) s_cb = *c; if (!s_in) s_in = xQueueCreate(5, sizeof(in_t)); }
static void put(int v) { in_t m = { .v = v }; if (s_in) xQueueSend(s_in, &m, 0); }
void altheon_ui_panel_toggle(void) { put(1); }
void altheon_ui_listen_choice(void) { put(2); }
void altheon_ui_link_page(const char *code, const char *text, bool done) {
    in_t m = { .v = 3, .done = done };
    snprintf(m.code, sizeof m.code, "%s", code ? code : ""); snprintf(m.text, sizeof m.text, "%s", text ? text : "");
    if (s_in) xQueueSend(s_in, &m, pdMS_TO_TICKS(200));
}
void altheon_ui_speaker_page(const char *url, const char *text, bool open) {
    in_t m = { .v = 4, .done = open };
    snprintf(m.code, sizeof m.code, "%s", url ? url : ""); snprintf(m.text, sizeof m.text, "%s", text ? text : "");
    if (s_in) xQueueSend(s_in, &m, pdMS_TO_TICKS(200));
}
void altheon_ui_task_page(const char *title, const char *body, const char *qr_url) {
    in_t m = { .v = 5 };
    snprintf(m.text, sizeof m.text, "%s\n%s", title ? title : "", body ? body : "");
    snprintf(m.code, sizeof m.code, "%s", qr_url ? qr_url : "");
    if (s_in) xQueueSend(s_in, &m, pdMS_TO_TICKS(200));
}
void altheon_ui_panel_tick(void) {
    in_t m;
    while (s_in && xQueueReceive(s_in, &m, 0) == pdTRUE) {
        if (m.v == 5) tk_show(&m);
        else if (s_tk && m.v < 3) { if (m.v == 1) tk_close(); }
        else if (m.v == 4) sp_show(&m);
        else if (s_sp && m.v < 3) { if (m.v == 1) sp_close(); }
        else if (m.v == 3) link_show(&m);
        else if (s_link) { if (m.v == 1) link_close(); }
        else if (m.v == 1) { bar_close(); open_panel(); }
        else if (!s_scr) open_bar();
    }
}
