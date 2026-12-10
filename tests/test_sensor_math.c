/*
 * test_sensor_math.c - unit tests for the ESP32 firmware's pure maths:
 * decoding the 5 bytes a DHT22 sends, and turning an ADC reading of the
 * LDR into a 0..100 % light value. No ESP32 needed.
 */
#include <stdint.h>

#include "dht22_decode.h"
#include "sensor_math.h"
#include "test_util.h"

static void test_dht22_positive(void)
{
    /* Datasheet example: humidity 65.2 %, temperature 35.1 C. */
    const uint8_t bytes[5] = { 0x02, 0x8C, 0x01, 0x5F, 0xEE };
    int32_t temp = 0, hum = 0;

    CHECK(dht22_decode(bytes, &temp, &hum) == 0);
    CHECK(hum == 6520);
    CHECK(temp == 3510);
}

static void test_dht22_negative(void)
{
    /* Bit 0x80 of the temperature's high byte means "below zero". */
    const uint8_t bytes[5] = { 0x02, 0x8C, 0x80, 0x65, 0x73 };
    int32_t temp = 0, hum = 0;

    CHECK(dht22_decode(bytes, &temp, &hum) == 0);
    CHECK(temp == -1010);
    CHECK(hum == 6520);
}

static void test_dht22_bad_checksum(void)
{
    const uint8_t bytes[5] = { 0x02, 0x8C, 0x01, 0x5F, 0xEF };
    int32_t temp = 111, hum = 222;

    CHECK(dht22_decode(bytes, &temp, &hum) == -1);
    CHECK(temp == 111);     /* outputs untouched on error */
    CHECK(hum == 222);
}

static void test_light_bounds(void)
{
    CHECK(light_percent_from_raw(0) == 0);
    CHECK(light_percent_from_raw(4095) == 100);
    CHECK(light_percent_from_raw(2048) == 50);
    CHECK(light_percent_from_raw(-5) == 0);
    CHECK(light_percent_from_raw(5000) == 100);
    CHECK(light_percent_from_raw(20) == 0);     /* 0.49 % rounds down */
    CHECK(light_percent_from_raw(21) == 1);     /* 0.51 % rounds up */
}

int main(void)
{
    printf("test_sensor_math\n");
    RUN(test_dht22_positive);
    RUN(test_dht22_negative);
    RUN(test_dht22_bad_checksum);
    RUN(test_light_bounds);
    return TEST_SUMMARY("test_sensor_math");
}
