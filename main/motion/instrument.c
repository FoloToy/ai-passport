#include "plot.h"
#include <stdio.h>

void accept_sample(instrument_t *v, uint32_t ms, const int16_t a[3], const int16_t w[3])
{
    if (shake_update(&v->detector, ms, a, w)) {
        if (v->count < 9999) ++v->count;
        v->hit_ms = ms;
    }
}

void action(instrument_t *v) { *v = (instrument_t){0}; }

const char *instruction(const instrument_t *v)
{
    (void)v;
    return "OK  RESET";
}

void draw_instrument(const instrument_t *v, uint32_t now)
{
    char s[24];
    uint32_t age = now - v->hit_ms;
    bool hit = v->count && age < 320;
    uint32_t color = hit ? SUN : v->detector.armed ? MINT : MUTED;
    center(55, 2, color, hit ? "SHAKE +1" : v->detector.armed ? "READY" : "HOLD STILL");
    if (hit) {
        int radius = 53 + (int)age/16;
        disk(120, 143, radius, SUN);
        disk(120, 143, radius-2, INK);
    }
    disk(120, 143, 54, LINE);
    disk(120, 143, 52, PANEL);
    snprintf(s, sizeof s, "%u", v->count);
    int scale = v->count < 10 ? 9 : v->count < 100 ? 7 : v->count < 1000 ? 5 : 4;
    center(143 - scale*7/2, scale, PAPER, s);
    text(19, 220, 2, MUTED, "PEAK MG");
    text(130, 220, 2, MUTED, "DEG/S");
    snprintf(s, sizeof s, "%d", v->detector.peak_mg);
    text(19, 243, 2, SUN, s);
    snprintf(s, sizeof s, "%d", v->detector.peak_dps);
    text(130, 243, 2, BLUE, s);
}
