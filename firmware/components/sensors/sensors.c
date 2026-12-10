#include "sensors.h"

#include "dht22.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_log.h"
#include "sensor_math.h"

#define LDR_ADC_UNIT    ADC_UNIT_1
#define LDR_ADC_CHANNEL ADC_CHANNEL_6       /* GPIO34 */

static const char *TAG = "sensors";
static adc_oneshot_unit_handle_t s_adc;

void sensors_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = { .unit_id = LDR_ADC_UNIT };
    /* 12 dB attenuation lets the ADC measure up to about 3.1 V. */
    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_12,
    };

    ESP_ERROR_CHECK(adc_oneshot_new_unit(&unit_cfg, &s_adc));
    ESP_ERROR_CHECK(adc_oneshot_config_channel(s_adc, LDR_ADC_CHANNEL, &chan_cfg));

    gpio_reset_pin(SENSOR_PIN_PIR);
    gpio_set_direction(SENSOR_PIN_PIR, GPIO_MODE_INPUT);
    gpio_set_pull_mode(SENSOR_PIN_PIR, GPIO_PULLDOWN_ONLY);

    dht22_init(SENSOR_PIN_DHT22);
}

void sensors_read(struct ksl_reading *out)
{
    int raw = 0;

    if (dht22_read(SENSOR_PIN_DHT22, &out->temp_centi_c,
                   &out->hum_centi_pct) != ESP_OK) {
        out->temp_centi_c = KSL_VALUE_NA;
        out->hum_centi_pct = KSL_VALUE_NA;
    }
    /* A value with a good checksum can still be impossible (a faulty
     * sensor). ksl_format() would refuse the whole line, so send NA. */
    if (out->temp_centi_c != KSL_VALUE_NA &&
        (out->temp_centi_c < KSL_TEMP_MIN || out->temp_centi_c > KSL_TEMP_MAX))
        out->temp_centi_c = KSL_VALUE_NA;
    if (out->hum_centi_pct != KSL_VALUE_NA &&
        (out->hum_centi_pct < KSL_HUM_MIN || out->hum_centi_pct > KSL_HUM_MAX))
        out->hum_centi_pct = KSL_VALUE_NA;
    if (adc_oneshot_read(s_adc, LDR_ADC_CHANNEL, &raw) != ESP_OK) {
        ESP_LOGW(TAG, "ADC read failed");
        raw = 0;
    }
    out->light_pct = light_percent_from_raw(raw);
    out->motion = gpio_get_level(SENSOR_PIN_PIR) ? 1 : 0;
}
