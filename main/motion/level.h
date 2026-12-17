#pragma once

#include <stdbool.h>
#include <stdint.h>

// Zero-initialize on entry or to learn a new neutral grip.
typedef struct {
    bool calibrated;
    int x_mg, y_mg;  // ±1000 mg per axis, positive toward screen right and down

    unsigned samples;
    uint32_t last_ms;
    int center[3], filtered[2];
} level_t;

// Feed one fresh native XYZ sample (8192 counts/g), normally every 20–25 ms.
void level_update(level_t *s, uint32_t now_ms, const int16_t accel[3]);
