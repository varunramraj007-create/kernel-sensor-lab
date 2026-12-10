#include "dht22.h"

#include "dht22_decode.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DHT22_MIN_PERIOD_US   2000000   /* datasheet: 2 s between reads */
#define DHT22_START_LOW_US    1200      /* "wake up" pulse, >= 1 ms */
#define DHT22_TIMEOUT_US      100       /* no edge for this long = error */
#define DHT22_ONE_THRESHOLD_US 40       /* high longer than this = bit 1 */
#define DHT22_BITS            40
#define DHT22_TRIES           3
#define DHT22_RETRY_DELAY_MS  100

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_last_read_us = -DHT22_MIN_PERIOD_US;
static esp_err_t s_last_err = ESP_ERR_TIMEOUT;
static int32_t s_last_temp;
static int32_t s_last_hum;

void dht22_init(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    /* Open drain: we can only pull the line low; the pull-up makes it high. */
    gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT_OD);
    gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
    gpio_set_level(pin, 1);
}

/* Wait while the line is at `level`. Returns how long (us) or -1 on timeout. */
static int wait_while(gpio_num_t pin, int level)
{
    int us = 0;

    while (gpio_get_level(pin) == level) {
        if (++us > DHT22_TIMEOUT_US)
            return -1;
        esp_rom_delay_us(1);
    }
    return us;
}

/* One complete measurement. Interrupts are off for about 5 ms. */
static esp_err_t read_once(gpio_num_t pin, uint8_t bytes[5])
{
    esp_err_t err = ESP_OK;
    int i;

    for (i = 0; i < 5; i++)
        bytes[i] = 0;

    gpio_set_level(pin, 0);                 /* "measure now" */
    esp_rom_delay_us(DHT22_START_LOW_US);

    portENTER_CRITICAL(&s_mux);             /* exact timing from here */
    gpio_set_level(pin, 1);                 /* release the line */
    if (wait_while(pin, 1) < 0 ||           /* sensor pulls low (~80 us) */
        wait_while(pin, 0) < 0 ||           /* ...then high (~80 us)     */
        wait_while(pin, 1) < 0) {
        err = ESP_ERR_TIMEOUT;
    }
    for (i = 0; i < DHT22_BITS && err == ESP_OK; i++) {
        int high;

        if (wait_while(pin, 0) < 0) {       /* every bit starts low ~50 us */
            err = ESP_ERR_TIMEOUT;
            break;
        }
        high = wait_while(pin, 1);          /* the high part is the bit */
        if (high < 0) {
            err = ESP_ERR_TIMEOUT;
            break;
        }
        bytes[i / 8] <<= 1;
        if (high > DHT22_ONE_THRESHOLD_US)
            bytes[i / 8] |= 1;
    }
    portEXIT_CRITICAL(&s_mux);
    gpio_set_level(pin, 1);
    return err;
}

esp_err_t dht22_read(gpio_num_t pin, int32_t *temp_centi_c,
                     int32_t *hum_centi_pct)
{
    int64_t now = esp_timer_get_time();
    uint8_t bytes[5];
    int attempt;

    if (now - s_last_read_us >= DHT22_MIN_PERIOD_US) {
        s_last_err = ESP_ERR_TIMEOUT;
        for (attempt = 0; attempt < DHT22_TRIES; attempt++) {
            if (attempt > 0)
                vTaskDelay(pdMS_TO_TICKS(DHT22_RETRY_DELAY_MS));
            s_last_err = read_once(pin, bytes);
            if (s_last_err == ESP_OK &&
                dht22_decode(bytes, &s_last_temp, &s_last_hum) != 0)
                s_last_err = ESP_ERR_INVALID_CRC;
            if (s_last_err == ESP_OK)
                break;
        }
        s_last_read_us = esp_timer_get_time();
    }
    if (s_last_err == ESP_OK) {
        *temp_centi_c = s_last_temp;
        *hum_centi_pct = s_last_hum;
    }
    return s_last_err;
}
