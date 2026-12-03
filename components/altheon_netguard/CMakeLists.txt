idf_component_register(
    SRCS
        "altheon_netguard.c"
        "altheon_netguard_hibp.c"
        "altheon_router_homeassistant.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_timer esp_http_client mbedtls
)
