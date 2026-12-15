idf_component_register(
    SRCS "altheon_net.c" "altheon_net_freespot.c"
    INCLUDE_DIRS "include"
    REQUIRES altheon_audio mbedtls esp_wifi wpa_supplicant esp_event esp_netif esp_http_client esp_http_server nvs_flash esp_timer
)
