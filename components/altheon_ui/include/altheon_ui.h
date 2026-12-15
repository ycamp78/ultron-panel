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

// Tap-to-talk: called (from the LVGL task) when someone taps the orb.
// Works without a wake-word model; keep the callback short (start listening).
void altheon_ui_set_talk_cb(void (*cb)(void *ctx), void *ctx);
// Long-press the orb (about 2 s): reopen the "Altheon-Setup" page.
void altheon_ui_set_setup_cb(void (*cb)(void *ctx), void *ctx);

// Apply any queued updates. Call from the LVGL task loop (e.g. each frame).
void altheon_ui_tick(void);

// --- all thread-safe (enqueue) ---
void altheon_ui_set_status(altheon_ui_status_t s);
void altheon_ui_set_skin(const char *skin_key);     // persona skin / color theme
void altheon_ui_set_persona_name(const char *name);
// Living avatar: show `skin` (see ALTHEON_SKINS) for `character` ("bob"...).
void altheon_ui_set_avatar(const char *skin, const char *character);
// Home backdrop: a 480x480 JPEG of your home (blurred, people-free) behind the
// avatar. Takes ownership of jpg (malloc'd); NULL = plain background.
void altheon_ui_set_backdrop(uint8_t *jpg, size_t len);
// Home page devices strip: heaters (tap = on/off, -/+ = temperature) and every
// wireless device that is connected. Replaces the whole list; any task.
#include "altheon_home.h"
void altheon_ui_set_devices(const altheon_home_item_t *items, int count);
// Tap on a device tile: action "toggle", or "set" with the new temperature.
void altheon_ui_set_device_cb(void (*cb)(const char *entity, const char *action, float value, void *ctx), void *ctx);
// Speaker loudness 0..1 while talking: moves the avatar's mouth.
void altheon_ui_set_mouth_level(float level);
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
void altheon_ui_wifi_show(void);
void altheon_ui_wifi_list(const altheon_ui_wifi_ap_t *aps, int count);   // -1 = search failed
void altheon_ui_wifi_result(bool ok, bool bad_password, const char *ssid, const char *text);
void altheon_ui_wifi_qr(const char *text);    // NULL = not available

#ifdef __cplusplus
}
#endif
