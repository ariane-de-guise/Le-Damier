idf_component_register(
    SRCS "leds.c" "leds_diagnostic.c"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES esp_driver_gpio freertos esp_adc
)
