idf_component_register(SRCS "main.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES sensors ksl_proto esp_driver_gpio esp_driver_uart freertos)
