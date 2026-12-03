idf_component_register(
    SRCS "altheon_flight.c" "altheon_flight_net.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client json
)
