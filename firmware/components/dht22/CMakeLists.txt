idf_component_register(SRCS "dht22.c" "dht22_decode.c"
                       INCLUDE_DIRS "."
                       REQUIRES esp_driver_gpio
                       PRIV_REQUIRES esp_timer esp_rom freertos log)
