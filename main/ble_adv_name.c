/* ble_adv_name.c - see ble_adv_name.h. No ESP-IDF dependencies. */
#include "ble_adv_name.h"

#include <stdio.h>

int mochi_ble_format_adv_name(const uint8_t addr[6], char *out,
                              size_t out_len)
{
    if (out == NULL || out_len == 0) {
        return -1;
    }
    if (addr == NULL) {
        out[0] = '\0';
        return -1;
    }

    /* display-order tail: addr[1] then addr[0] (see header) */
    int n = snprintf(out, out_len, "Mochi-%02X%02X", addr[1], addr[0]);
    if (n < 0 || (size_t)n >= out_len) {
        out[0] = '\0';
        return -1;
    }
    return n;
}
