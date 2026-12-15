idf_component_register(
    SRCS "altheon_ui.c" "altheon_ui_wifi.c"
    INCLUDE_DIRS "include"
    REQUIRES altheon_home altheon_avatar altheon_emergency altheon_bsp lvgl__lvgl
)
