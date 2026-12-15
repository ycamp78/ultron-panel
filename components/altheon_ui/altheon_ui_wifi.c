// altheon_ui_wifi.c — the Wi-Fi screen: pick a network, type its password once,
// or let a phone share the one it has saved (QR codes). LVGL v8.
//
// Everything that arrives from other tasks goes through one mailbox (s_in),
// emptied by altheon_ui_wifi_tick() in the LVGL task.
#include "altheon_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "lvgl.h"

#define COL_BG    lv_color_hex(0x0A0E14)
#define COL_CARD  lv_color_hex(0x161C26)
#define COL_TEXT  lv_color_hex(0xE6EAF0)
#define COL_DIM   lv_color_hex(0x9AA4B5)
#define COL_BLUE  lv_color_hex(0x2F6FE0)
#define COL_BAD   lv_color_hex(0xFF8A80)
#define FONT      (&lv_font_montserrat_16)

typedef enum { IN_SHOW, IN_SETUP, IN_LIST, IN_RESULT, IN_QR } in_op_t;
typedef struct { in_op_t op; int n; bool ok, bad_pw; char ssid[33]; char text[64]; void *data; } in_t;

static altheon_ui_wifi_cbs_t s_cb;
static char s_ap_ssid[33], s_ap_pass[65];
static QueueHandle_t s_in;
static lv_obj_t *s_scr, *s_title, *s_body, *s_note, *s_list, *s_pw;
static altheon_ui_wifi_ap_t *s_ap; static int s_ap_n;
static char s_ssid[33];              // network being joined
static bool s_busy;
static lv_timer_t *s_close_tm;

static void page_list(bool search);
static void page_password(const char *ssid, const char *note);

static void close_screen(void) {
    if (s_close_tm) { lv_timer_del(s_close_tm); s_close_tm = NULL; }
    if (!s_scr) return;
    lv_obj_del(s_scr);
    s_scr = s_title = s_body = s_note = s_list = s_pw = NULL; s_busy = false;
    free(s_ap); s_ap = NULL; s_ap_n = 0;
    if (s_cb.open) s_cb.open(false);
}
static void close_tm(lv_timer_t *t) { (void)t; close_screen(); }

static lv_obj_t *button(lv_obj_t *parent, const char *text, int w, int h, lv_event_cb_t cb, void *ud) {
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 12, 0); lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, COL_CARD, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text); lv_obj_set_style_text_font(l, FONT, 0); lv_obj_set_style_text_color(l, COL_TEXT, 0);
    lv_obj_center(l);
    return b;
}
static lv_obj_t *label(lv_obj_t *parent, const char *text, lv_color_t c, int w) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP); lv_obj_set_width(l, w);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, FONT, 0); lv_obj_set_style_text_color(l, c, 0);
    return l;
}
// A fresh page under the title bar.
static void page(const char *title) {
    lv_label_set_text(s_title, title);
    if (s_body) lv_obj_del(s_body);
    s_list = s_pw = s_note = NULL;
    s_body = lv_obj_create(s_scr);
    lv_obj_set_size(s_body, 432, 380); lv_obj_align(s_body, LV_ALIGN_BOTTOM_MID, 0, -24);
    lv_obj_set_style_bg_opa(s_body, LV_OPA_TRANSP, 0); lv_obj_set_style_border_width(s_body, 0, 0);
    lv_obj_set_style_pad_all(s_body, 0, 0); lv_obj_set_style_radius(s_body, 0, 0);
    lv_obj_clear_flag(s_body, LV_OBJ_FLAG_SCROLLABLE);
}

static void back_cb(lv_event_t *e) {
    (void)e;
    if (s_busy) return;
    if (s_list || !s_ap) { close_screen(); return; }
    if (s_cb.share) s_cb.share(false);
    page_list(false);
}

// ---- connecting ---------------------------------------------------------------
static void join(const char *ssid, const char *pass) {
    char msg[80];
    if (ssid != s_ssid) snprintf(s_ssid, sizeof s_ssid, "%s", ssid);
    char pw[65]; if (pass) snprintf(pw, sizeof pw, "%s", pass);   // pass may live in the page we delete
    s_busy = true;
    page("Wi-Fi");
    lv_obj_t *sp = lv_spinner_create(s_body, 1000, 60);
    lv_obj_set_size(sp, 80, 80); lv_obj_align(sp, LV_ALIGN_CENTER, 0, -60);
    snprintf(msg, sizeof msg, "Connecting to\n%s", s_ssid);
    lv_obj_t *l = label(s_body, msg, COL_TEXT, 420);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0); lv_obj_align(l, LV_ALIGN_CENTER, 0, 40);
    if (s_cb.join) s_cb.join(s_ssid, pass ? pw : NULL);
    memset(pw, 0, sizeof pw);
}

