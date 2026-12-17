#include "shake.h"

#include <stdlib.h>

enum { ONE_G = 8192, ONE_DPS = 64 };

static int maximum(int a, int b) {
    return a > b ? a : b;
}

bool shake_update(shake_t *s, uint32_t now_ms, const int16_t accel[3],
                  const int16_t gyro[3]) {
    if (s->started && now_ms == s->last_ms) return false;
    if (!s->started || now_ms - s->last_ms > 125) {
        // A pause may hide a change of grip. Learn gravity again.
        for (int i = 0; i < 3; ++i) s->gravity[i] = accel[i];
        s->started = true;
        s->armed = false;
        s->pending = false;
        s->last_ms = now_ms;
        s->quiet_since_ms = now_ms;
        s->quiet_needed_ms = 300;
        return false;
    }
    s->last_ms = now_ms;

    int residual = 0, rate = 0;
    for (int i = 0; i < 3; ++i) {
        int delta = accel[i] - s->gravity[i];
        residual = maximum(residual, abs(delta));
        rate = maximum(rate, abs((int)gyro[i]));
        // Limit the slow gravity correction. Even a full-scale spike
        // leaves too little error to count as a second hit on return.
        int step = delta / 6;
        if (step > 1000) step = 1000;
        if (step < -1000) step = -1000;
        s->gravity[i] += step;
    }

    if (!s->armed) {
        if (residual > 1500 || rate > 50 * ONE_DPS) s->quiet_since_ms = now_ms;
        s->armed = now_ms - s->quiet_since_ms >= s->quiet_needed_ms;
        return false;
    }

    // Two hits in 90 ms. Either sensor may contribute either hit.
    if (now_ms - s->first_ms > 90) s->pending = false;
    if (residual < 2800 && rate < 120 * ONE_DPS) return false;
    if (!s->pending) {
        s->pending = true;
        s->first_ms = now_ms;
        s->first_accel = residual;
        s->first_gyro = rate;
        return false;
    }

    s->peak_mg = maximum(s->first_accel, residual) * 1000 / ONE_G;
    s->peak_dps = maximum(s->first_gyro, rate) / ONE_DPS;
    s->pending = false;
    s->armed = false;
    s->quiet_since_ms = now_ms;
    s->quiet_needed_ms = 350;
    return true;
}
