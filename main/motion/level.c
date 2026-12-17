#include "level.h"

#include <stdlib.h>

enum { ONE_G = 8192, STEADY_SAMPLES = 6, DEADBAND = 100 };

static int64_t square(int v) {
    return (int64_t)v * v;
}

static int tilt_mg(int counts) {
    if (abs(counts) <= DEADBAND) return 0;
    int mg = (abs(counts) * 1000 + ONE_G / 2) / ONE_G;
    if (mg > 1000) mg = 1000;
    return counts < 0 ? -mg : mg;
}

void level_update(level_t *s, uint32_t now_ms, const int16_t accel[3]) {
    if (s->samples && now_ms == s->last_ms) return;
    if (now_ms - s->last_ms > 300) *s = (level_t){0};

    // A tap or free fall should not move the ball. Only plausible readings
    // refresh last_ms, so a long run of bad samples also resets calibration.
    int64_t lateral = square(accel[0]) + square(accel[1]);
    int64_t magnitude = lateral + square(accel[2]);
    if (magnitude < square(6800) || magnitude > square(9600)) {
        if (!s->calibrated) s->samples = 0;
        return;
    }
    s->last_ms = now_ms;

    if (!s->calibrated) {
        // Screen up, within about 30 degrees of flat. If the grip moves,
        // use this reading as the start of a new short average.
        if (accel[2] >= 0 || lateral > square(ONE_G / 2)) {
            s->samples = 0;
            return;
        }
        for (int i = 0; i < 3; ++i) {
            if (abs(accel[i] - s->center[i]) > 450) s->samples = 0;
        }
        ++s->samples;
        for (int i = 0; i < 3; ++i) {
            s->center[i] += (accel[i] - s->center[i]) / (int)s->samples;
        }
        s->calibrated = s->samples == STEADY_SAMPLES;
        return;
    }

    // The accelerometer points opposite gravity. In portrait native +Y
    // points right and +X points up, so a ball rolls toward -Y and +X.
    for (int i = 0; i < 2; ++i) {
        int offset = accel[i] - s->center[i];
        s->filtered[i] += (offset - s->filtered[i]) / 4;
    }
    s->x_mg = tilt_mg(-s->filtered[1]);
    s->y_mg = tilt_mg(s->filtered[0]);
}
