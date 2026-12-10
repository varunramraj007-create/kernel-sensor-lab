/*
 * dht22.h - read a DHT22 (AM2302) temperature/humidity sensor.
 *
 * The DHT22 uses ONE data wire for both directions. The ESP32 pulls it low
 * to say "measure now", then the sensor answers with 40 bits where the
 * length of each high pulse means 0 (~27 us) or 1 (~70 us).
 */
#ifndef DHT22_H
#define DHT22_H

#include <stdint.h>

#include "driver/gpio.h"
#include "esp_err.h"

/* Call once at start-up. */
void dht22_init(gpio_num_t pin);

/*
 * Values in hundredths (2460 = 24.60 C, 5830 = 58.30 %).
 * Tries up to 3 times. The sensor needs 2 s between measurements, so a
 * call that comes sooner gets the previous result again.
 * Returns ESP_OK, ESP_ERR_TIMEOUT (no answer: wiring?) or
 * ESP_ERR_INVALID_CRC (damaged answer).
 */
esp_err_t dht22_read(gpio_num_t pin, int32_t *temp_centi_c,
                     int32_t *hum_centi_pct);

#endif /* DHT22_H */
