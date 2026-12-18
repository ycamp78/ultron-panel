idf_component_register(
    SRCS "altheon_photo_warp.c" "altheon_photo.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server esp_netif spiffs altheon_config
)
