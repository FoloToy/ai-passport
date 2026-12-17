#include "level.h"

#include <assert.h>

static void hold(level_t *s, int n, int16_t x, int16_t y, int16_t z) {
    const int16_t accel[3] = {x, y, z};
    for (int i = 0; i < n; ++i) level_update(s, s->last_ms + 25, accel);
}

static void test_recenter(void) {
    level_t s = {0};
    hold(&s, 6, 0, 0, -8192);
    hold(&s, 30, 1024, -2048, -7866);
    assert(s.x_mg == 250 && s.y_mg == 125);

    // Reset while tilted. The old grip must not influence the new zero.
    s = (level_t){0};
    const int16_t grip[] = {1024, -2048, -7866};
    level_update(&s, UINT32_MAX - 60, grip);
    hold(&s, 4, grip[0], grip[1], grip[2]);  // clock wraps during calibration
    assert(!s.calibrated && s.x_mg == 0 && s.y_mg == 0);
    hold(&s, 8, grip[0], grip[1], grip[2]);
    assert(s.calibrated && s.x_mg == 0 && s.y_mg == 0);
    hold(&s, 30, 0, 0, -8192);
    assert(s.x_mg == -250 && s.y_mg == -125);
}

static void test_shocks(void) {
    level_t s = {0};
    hold(&s, 6, 0, 0, -8192);
    hold(&s, 30, 0, -2048, -7932);
    uint32_t start = s.last_ms;
    for (int i = 1; i <= 12; ++i) {
        int16_t v = i % 2 ? INT16_MIN : INT16_MAX;
        level_update(&s, start + (uint32_t)i * 25, (int16_t[]){v, v, v});
        assert(s.calibrated && s.x_mg == 250 && s.y_mg == 0);
    }
    // Invalid samples cannot keep an old reading alive indefinitely.
    level_update(&s, start + 301, (int16_t[]){0, 0, 0});
    assert(!s.calibrated && s.x_mg == 0 && s.y_mg == 0);
}

int main(void) {
    test_recenter();
    test_shocks();
    level_t s = {0};
    hold(&s, 10, 8192, 0, 0);   // upright
    hold(&s, 10, 0, 0, 8192);   // face down
    hold(&s, 10, 0, 6000, -5600);
    assert(!s.calibrated);
    hold(&s, 5, 0, 0, -8192);
    hold(&s, 5, 800, -500, -8150);  // movement restarts the average
    level_update(&s, s.last_ms, (int16_t[]){800, -500, -8150});
    assert(!s.calibrated);
    hold(&s, 1, 800, -500, -8150);
    assert(s.calibrated && s.x_mg == 0 && s.y_mg == 0);

    hold(&s, 20, 880, -580, -8150); // slight hand tremor
    assert(s.x_mg == 0 && s.y_mg == 0);
    hold(&s, 1, 800, -2548, -7750);
    assert(s.x_mg > 0 && s.x_mg < 250 && s.y_mg == 0);
    hold(&s, 30, 800, -2548, -7750);
    assert(s.x_mg == 250 && s.y_mg == 0);
    hold(&s, 1, 0, 0, 0);
    assert(s.x_mg == 250 && s.y_mg == 0);
    hold(&s, 30, 2848, 1548, -7520);
    assert(s.x_mg == -250 && s.y_mg == 250);
    hold(&s, 30, -8192, 0, 0);
    assert(s.y_mg == -1000);
    hold(&s, 30, 800, -500, -8150);
    assert(s.x_mg == 0 && s.y_mg == 0);

    hold(&s, 8, 0, 8192, 0);
    level_update(&s, s.last_ms + 301, (int16_t[]){0, 0, -8192});
    assert(!s.calibrated && s.x_mg == 0 && s.y_mg == 0);
    hold(&s, 5, 0, 0, -8192);
    assert(s.calibrated);
    return 0;
}
