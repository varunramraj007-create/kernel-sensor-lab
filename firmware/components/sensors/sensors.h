/*
 * sensors.h - all three sensors behind one call.
 *
 *   DHT22 data  -> GPIO4   (temperature + humidity)
 *   PIR OUT     -> GPIO27  (motion: 1 = someone moved)
 *   LDR divider -> GPIO34  (ADC1 channel 6, light 0..100 %)
 */
#ifndef SENSORS_H
#define SENSORS_H

#include "driver/gpio.h"
#include "ksl_proto.h"

#define SENSOR_PIN_DHT22   GPIO_NUM_4
#define SENSOR_PIN_PIR     GPIO_NUM_27
#define SENSOR_PIN_LDR     GPIO_NUM_34     /* = ADC1 channel 6 */
#define SENSOR_PIN_LED     GPIO_NUM_2      /* onboard blue LED */

void sensors_init(void);

/*
 * Fills everything except out->seq (the caller numbers the readings).
 * A DHT22 failure gives KSL_VALUE_NA for temperature and humidity.
 */
void sensors_read(struct ksl_reading *out);

#endif /* SENSORS_H */
