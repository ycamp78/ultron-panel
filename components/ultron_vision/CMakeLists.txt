idf_component_register(
    SRCS "ultron_vision.c" "ultron_detector_server.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_timer ultron_emergency esp_http_client json
)
