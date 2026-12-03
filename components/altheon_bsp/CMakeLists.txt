idf_component_register(
    SRCS "altheon_bsp.c"
    INCLUDE_DIRS "include"
    REQUIRES driver
    # waveshare/esp32_s3_touch_lcd_4b (+ esp_codec_dev, esp_lvgl_port, LVGL) come
    # from idf_component.yml and are linked automatically.
)
