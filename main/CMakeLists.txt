idf_component_register(
    SRCS "altheon_main.c"
    INCLUDE_DIRS "."
    REQUIRES
        altheon_bsp
        altheon_emergency
        altheon_vision
        altheon_persona
        altheon_netguard
        altheon_agent
        altheon_ui
        altheon_audio
        altheon_comms
        altheon_care
        altheon_net
        altheon_bt
        altheon_glasses
        altheon_career
        altheon_circle
        altheon_config
        altheon_avatar
        altheon_flight
        altheon_home
        altheon_doorstep
        altheon_lesson
        nvs_flash
        json
)
