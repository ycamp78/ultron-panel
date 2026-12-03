idf_component_register(
    SRCS
        "altheon_emergency.c"
        "altheon_responder.c"
        "altheon_notifier_caregiver.c"
        "altheon_notifier_cellular.c"
        "altheon_region.c"
    INCLUDE_DIRS "include"
    REQUIRES
mbedtls         esp_timer
        esp_http_client
        driver
)
