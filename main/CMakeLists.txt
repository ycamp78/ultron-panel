idf_component_register(
    SRCS "ultron_main.c"
    INCLUDE_DIRS "."
    REQUIRES
        ultron_bsp
        ultron_emergency
        ultron_vision
        ultron_persona
        ultron_netguard
        ultron_agent
        ultron_ui
        ultron_audio
        ultron_comms
        ultron_care
        ultron_net
        ultron_bt
        ultron_glasses
        ultron_career
        ultron_circle
        ultron_config
        ultron_avatar
        nvs_flash
        json
)
