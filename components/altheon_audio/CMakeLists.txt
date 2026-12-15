idf_component_register(
    SRCS "altheon_audio.c" "altheon_fx.c" "altheon_el.c" "altheon_voices.c"
    INCLUDE_DIRS "include"
    REQUIRES mbedtls esp_http_client json esp_timer altheon_gemini altheon_bsp
)
