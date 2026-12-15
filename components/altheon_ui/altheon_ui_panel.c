// altheon_ui_panel.c — the control panel (PWR side button) and the listening
// choice that appears when the ring is tapped. LVGL v8.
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
static QueueHandle_t s_in;                         // 1 = control panel, 2 = listening choice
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
static void agent_cb(lv_event_t *e) { int i = (int)(intptr_t)lv_event_get_user_data(e); pick(s_agent, ALTHEON_UI_AGENTS, i); if (s_cb.agent) s_cb.agent(i); }
static void mode_cb(lv_event_t *e) { int i = (int)(intptr_t)lv_event_get_user_data(e); pick(s_mode, 2, i); if (s_cb.always_listen) s_cb.always_listen(i == 1); }
static void wifi_cb(lv_event_t *e) { close_cb(e); altheon_ui_wifi_show(); }
static void phone_cb(lv_event_t *e) { close_cb(e); if (s_cb.phone_setup) s_cb.phone_setup(); }
static void vol_cb(lv_event_t *e) { (void)e; if (s_cb.volume) s_cb.volume(lv_slider_get_value(s_vol)); }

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
    heading("Agent", 76);
    for (int i = 0; i < ALTHEON_UI_AGENTS; i++) s_agent[i] = button(s_scr, in.agents[i] ? in.agents[i] : "?", 32 + (i % 3) * 141, 100 + (i / 3) * 46, 134, 40, agent_cb, i);
    pick(s_agent, ALTHEON_UI_AGENTS, in.agent);
    heading("Listening", 198);
    s_mode[0] = button(s_scr, "Tap to listen", 32, 222, 204, 40, mode_cb, 0);
    s_mode[1] = button(s_scr, "Always listen", 244, 222, 204, 40, mode_cb, 1);
    pick(s_mode, 2, in.always_listen ? 1 : 0);
    heading("Volume", 282);
    s_vol = lv_slider_create(s_scr);
    lv_obj_set_size(s_vol, 300, 12); lv_obj_set_pos(s_vol, 132, 286); lv_obj_set_ext_click_area(s_vol, 16);
    lv_slider_set_range(s_vol, 0, 100); lv_slider_set_value(s_vol, in.volume, LV_ANIM_OFF);
    lv_obj_add_event_cb(s_vol, vol_cb, LV_EVENT_RELEASED, NULL);
    button(s_scr, LV_SYMBOL_WIFI "  Wi-Fi", 32, 322, 204, 42, wifi_cb, 0);
    button(s_scr, "Set up by phone", 244, 322, 204, 42, phone_cb, 0);
    lv_obj_t *l = lv_label_create(s_scr);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP); lv_obj_set_width(l, 416); lv_obj_set_pos(l, 32, 378);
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

void altheon_ui_panel_set_cbs(const altheon_ui_panel_cbs_t *c) { if (c) s_cb = *c; if (!s_in) s_in = xQueueCreate(4, sizeof(int)); }
void altheon_ui_panel_toggle(void) { int v = 1; if (s_in) xQueueSend(s_in, &v, 0); }
void altheon_ui_listen_choice(void) { int v = 2; if (s_in) xQueueSend(s_in, &v, 0); }
void altheon_ui_panel_tick(void) { int v; while (s_in && xQueueReceive(s_in, &v, 0) == pdTRUE) { if (v == 1) { bar_close(); open_panel(); } else if (!s_scr) open_bar(); } }
