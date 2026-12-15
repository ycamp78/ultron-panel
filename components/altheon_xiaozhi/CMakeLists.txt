idf_component_register(
    SRCS "altheon_xiaozhi.c"
    INCLUDE_DIRS "include"
    REQUIRES altheon_bsp altheon_audio json esp_http_client mbedtls nvs_flash esp_timer esp_app_format esp_hw_support
             78__esp-opus espressif__esp_websocket_client
)
