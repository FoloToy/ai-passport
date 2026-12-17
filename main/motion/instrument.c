#include "plot.h"
#include "bsp_motion.h"
#include <stdio.h>
#include <stdlib.h>

void accept_sample(instrument_t *v, uint32_t ms, const int16_t a[3], const int16_t w[3])
{
    (void)ms;
    if (v->frozen) return;
    for (int i = 0; i < 3; ++i) {
        v->mg[i] = (int)a[i] * 1000 / BSP_MOTION_COUNTS_PER_G;
        v->dps[i] = w[i] / BSP_MOTION_COUNTS_PER_DPS;
    }
}

void action(instrument_t *v) { v->frozen = !v->frozen; }

const char *instruction(const instrument_t *v)
{
    return v->frozen ? "OK  RESUME" : "OK  FREEZE";
}

static void axes(int y, const int value[3], int range)
{
    const uint32_t colors[] = {MINT, BLUE, SUN};
    const char *label[] = {"X", "Y", "Z"};
    rect(12, y-6, 216, 75, PANEL);
    for (int i = 0; i < 3; ++i, y += 23) {
        text(20, y, 2, colors[i], label[i]);
        rect(38, y+5, 102, 4, LINE);
        int len = value[i]*50 / range;
        if (len > 50) len = 50;
        if (len < -50) len = -50;
        rect(len < 0 ? 89+len : 89, y+3, abs(len), 8, colors[i]);
        rect(88, y, 2, 14, MUTED);
        char s[16];
        snprintf(s, sizeof s, "%+5d", value[i]);
        text(158, y, 2, PAPER, s);
    }
}

void draw_instrument(const instrument_t *v, uint32_t now)
{
    (void)now;
    text(16, 52, 2, MUTED, "ACCEL  MG");
    text(172, 52, 2, v->frozen ? SUN : MINT, v->frozen ? "HOLD" : "LIVE");
    axes(80, v->mg, 4000);
    text(16, 160, 2, MUTED, "GYRO   DEG/S");
    axes(188, v->dps, 512);
}
