idf_component_register(SRCS "sensors.c" "sensor_math.c"
                       INCLUDE_DIRS "."
                       REQUIRES ksl_proto esp_driver_gpio
                       PRIV_REQUIRES dht22 esp_adc log)
