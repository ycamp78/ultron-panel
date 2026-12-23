idf_component_register(
    SRCS "altheon_ruview.c"
    INCLUDE_DIRS "include"
    REQUIRES altheon_config esp_wifi esp_timer lwip
)
