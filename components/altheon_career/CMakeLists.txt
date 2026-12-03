idf_component_register(
    SRCS "altheon_career.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client nvs_flash json
)
