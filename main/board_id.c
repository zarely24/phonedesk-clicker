#include <stdio.h>
#include "esp_mac.h"
#include "board_id.h"

void board_id_full(char out[13])
{
    uint8_t m[6] = {0};
    esp_efuse_mac_get_default(m);
    snprintf(out, 13, "%02X%02X%02X%02X%02X%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
}

void board_id_short(char out[8])
{
    uint8_t m[6] = {0};
    esp_efuse_mac_get_default(m);
    snprintf(out, 8, "PD-%02X%02X", m[4], m[5]);
}
