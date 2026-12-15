#pragma once
// Host stub of waveshare/esp32_s3_touch_lcd_4b — prototypes copied from the real BSP headers.
#include "esp_err.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "lvgl.h"
#define BSP_I2S_SCLK  16
#define BSP_I2S_MCLK  5
#define BSP_I2S_LCLK  7
#define BSP_I2S_DOUT  6
#define BSP_I2S_DSIN  15
esp_err_t bsp_i2c_init(void);
lv_display_t *bsp_display_start(void);
esp_err_t bsp_display_backlight_on(void);
esp_err_t bsp_display_backlight_off(void);
esp_err_t bsp_display_brightness_set(int brightness_percent);
bool bsp_display_lock(uint32_t timeout_ms);
void bsp_display_unlock(void);
esp_err_t bsp_audio_init(const i2s_std_config_t *i2s_config);
esp_codec_dev_handle_t bsp_audio_codec_speaker_init(void);
esp_codec_dev_handle_t bsp_audio_codec_microphone_init(void);
esp_err_t bsp_audio_poweramp_enable(bool enable);

#define BSP_POWER_AMP_IO 8
typedef void *esp_io_expander_handle_t;
esp_io_expander_handle_t bsp_io_expander_init(void);
esp_err_t esp_io_expander_set_level(esp_io_expander_handle_t h, uint32_t pins, uint8_t level);
esp_err_t esp_io_expander_get_level(esp_io_expander_handle_t h, uint32_t pins, uint32_t *level); esp_err_t esp_io_expander_set_dir(esp_io_expander_handle_t h, uint32_t pins, int dir);
#define IO_EXPANDER_PIN_NUM_4 16
#define IO_EXPANDER_INPUT 0
