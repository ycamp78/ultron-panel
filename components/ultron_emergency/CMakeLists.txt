idf_component_register(
    SRCS
        "ultron_emergency.c"
        "ultron_responder.c"
        "ultron_notifier_caregiver.c"
        "ultron_notifier_cellular.c"
        "ultron_region.c"
    INCLUDE_DIRS "include"
    REQUIRES
mbedtls         esp_timer
        esp_http_client
        driver
)
