# altheon_bsp

Board layer for the **Waveshare ESP32-S3-Touch-LCD-4B**, built on Waveshare's official BSP
(`waveshare/esp32_s3_touch_lcd_4b`, pulled automatically by `idf.py build`).

- Display: ST7701 480×480 RGB (init via TCA9554 expander), backlight on GPIO4, LVGL task started.
- Touch: GT911 on the shared I2C bus (GPIO47/48).
- Audio: ES8311 speaker codec + ES7210 microphone ADC on one I2S bus at 24 kHz (`ALTHEON_BSP_AUDIO_SR`),
  speaker amplifier enabled through the expander.

API: `altheon_bsp_init()`, `altheon_bsp_mic_read()`, `altheon_bsp_spk_write()`, `altheon_bsp_set_volume()`,
`altheon_bsp_lock()/unlock()` (wrap lv_* calls made outside the LVGL task).