// ---- password page --------------------------------------------------------------
static void submit_pw(void) {
    const char *p = lv_textarea_get_text(s_pw);
    if (strlen(p) < 8) { lv_label_set_text(s_note, "The password has at least 8 characters."); lv_obj_set_style_text_color(s_note, COL_BAD, 0); return; }
    join(s_ssid, p);
}
static void kb_cb(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_READY) submit_pw();                          // the tick key
}
static void connect_cb(lv_event_t *e) { (void)e; submit_pw(); }
static void eye_cb(lv_event_t *e) {
    bool hide = !lv_textarea_get_password_mode(s_pw);
    lv_textarea_set_password_mode(s_pw, hide);
    lv_label_set_text(lv_obj_get_child(lv_event_get_target(e), 0), hide ? LV_SYMBOL_EYE_OPEN : LV_SYMBOL_EYE_CLOSE);
}
static void page_password(const char *ssid, const char *note) {
    if (ssid != s_ssid) snprintf(s_ssid, sizeof s_ssid, "%s", ssid);
    page(s_ssid);
    s_note = label(s_body, note ? note : "Type the Wi-Fi password", note ? COL_BAD : COL_DIM, 416);
    lv_obj_set_pos(s_note, 10, 2);
    s_pw = lv_textarea_create(s_body);
    lv_textarea_set_one_line(s_pw, true); lv_textarea_set_max_length(s_pw, 63);
    lv_textarea_set_password_mode(s_pw, false);                    // easier to get right; the eye hides it
    lv_obj_set_size(s_pw, 260, 42); lv_obj_set_pos(s_pw, 8, 26);
    lv_obj_set_style_text_font(s_pw, FONT, 0); lv_obj_set_style_bg_color(s_pw, COL_CARD, 0);
    lv_obj_set_style_text_color(s_pw, COL_TEXT, 0); lv_obj_set_style_border_color(s_pw, COL_BLUE, 0);
    lv_obj_set_pos(button(s_body, LV_SYMBOL_EYE_CLOSE, 42, 42, eye_cb, NULL), 276, 26);
    lv_obj_t *go = button(s_body, "Connect", 98, 42, connect_cb, NULL);
    lv_obj_set_pos(go, 326, 26); lv_obj_set_style_bg_color(go, COL_BLUE, 0);
    lv_obj_t *kb = lv_keyboard_create(s_body);
    lv_obj_set_size(kb, 432, 296); lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, s_pw);
    lv_obj_set_style_text_font(kb, FONT, 0); lv_obj_set_style_bg_color(kb, COL_BG, 0);
    lv_obj_set_style_bg_color(kb, COL_CARD, LV_PART_ITEMS); lv_obj_set_style_text_color(kb, COL_TEXT, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, COL_BLUE, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_text_color(kb, COL_TEXT, LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, COL_BLUE, LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_pad_all(kb, 4, 0); lv_obj_set_style_pad_gap(kb, 5, 0);
    lv_obj_add_event_cb(kb, kb_cb, LV_EVENT_READY, NULL);
}

// ---- phone pages ------------------------------------------------------------------
static void show_qr(const char *text, int y) {
    lv_obj_t *q = lv_qrcode_create(s_body, 220, lv_color_black(), lv_color_white());
    lv_obj_set_style_border_color(q, lv_color_white(), 0); lv_obj_set_style_border_width(q, 10, 0);
    lv_obj_align(q, LV_ALIGN_TOP_MID, 0, y);
    if (lv_qrcode_update(q, text, strlen(text)) != LV_RES_OK) { lv_obj_del(q); lv_label_set_text(s_note, "Could not draw the code."); }
}
static void android_cb(lv_event_t *e) {
    (void)e;
    page("Android phone");
    s_note = label(s_body, "Preparing the code...", COL_TEXT, 420);
    lv_obj_align(s_note, LV_ALIGN_BOTTOM_MID, 0, -6); lv_obj_set_style_text_align(s_note, LV_TEXT_ALIGN_CENTER, 0);
    if (s_cb.share) s_cb.share(true);
}
// Escapes for the standard Wi-Fi QR format.
static void wifi_esc(char *o, size_t n, const char *s) {
    size_t k = 0;
    for (; *s && k + 2 < n; s++) { if (strchr("\\;,:\"", *s)) o[k++] = '\\'; o[k++] = *s; }
    o[k] = 0;
}
static void iphone_cb(lv_event_t *e) {
    (void)e;
    if (s_cb.setup_page) s_cb.setup_page();
    page("iPhone");
    char a[70], b[134], q[230];
    wifi_esc(a, sizeof a, s_ap_ssid); wifi_esc(b, sizeof b, s_ap_pass);
    snprintf(q, sizeof q, "WIFI:T:WPA;S:%s;P:%s;;", a, b);
    s_note = label(s_body, "1. Scan with the Camera and join.\n2. In Safari open 192.168.4.1\n3. Choose your Wi-Fi and paste its password.", COL_TEXT, 420);
    lv_obj_align(s_note, LV_ALIGN_BOTTOM_MID, 0, -6);
    show_qr(q, 4);
}

// ---- network list -------------------------------------------------------------------
static void net_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= s_ap_n) return;
    altheon_ui_wifi_ap_t a = s_ap[i];
    if (a.current) { close_screen(); return; }
    if (a.saved) join(a.ssid, NULL);
    else if (!a.secure) join(a.ssid, "");
    else page_password(a.ssid, NULL);
}
static void fill_list(void) {
    lv_obj_clean(s_list);
    int shown = 0;
    for (int pass = 0; pass < 3; pass++)                          // connected, then saved, then the rest
        for (int i = 0; i < s_ap_n; i++) {
            const altheon_ui_wifi_ap_t *a = &s_ap[i];
            if (!a->supported || (a->current ? 0 : a->saved ? 1 : 2) != pass) continue;
            lv_obj_t *b = button(s_list, "", 408, 46, net_cb, (void *)(intptr_t)i);
            lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
            if (a->current) lv_obj_set_style_bg_color(b, COL_BLUE, 0);
            lv_obj_t *l = lv_obj_get_child(b, 0);
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT); lv_obj_set_size(l, 250, 20);
            lv_label_set_text(l, a->ssid); lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_t *r = lv_label_create(b);
            lv_label_set_text(r, a->current ? "Connected" : a->saved ? "Saved" : !a->secure ? "Open" :
                                 a->rssi >= -60 ? "Strong" : a->rssi >= -72 ? "Good" : "Weak");
            lv_obj_set_style_text_font(r, FONT, 0); lv_obj_set_style_text_color(r, a->current ? COL_TEXT : COL_DIM, 0);
            lv_obj_align(r, LV_ALIGN_RIGHT_MID, 0, 0);
            shown++;
        }
    lv_label_set_text(s_note, shown ? "" : "No networks found. The panel needs 2.4 GHz Wi-Fi.");
}
static void search(void) {
    lv_obj_clean(s_list); lv_label_set_text(s_note, "Searching for networks...");
    if (s_cb.scan) s_cb.scan();
}
static void again_cb(lv_event_t *e) { (void)e; search(); }
static void page_list(bool look) {
    page("Wi-Fi");
    s_list = lv_obj_create(s_body);
    lv_obj_set_size(s_list, 432, 322); lv_obj_set_pos(s_list, 0, 0);
    lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_row(s_list, 6, 0);
    lv_obj_set_style_pad_hor(s_list, 8, 0); lv_obj_set_style_pad_ver(s_list, 2, 0);
    lv_obj_set_style_bg_opa(s_list, LV_OPA_TRANSP, 0); lv_obj_set_style_border_width(s_list, 0, 0);
    lv_obj_set_scroll_dir(s_list, LV_DIR_VER);
    s_note = label(s_body, "", COL_DIM, 420);
    lv_obj_align(s_note, LV_ALIGN_TOP_MID, 0, 130); lv_obj_set_style_text_align(s_note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(button(s_body, LV_SYMBOL_REFRESH, 60, 42, again_cb, NULL), LV_ALIGN_BOTTOM_LEFT, 12, -4);
    lv_obj_align(button(s_body, "Use Android", 166, 42, android_cb, NULL), LV_ALIGN_BOTTOM_LEFT, 80, -4);
    lv_obj_align(button(s_body, "Use iPhone", 166, 42, iphone_cb, NULL), LV_ALIGN_BOTTOM_LEFT, 254, -4);
    if (look || !s_ap) search(); else fill_list();
}

static void page_setup(void) {                                    // joining by camera: nothing to type
    page("Phone setup");
    char a[70], b[134], q[230];
    wifi_esc(a, sizeof a, s_ap_ssid); wifi_esc(b, sizeof b, s_ap_pass);
    snprintf(q, sizeof q, "WIFI:T:WPA;S:%s;P:%s;;", a, b);
    s_note = label(s_body, "", COL_TEXT, 420);
    lv_label_set_text_fmt(s_note, "1. Scan this with the phone's camera and join.\n2. In the browser open 192.168.4.1\nBy hand: Wi-Fi %s, password:", s_ap_ssid);
    lv_obj_align(s_note, LV_ALIGN_TOP_LEFT, 8, 254);
    lv_obj_t *p = label(s_body, s_ap_pass, COL_BLUE, 420);
    lv_obj_set_style_text_font(p, strlen(s_ap_pass) > 22 ? FONT : &lv_font_montserrat_28, 0); lv_obj_align(p, LV_ALIGN_TOP_LEFT, 8, 318);
    show_qr(q, 4);
}

static void open_screen(bool setup) {
    if (s_scr && setup) { page_setup(); return; }
    if (s_scr) return;
    s_scr = lv_obj_create(lv_layer_top());                        // above every other overlay
    lv_obj_set_size(s_scr, 480, 480); lv_obj_center(s_scr);
    lv_obj_set_style_bg_color(s_scr, COL_BG, 0); lv_obj_set_style_border_width(s_scr, 0, 0);
    lv_obj_set_style_radius(s_scr, 0, 0); lv_obj_set_style_pad_all(s_scr, 0, 0);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(button(s_scr, LV_SYMBOL_LEFT, 44, 38, back_cb, NULL), 28, 26);
    lv_obj_align(lv_obj_get_child(s_scr, 0), LV_ALIGN_TOP_LEFT, 28, 26);
    s_title = lv_label_create(s_scr);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT); lv_obj_set_size(s_title, 350, 22);
    lv_obj_set_style_text_font(s_title, FONT, 0); lv_obj_set_style_text_color(s_title, COL_TEXT, 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_LEFT, 88, 36);
    if (s_cb.open) s_cb.open(true);
    if (setup) page_setup(); else page_list(true);
}

