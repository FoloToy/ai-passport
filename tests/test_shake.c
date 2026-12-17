#include "shake.h"

#include <assert.h>

static const int16_t flat[3] = {0, 0, -8192};
static const int16_t still[3] = {0, 0, 0};
static const int16_t turn[3] = {0, -120 * 64, 0};

static void quiet(shake_t *s, int samples) {
    for (int i = 0; i < samples; ++i) {
        assert(!shake_update(s, s->last_ms + 25, flat, still));
    }
}

static void test_continuous_shaking(void) {
    shake_t s = {0};
    quiet(&s, 13);
    for (int i = 0; i < 60; ++i) {
        int16_t v = i % 2 ? INT16_MIN : INT16_MAX;
        const int16_t a[] = {v, 0, -8192};
        bool fired = shake_update(&s, s.last_ms + 25, a, still);
        assert(fired == (i == 1)); // a single event despite repeated shocks
    }
    assert(s.peak_mg > 4000 && s.peak_dps == 0);
    quiet(&s, 13);
    assert(!s.armed);
    // A moderate turn restarts the quiet timer without counting as a hit.
    const int16_t moderate[] = {0, 0, 60 * 64};
    assert(!shake_update(&s, s.last_ms + 25, flat, moderate));
    quiet(&s, 13);
    assert(!s.armed);
    quiet(&s, 1);
    assert(s.armed);
    assert(!shake_update(&s, s.last_ms + 25, flat, turn));
    assert(shake_update(&s, s.last_ms + 25, flat, turn));
    assert(s.peak_mg == 0 && s.peak_dps == 120);
}

int main(void) {
    test_continuous_shaking();
    shake_t s = {0};
    assert(!shake_update(&s, 0, flat, turn));
    quiet(&s, 11);
    assert(!s.armed);
    quiet(&s, 1);
    assert(s.armed);

    // A single extreme sample, even with a duplicate, is not a shake.
    const int16_t spike[3] = {INT16_MAX, INT16_MIN, INT16_MAX};
    assert(!shake_update(&s, 325, spike, turn));
    assert(!shake_update(&s, 325, spike, turn));
    quiet(&s, 3);
    assert(!shake_update(&s, 416, flat, turn));  // first hit expired
    assert(shake_update(&s, 506, flat, (int16_t[]){INT16_MIN, 0, 0}));
    assert(!s.armed && s.peak_dps == 512);

    for (int i = 0; i < 40; ++i) {
        assert(!shake_update(&s, s.last_ms + 25, flat, turn));
    }
    quiet(&s, 13);
    assert(!s.armed);
    quiet(&s, 1);
    assert(s.armed && s.peak_dps == 512);

    // New grip after a gap. Require settling again, despite a large change.
    const int16_t upright[3] = {8192, 0, 0};
    assert(!shake_update(&s, s.last_ms + 126, upright, still));
    assert(!s.armed);
    for (int i = 0; i < 12; ++i) {
        assert(!shake_update(&s, s.last_ms + 25, upright, still));
    }
    assert(s.armed);
    assert(!shake_update(&s, s.last_ms + 25, (int16_t[]){8192, 0, 4096}, still));
    assert(shake_update(&s, s.last_ms + 25, upright, turn));
    assert(s.peak_mg == 500 && s.peak_dps == 120);

    // Acceleration alone can trigger, even across a millisecond rollover.
    s = (shake_t){0};
    assert(!shake_update(&s, UINT32_MAX - 340, flat, still));
    quiet(&s, 12);
    assert(!shake_update(&s, s.last_ms + 25, (int16_t[]){0, -2800, -8192}, still));
    assert(shake_update(&s, s.last_ms + 25, (int16_t[]){0, 2800, -8192}, still));
    assert(s.peak_mg > 340 && s.peak_dps == 0);
    return 0;
}
