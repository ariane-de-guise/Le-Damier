idf_component_register(
    SRCS "plateau.c" "plateau_noms.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_gpio freertos
)
