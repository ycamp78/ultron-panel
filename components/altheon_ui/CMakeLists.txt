idf_component_register(
    SRCS "altheon_ui.c" "altheon_ui_wifi.c" "altheon_ring.c" "altheon_ui_panel.c"
    INCLUDE_DIRS "include"
    REQUIRES altheon_home altheon_emergency altheon_bsp lvgl__lvgl
)
