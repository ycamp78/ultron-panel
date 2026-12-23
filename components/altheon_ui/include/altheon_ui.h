// altheon_ui.h — LVGL UI for the 480x480 panel.
//
// Thread-safety: LVGL is not thread-safe. These functions are called from many
// tasks (emergency, persona, agent), so they ENQUEUE commands; call
// altheon_ui_tick() from your LVGL task to apply them on the LVGL thread.
//
// Assumes LVGL is already initialized with the board's display + touch driver
// (the 4" 86-box is typically an ST7701S RGB panel + GT911 I2C touch). This
// component builds the screens; panel/touch bring-up is your BSP.

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ALTHEON_UI_IDLE = 0,
    ALTHEON_UI_LISTENING,
    ALTHEON_UI_THINKING,
    ALTHEON_UI_SPEAKING,
} altheon_ui_status_t;

// Build the UI on the current LVGL display. Call after lv_init + driver setup.
esp_err_t altheon_ui_init(void);

// Tap-to-talk: called (from the LVGL task) when someone taps the face.
// Works without a wake-word model; keep the callback short (start listening).
void altheon_ui_set_talk_cb(void (*cb)(void *ctx), void *ctx);
// Long-press the face (about 2 s): reopen the "Altheon-Setup" page.
void altheon_ui_set_setup_cb(void (*cb)(void *ctx), void *ctx);

// Apply any queued updates. Call from the LVGL task loop (e.g. each frame).
void altheon_ui_tick(void);
void altheon_ui_photo_changed(void);               // any task: a photo for an agent was saved or removed (altheon_photo)

// --- all thread-safe (enqueue) ---
void altheon_ui_set_status(altheon_ui_status_t s);
void altheon_ui_set_skin(const char *skin_key);     // persona skin / color theme
void altheon_ui_set_persona_name(const char *name);
// Home page devices strip: heaters (tap = on/off, -/+ = temperature) and every
// wireless device that is connected. Replaces the whole list; any task.
#include "altheon_home.h"
void altheon_ui_set_devices(const altheon_home_item_t *items, int count);
// Tap on a device tile: action "toggle", or "set" with the new temperature.
void altheon_ui_set_device_cb(void (*cb)(const char *entity, const char *action, float value, void *ctx), void *ctx);
// What the face shows for a few seconds (and while the voice goes on). The first
// six are in the order of altheon_emotion_t.
typedef enum { ALTHEON_FEEL_NONE, ALTHEON_FEEL_LAUGH, ALTHEON_FEEL_SAD, ALTHEON_FEEL_WORRY, ALTHEON_FEEL_SMIRK, ALTHEON_FEEL_FLIRT,
               ALTHEON_FEEL_HAPPY, ALTHEON_FEEL_ANGRY, ALTHEON_FEEL_SURPRISE, ALTHEON_FEEL_WINK } altheon_ui_feeling_t;
void altheon_ui_set_feeling(altheon_ui_feeling_t f);

// Speaker loudness 0..1 while talking: opens the mouth.
void altheon_ui_set_level(float level);
// Show the active language; rtl=true for Arabic (mirrored layout).
void altheon_ui_set_language(const char *lang_name, bool rtl);
void altheon_ui_show_message(const char *text);     // conversation line

// Emergency overlay: phase = "verify"|"countdown"|"escalating"|"idle".
// Shows a big CANCEL button that calls altheon_emergency_cancel().
void altheon_ui_emergency(const char *phase, int seconds_left);

// Pairing overlay: shows the relay URL + a big pairing code for the phone app.
// Pass code=NULL (or "") to hide it.
void altheon_ui_show_pairing(const char *relay_url, const char *code);

// Small connectivity line, e.g. "Online"/"Hotel portal — finish login"/"Offline".
void altheon_ui_set_net(const char *status);

// --- control panel + listening choice ------------------------------------------
#define ALTHEON_UI_AGENTS 7              // the last one: the xiaozhi agent, or "+ xiaozhi"
typedef struct { const char *agents[ALTHEON_UI_AGENTS]; int agent, volume; bool always_listen; int mic; bool xiaozhi, own[ALTHEON_UI_AGENTS]; char status[200]; bool ruview_active; char ruview_ip[64]; } altheon_ui_panel_info_t;
typedef struct {                              // called from the LVGL task: return at once
    void (*info)(altheon_ui_panel_info_t *out);
    void (*agent)(int index);
    void (*always_listen)(bool on);
    void (*volume)(int pct);
    void (*phone_setup)(void);
    void (*mic)(int mode);                    // 0 close by, 1 in the room, 2 across the room
    void (*brain)(bool xiaozhi);              // who hears, thinks and speaks
    void (*agent_held)(int i);                // an agent held down: give it its own xiaozhi agent
    void (*speaker)(bool on);                 // Bluetooth speaker page: opened / turned off
    void (*link_closed)(void);                // the linking page was closed
    void (*ruview_toggle)(void);               // switch RuView sensing on/off (never runs with Altheon's own mic/AI at the same time)
    void (*ruview_set_ip)(const char *ip);     // RuView sensing server address typed on the panel
} altheon_ui_panel_cbs_t;
void altheon_ui_panel_set_cbs(const altheon_ui_panel_cbs_t *c);
void altheon_ui_panel_toggle(void);           // any task: open, or close if open
// Linking page: a code to type on a website, and what to do. done = closes by itself.
void altheon_ui_link_page(const char *code, const char *text, bool done);
// Bluetooth speaker page: a code to scan (url "" = only text). open=false: only refresh it if it is showing.
void altheon_ui_speaker_page(const char *url, const char *text, bool open);
// A task window: a title, a few lines of text and, if qr_url is given, a code to scan with a phone
// (shopping pages). Closes by itself after two minutes, or with the PWR button or its X.
void altheon_ui_task_page(const char *title, const char *body, const char *qr_url);
void altheon_ui_listen_choice(void);          // any task: "Tap to listen | Always listen" for a few seconds

// --- Wi-Fi screen: networks in range, on-screen keyboard, phone QR codes -------
typedef struct { char ssid[33]; int rssi; bool secure, supported, saved, current; } altheon_ui_wifi_ap_t;
typedef struct {                              // called from the LVGL task: return at once
    void (*open)(bool open);                  // screen shown / closed
    void (*scan)(void);                       // -> altheon_ui_wifi_list
    void (*join)(const char *ssid, const char *pass);   // pass NULL = saved password; -> altheon_ui_wifi_result
    void (*share)(bool on);                   // Android shares its password; -> altheon_ui_wifi_qr
    void (*setup_page)(void);                 // open the setup Wi-Fi (iPhone)
} altheon_ui_wifi_cbs_t;
void altheon_ui_wifi_set_cbs(const altheon_ui_wifi_cbs_t *cbs, const char *setup_ssid, const char *setup_pass);
// Thread-safe:
void altheon_ui_setup_show(void);                 // how to join the setup Wi-Fi: a code to scan, and its password
void altheon_ui_wifi_show(void);
void altheon_ui_wifi_list(const altheon_ui_wifi_ap_t *aps, int count);   // -1 = search failed
void altheon_ui_wifi_result(bool ok, bool bad_password, const char *ssid, const char *text);
void altheon_ui_wifi_qr(const char *text);    // NULL = not available

#ifdef __cplusplus
}
#endif
