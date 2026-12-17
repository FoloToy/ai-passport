#include "plot.h"
#include <math.h>
#include <stdio.h>

void accept_sample(instrument_t *v, uint32_t ms, const int16_t a[3], const int16_t w[3])
{
    (void)w;
    level_update(v, ms, a);
}

void action(instrument_t *v) { *v = (level_t){0}; }

const char *instruction(const instrument_t *v)
{
    return v->calibrated ? "OK  SET ZERO" : "HOLD FACE UP";
}

void draw_instrument(const instrument_t *v, uint32_t now)
{
    (void)now;
    const int x = 120, y = 137;
    disk(x, y, 84, LINE);
    disk(x, y, 82, PANEL);
    disk(x, y, 52, LINE);
    disk(x, y, 51, PANEL);
    rect(39, y, 163, 1, LINE);
    rect(x, 56, 1, 163, LINE);
    for (int i = -1; i <= 1; i += 2) {
        rect(x+76*i-4, y-1, 9, 3, BLUE);
        rect(x-1, y+76*i-4, 3, 9, BLUE);
    }
    disk(x, y, 18, MUTED);
    disk(x, y, 16, INK);
    if (!v->calibrated) {
        center(239, 2, SUN, "FINDING ZERO");
        return;
    }
    int r = (int)sqrtf(v->x_mg*v->x_mg + v->y_mg*v->y_mg);
    int scale = r > 350 ? r : 350;
    int bx = x + v->x_mg * 67 / scale, by = y + v->y_mg * 67 / scale;
    disk(bx, by, 14, INK);
    disk(bx, by, 12, r <= 25 ? MINT : BLUE);
    disk(bx-4, by-5, 3, PAPER);
    char s[32];
    snprintf(s, sizeof s, "X%+5d Y%+5d MG", v->x_mg, v->y_mg);
    center(239, 2, PAPER, s);
}
