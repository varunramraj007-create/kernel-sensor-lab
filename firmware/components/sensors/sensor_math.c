#include "sensor_math.h"

#define PERCENT 100

uint8_t light_percent_from_raw(int raw)
{
    if (raw <= 0)
        return 0;
    if (raw >= ADC_RAW_MAX)
        return PERCENT;
    /* + ADC_RAW_MAX / 2 rounds to the nearest percent */
    return (uint8_t)((raw * PERCENT + ADC_RAW_MAX / 2) / ADC_RAW_MAX);
}
