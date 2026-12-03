idf_component_register(
    SRCS "altheon_vision.c" "altheon_detector_server.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_timer altheon_emergency esp_http_client json
)
