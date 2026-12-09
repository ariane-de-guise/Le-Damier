idf_component_register(
    SRCS "partie.c"
    INCLUDE_DIRS "include"
    REQUIRES plateau
    PRIV_REQUIRES freertos esp_timer
)
