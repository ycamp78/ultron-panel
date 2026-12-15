idf_component_register(
    SRCS "altheon_gemini.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client json esp_timer
)
