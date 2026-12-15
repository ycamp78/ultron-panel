idf_component_register(
    SRCS "altheon_speaker.c"
    INCLUDE_DIRS "include"
    REQUIRES altheon_bsp esp_http_server esp_netif esp_timer lwip
)
