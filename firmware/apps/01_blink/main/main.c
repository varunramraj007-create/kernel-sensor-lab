/*
 * 01_blink - your first ESP32 program: blink the onboard LED (GPIO2).
 *
 * app_main() is where ESP-IDF starts your code. It runs inside a FreeRTOS
 * task, so vTaskDelay() lets the CPU do other work while we wait.
 * See the messages with:  idf.py -p /dev/ttyUSB0 monitor   (Ctrl-] quits)
 */
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LED_PIN     GPIO_NUM_2
#define BLINK_MS    500

static const char *TAG = "blink";

void app_main(void)
{
    int on = 0;

    gpio_reset_pin(LED_PIN);
    gpio_set_direction(LED_PIN, GPIO_MODE_OUTPUT);
    for (;;) {
        on = !on;
        gpio_set_level(LED_PIN, on);
        ESP_LOGI(TAG, "LED %s", on ? "ON" : "OFF");
        vTaskDelay(pdMS_TO_TICKS(BLINK_MS));
    }
}
