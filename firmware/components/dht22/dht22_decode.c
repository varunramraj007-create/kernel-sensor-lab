#include "dht22_decode.h"

#define DHT22_TEMP_SIGN 0x80

int dht22_decode(const uint8_t bytes[5], int32_t *temp_centi_c,
                 int32_t *hum_centi_pct)
{
    uint8_t sum = (uint8_t)(bytes[0] + bytes[1] + bytes[2] + bytes[3]);
    int32_t hum_tenths;
    int32_t temp_tenths;

    if (sum != bytes[4])
        return -1;      /* a bit got lost on the wire */

    hum_tenths = ((int32_t)bytes[0] << 8) | bytes[1];
    temp_tenths = ((int32_t)(bytes[2] & ~DHT22_TEMP_SIGN & 0xFF) << 8) | bytes[3];
    if (bytes[2] & DHT22_TEMP_SIGN)
        temp_tenths = -temp_tenths;

    *hum_centi_pct = hum_tenths * 10;
    *temp_centi_c = temp_tenths * 10;
    return 0;
}