// ---- mailbox --------------------------------------------------------------------------
void altheon_ui_wifi_set_cbs(const altheon_ui_wifi_cbs_t *cbs, const char *ssid, const char *pass) {
    if (cbs) s_cb = *cbs;
    snprintf(s_ap_ssid, sizeof s_ap_ssid, "%s", ssid ? ssid : "");
    snprintf(s_ap_pass, sizeof s_ap_pass, "%s", pass ? pass : "");
    if (!s_in) s_in = xQueueCreate(6, sizeof(in_t));
}
static void put(in_t *m) { if (!s_in || xQueueSend(s_in, m, 0) != pdTRUE) free(m->data); }
void altheon_ui_setup_show(void) { in_t m = { .op = IN_SETUP }; put(&m); }
void altheon_ui_wifi_show(void) { in_t m = { .op = IN_SHOW }; put(&m); }
void altheon_ui_wifi_list(const altheon_ui_wifi_ap_t *aps, int n) {
    in_t m = { .op = IN_LIST, .n = n };
    if (n > 0) { m.data = malloc(n * sizeof *aps); if (m.data) memcpy(m.data, aps, n * sizeof *aps); else m.n = -1; }
    put(&m);
}
void altheon_ui_wifi_result(bool ok, bool bad, const char *ssid, const char *text) {
    in_t m = { .op = IN_RESULT, .ok = ok, .bad_pw = bad };
    snprintf(m.ssid, sizeof m.ssid, "%s", ssid ? ssid : ""); snprintf(m.text, sizeof m.text, "%s", text ? text : "");
    put(&m);
}
void altheon_ui_wifi_qr(const char *text) { in_t m = { .op = IN_QR, .data = text ? strdup(text) : NULL }; put(&m); }

