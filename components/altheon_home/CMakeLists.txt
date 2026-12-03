idf_component_register(
    SRCS "altheon_home.c" "altheon_home_net.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client json
)
