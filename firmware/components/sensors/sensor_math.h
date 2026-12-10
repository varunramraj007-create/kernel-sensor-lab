/*
 * sensor_math.h - pure maths for the sensors (tested on the PC).
 */
#ifndef SENSOR_MATH_H
#define SENSOR_MATH_H

#include <stdint.h>

#define ADC_RAW_MAX 4095    /* the ESP32 ADC gives 12-bit values */

/*
 * LDR wiring: 3V3 - LDR - GPIO34 - 10k - GND. More light -> lower LDR
 * resistance -> higher voltage -> higher raw value.
 * 0..4095 -> 0..100 % (rounded); values outside are clamped.
 */
uint8_t light_percent_from_raw(int raw);

#endif /* SENSOR_MATH_H */