void altheon_ui_wifi_tick(void) {
    in_t m;
    while (s_in && xQueueReceive(s_in, &m, 0) == pdTRUE) {
        if (m.op == IN_SHOW || m.op == IN_SETUP) open_screen(m.op == IN_SETUP);
        else if (!s_scr) free(m.data);                            // closed meanwhile
        else if (m.op == IN_LIST) {
            if (m.n >= 0) { free(s_ap); s_ap = m.data; s_ap_n = m.n; }
            if (s_list) { if (m.n < 0) lv_label_set_text(s_note, "The search failed. Tap " LV_SYMBOL_REFRESH " to try again."); else fill_list(); }
        } else if (m.op == IN_RESULT) {
            s_busy = false;
            if (m.ok) {
                char t[80]; snprintf(t, sizeof t, LV_SYMBOL_OK "  Connected to\n%s", m.ssid);
                page("Wi-Fi");
                lv_obj_t *l = label(s_body, t, COL_TEXT, 420);
                lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0); lv_obj_align(l, LV_ALIGN_CENTER, 0, -30);
                if (!s_close_tm) { s_close_tm = lv_timer_create(close_tm, 1800, NULL); }
            } else if (m.bad_pw) page_password(m.ssid, m.text);
            else { page_list(false); lv_obj_clean(s_list); lv_label_set_text(s_note, m.text); }
        } else if (m.op == IN_QR) {
            if (!s_list && !s_pw && s_note && !s_busy) {
                if (m.data) {
                    lv_label_set_text(s_note, "Settings > Wi-Fi > your network > Share,\nor Add device. Scan this code to send\nthe saved Wi-Fi to the panel.");
                    show_qr(m.data, 4);
                } else lv_label_set_text(s_note, "Sharing is not available now.\nGo back and type the password instead.");
            }
            free(m.data);
        }
    }
}
