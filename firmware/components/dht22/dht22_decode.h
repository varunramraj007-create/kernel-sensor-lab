/*
 * dht22_decode.h - turn the 5 bytes a DHT22 sends into numbers.
 * Pure C, no ESP-IDF: tested on the PC by tests/test_sensor_math.c.
 */
#ifndef DHT22_DECODE_H
#define DHT22_DECODE_H

#include <stdint.h>

/*
 * bytes: humidity high, humidity low, temp high, temp low, checksum.
 * Humidity and temperature come in tenths (652 = 65.2); bit 0x80 of the
 * temperature's high byte means negative. Results are hundredths
 * (6520 = 65.20 %, -1010 = -10.10 C) to match the KSL protocol.
 * Returns 0, or -1 if the checksum is wrong (outputs are then untouched).
 */
int dht22_decode(const uint8_t bytes[5], int32_t *temp_centi_c,
                 int32_t *hum_centi_pct);

#endif /* DHT22_DECODE_H */
