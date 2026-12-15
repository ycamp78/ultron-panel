// altheon_bsp.h — board bring-up for the Waveshare ESP32-S3-Touch-LCD-4B (86 box).
//
// Thin wrapper over Waveshare's OFFICIAL board support package
// (waveshare/esp32_s3_touch_lcd_4b, ESP Component Registry), so the pin map is
// Waveshare's own: ST7701 RGB panel (SPI init lines on the TCA9554 expander),
// GT911 touch, ES8311 speaker codec + ES7210 microphone ADC on one I2S bus.
//
// Call altheon_bsp_init() FIRST in app_main, before altheon_ui_init() and
// altheon_audio_init().
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

// Speaker and mic share ONE I2S bus, so they run at one rate. 24 kHz matches
// Gemini's voice output, and it accepts 24 kHz WAV.
#define ALTHEON_BSP_AUDIO_SR 24000

// Display + touch + LVGL task + backlight + both audio codecs + speaker amp.
esp_err_t altheon_bsp_init(void);

// Speaker volume 0..100.
esp_err_t altheon_bsp_set_volume(int pct);
// Backlight on/off (brightness 0..100 via set_brightness).
void      altheon_bsp_backlight(bool on);
esp_err_t altheon_bsp_set_brightness(int pct);

// LVGL is not thread safe: wrap any lv_* call made outside the LVGL task.
bool altheon_bsp_lock(uint32_t timeout_ms);
void altheon_bsp_unlock(void);

// Side buttons, short press. cb runs in a small task: hand long work to another.
typedef enum { ALTHEON_KEY_BOOT, ALTHEON_KEY_PWR } altheon_key_t;
void altheon_bsp_keys(void (*cb)(altheon_key_t k));
// Something is being played, or was half a second ago (don't listen to ourselves).
// f sees all sound first; when it returns true, another device plays it and the panel stays silent. NULL = off.
void altheon_bsp_spk_remote(bool (*f)(const void *pcm, size_t bytes));
bool altheon_bsp_spk_busy(void);

// Audio data path: 16-bit mono PCM at ALTHEON_BSP_AUDIO_SR.
// Return bytes read/written, or -1 on error.
void altheon_bsp_set_mic_gain(float db);   // 0..37.5
int altheon_bsp_mic_read(void *buf, size_t bytes);
int altheon_bsp_spk_write(const void *buf, size_t bytes);

#ifdef __cplusplus
}
#endif
