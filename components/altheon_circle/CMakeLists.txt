idf_component_register(
    SRCS "altheon_circle.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls altheon_emergency esp_http_client esp_timer nvs_flash json
)
