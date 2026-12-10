/*
 * 02_sensors_print - read DHT22, PIR and LDR and print them every 2 s,
 * while a SECOND FreeRTOS task blinks the LED at the same time.
 * Two tasks = two independent loops that the scheduler runs "at once".
 */
#include <stdio.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sensors.h"

#define PRINT_MS        2000
#define BLINK_MS        250
#define TASK_STACK      4096
#define VALUE_TEXT_LEN  16

static const char *TAG = "sensors_print";

/* 2460 -> "24.60"; KSL_VALUE_NA -> "--" */
static const char *centi_text(int32_t v, char *buf, size_t size)
{
    int32_t a;

    if (v == KSL_VALUE_NA) {
        snprintf(buf, size, "--");
        return buf;
    }
    a = v < 0 ? -v : v;
    snprintf(buf, size, "%s%ld.%02ld", v < 0 ? "-" : "",
             (long)(a / 100), (long)(a % 100));
    return buf;
}

static void print_task(void *arg)
{
    struct ksl_reading r = { 0 };
    char t[VALUE_TEXT_LEN], h[VALUE_TEXT_LEN];

    (void)arg;
    for (;;) {
        sensors_read(&r);
        r.seq++;
        ESP_LOGI(TAG, "#%lu temp=%s C hum=%s %% light=%u %% motion=%u",
                 (unsigned long)r.seq, centi_text(r.temp_centi_c, t, sizeof(t)),
                 centi_text(r.hum_centi_pct, h, sizeof(h)), r.light_pct, r.motion);
        if (r.temp_centi_c == KSL_VALUE_NA)
            ESP_LOGW(TAG, "no DHT22 answer - check the wiring on GPIO4");
        vTaskDelay(pdMS_TO_TICKS(PRINT_MS));
    }
}

static void blink_task(void *arg)
{
    int on = 0;

    (void)arg;
    for (;;) {
        on = !on;
        gpio_set_level(SENSOR_PIN_LED, on);
        vTaskDelay(pdMS_TO_TICKS(BLINK_MS));
    }
}

void app_main(void)
{
    gpio_reset_pin(SENSOR_PIN_LED);
    gpio_set_direction(SENSOR_PIN_LED, GPIO_MODE_OUTPUT);
    sensors_init();
    xTaskCreate(print_task, "print", TASK_STACK, NULL, 5, NULL);
    xTaskCreate(blink_task, "blink", TASK_STACK, NULL, 4, NULL);
}
