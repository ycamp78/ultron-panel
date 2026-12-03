idf_component_register(
    SRCS "ultron_circle.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls ultron_emergency esp_http_client esp_timer nvs_flash json
)
