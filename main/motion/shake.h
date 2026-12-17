#pragma once

#include <stdbool.h>
#include <stdint.h>

// Zero-initialize on entry. Peaks are the largest absolute axis values
// from the two readings that confirmed the last shake.
typedef struct {
    bool armed;
    int peak_mg, peak_dps;

    bool started, pending;
    uint32_t last_ms, quiet_since_ms, quiet_needed_ms, first_ms;
    int gravity[3], first_accel, first_gyro;
} shake_t;

// Feed one fresh native XYZ sample (8192 counts/g and 64 counts per degree/s).
// True only once per shake. Keep sampling while disarmed to detect quiet.
bool shake_update(shake_t *s, uint32_t now_ms, const int16_t accel[3],
                  const int16_t gyro[3]);
