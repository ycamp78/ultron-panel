idf_component_register(
    SRCS "ultron_net.c" "ultron_net_freespot.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_wifi esp_event esp_netif esp_http_client esp_http_server nvs_flash esp_timer
)
