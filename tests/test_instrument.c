#include "plot.h"
#include <assert.h>
#include <stdio.h>

static uint32_t render(const snapshot_t *frame, uint32_t now)
{
    static uint16_t guard[W * ROWS + 2];
    uint32_t hash = 2166136261u;
    for (int y = 0; y < H; y += ROWS) {
        guard[0] = guard[W * ROWS + 1] = 0xacdc;
        paint(guard + 1, y, frame, 100, now);
        assert(guard[0] == 0xacdc && guard[W * ROWS + 1] == 0xacdc);
        for (int j = 1; j <= W * ROWS; ++j)
            hash = (hash ^ guard[j]) * 16777619u;
    }
    return hash;
}

int main(void)
{
    snapshot_t frame = {.status = MISSING};
    uint32_t missing = render(&frame, 0);
    frame.status = FAULT;
    assert(render(&frame, 0) != missing);
    frame.status = STALE;
    assert(render(&frame, 0) != missing);
    frame.status = LIVE;
    const int16_t flat[] = {0, 0, -8192}, quiet[] = {0, 0, 0};
    for (unsigned i = 1; i <= 20; ++i)
        accept_sample(&frame.instrument, i*25, flat, quiet);
    uint32_t rest = render(&frame, 500);
    assert(rest != missing);

    const int16_t tilt[] = {800, -2000, -7900}, turn[] = {0, 12800, 0};
    for (unsigned i = 1; i <= 2; ++i)
        accept_sample(&frame.instrument, 500 + i*25, tilt, turn);
    uint32_t moved = render(&frame, 550);
    assert(moved != rest);
    action(&frame.instrument);
    assert(render(&frame, 550) != moved);
    puts("Motion rendering, unavailable states and OK action: PASS");
    return 0;
}
