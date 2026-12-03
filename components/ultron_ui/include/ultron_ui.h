// ultron_ui.h — LVGL UI for the 480x480 panel.
//
// Thread-safety: LVGL is not thread-safe. These functions are called from many
// tasks (emergency, persona, agent), so they ENQUEUE commands; call
// ultron_ui_tick() from your LVGL task to apply them on the LVGL thread.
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
    ULTRON_UI_IDLE = 0,
    ULTRON_UI_LISTENING,
    ULTRON_UI_THINKING,
    ULTRON_UI_SPEAKING,
} ultron_ui_status_t;

// Build the UI on the current LVGL display. Call after lv_init + driver setup.
esp_err_t ultron_ui_init(void);

// Tap-to-talk: called (from the LVGL task) when someone taps the orb.
// Works without a wake-word model; keep the callback short (start listening).
void ultron_ui_set_talk_cb(void (*cb)(void *ctx), void *ctx);
// Long-press the orb (about 2 s): reopen the "Ultron-Setup" page.
void ultron_ui_set_setup_cb(void (*cb)(void *ctx), void *ctx);

// Apply any queued updates. Call from the LVGL task loop (e.g. each frame).
void ultron_ui_tick(void);

// --- all thread-safe (enqueue) ---
void ultron_ui_set_status(ultron_ui_status_t s);
void ultron_ui_set_skin(const char *skin_key);     // persona skin / color theme
void ultron_ui_set_persona_name(const char *name);
// Living avatar: show `skin` (see ULTRON_SKINS) for `character` ("bob"...).
void ultron_ui_set_avatar(const char *skin, const char *character);
// Speaker loudness 0..1 while talking: moves the avatar's mouth.
void ultron_ui_set_mouth_level(float level);
// Show the active language; rtl=true for Arabic (mirrored layout).
void ultron_ui_set_language(const char *lang_name, bool rtl);
void ultron_ui_show_message(const char *text);     // conversation line

// Emergency overlay: phase = "verify"|"countdown"|"escalating"|"idle".
// Shows a big CANCEL button that calls ultron_emergency_cancel().
void ultron_ui_emergency(const char *phase, int seconds_left);

// Pairing overlay: shows the relay URL + a big pairing code for the phone app.
// Pass code=NULL (or "") to hide it.
void ultron_ui_show_pairing(const char *relay_url, const char *code);

// Small connectivity line, e.g. "Online"/"Hotel portal — finish login"/"Offline".
void ultron_ui_set_net(const char *status);

#ifdef __cplusplus
}
#endif
