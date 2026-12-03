idf_component_register(
    SRCS "altheon_persona.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_timer nvs_flash
    # When you wire the real wake-word engine, add: esp-sr
)
