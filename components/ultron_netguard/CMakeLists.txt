idf_component_register(
    SRCS
        "ultron_netguard.c"
        "ultron_netguard_hibp.c"
        "ultron_router_homeassistant.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_timer esp_http_client mbedtls
)
