// Replay the same snapshot for each horizontal band. No heap or full frame.
#include "plot.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static uint16_t *band;
static int first;

static uint16_t wire(uint32_t c)
{
    return __builtin_bswap16(((c >> 8) & 0xf800) | ((c >> 5) & 0x7e0) | ((c >> 3) & 31));
}

void rect(int x, int y, int w, int h, uint32_t color)
{
    int bottom = y + h < first + ROWS ? y + h : first + ROWS;
    int right = x + w < W ? x + w : W;
    if (y < first) y = first;
    if (x < 0) x = 0;
    if (x >= right || y >= bottom) return;
    uint16_t pixel = wire(color);
    for (; y < bottom; ++y) {
        uint16_t *p = band + (y - first) * W;
        for (int i = x; i < right; ++i) p[i] = pixel;
    }
}

void disk(int x, int y, int radius, uint32_t color)
{
    int top = y - radius > first ? y - radius : first;
    for (int j = top; j <= y + radius && j < first + ROWS; ++j) {
        int half = (int)sqrtf(radius * radius - (j - y) * (j - y));
        rect(x - half, j, 2 * half + 1, 1, color);
    }
}

// Five columns, least significant bit at the top.
static const char keys[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-+.%/";
static const uint8_t glyph[][5] = {
    {62,81,73,69,62},{0,66,127,64,0},{98,81,73,73,70},{34,65,73,73,54},
    {24,20,18,127,16},{39,69,69,69,57},{60,74,73,73,48},{1,113,9,5,3},
    {54,73,73,73,54},{6,73,73,41,30},
    {126,9,9,9,126},{127,73,73,73,54},{62,65,65,65,34},{127,65,65,34,28},
    {127,73,73,73,65},{127,9,9,9,1},{62,65,73,73,122},{127,8,8,8,127},
    {0,65,127,65,0},{32,64,65,63,1},{127,8,20,34,65},{127,64,64,64,64},
    {127,2,12,2,127},{127,4,8,16,127},{62,65,65,65,62},{127,9,9,9,6},
    {62,65,81,33,94},{127,9,25,41,70},{38,73,73,73,50},{1,1,127,1,1},
    {63,64,64,64,63},{31,32,64,32,31},{63,64,56,64,63},{99,20,8,20,99},
    {3,4,120,4,3},{97,81,73,69,67},
    {8,8,8,8,8},{8,8,62,8,8},{0,96,96,0,0},{99,19,8,100,99},{32,16,8,4,2}
};
_Static_assert(sizeof glyph / sizeof glyph[0] == sizeof keys - 1, "font map");

void text(int x, int y, int scale, uint32_t color, const char *s)
{
    if (y >= first + ROWS || y + 7 * scale <= first) return;
    for (; *s; ++s, x += 6 * scale) {
        const char *key = strchr(keys, *s);
        if (!key) continue;
        for (int i = 0; i < 5; ++i) {
            unsigned bits = glyph[key - keys][i];
            for (int j = 0; j < 7; ++j)
                if (bits & (1u << j)) rect(x+i*scale, y+j*scale, scale, scale, color);
        }
    }
}

void center(int y, int scale, uint32_t color, const char *s)
{
    text((W - ((int)strlen(s)*6 - 1)*scale)/2, y, scale, color, s);
}

void paint(uint16_t *pixels, int y, const snapshot_t *state, int soc, uint32_t now)
{
    band = pixels;
    first = y;
    rect(0, 0, W, H, INK);
    bool live = state->status == LIVE;
    uint32_t accent = live ? ACCENT : MUTED;
    for (int i=0; i<3; ++i) rect(19 + i*6, 22-i*4, 4, 6+i*4, accent);
    text(45, 14, 2, accent, IDENT);
    char s[12] = "--%";
    if (soc >= 0 && soc <= 100) snprintf(s, sizeof s, "%d%%", soc);
    text(222 - (int)strlen(s)*12, 14, 2, MUTED, s);
    rect(16, 40, 208, 1, LINE);
    if (live) {
        draw_instrument(&state->instrument, now);
    } else {
        disk(120, 117, 37, PANEL);
        disk(120, 117, 26, LINE);
        disk(120, 117, 24, INK);
        disk(120, 117, 9, state->status == STARTING ? MINT : SUN);
        const char *message = state->status == STARTING ? "CHECKING" :
                              state->status == MISSING ? "NO SENSOR" :
                              state->status == STALE ? "NO SAMPLES" : "I2C ERROR";
        center(179, 3, PAPER, message);
        center(219, 2, MUTED, "MOTION REQUIRED");
    }
    rect(16, 270, 208, 1, LINE);
    const char *action = live ? instruction(&state->instrument) :
                         state->status == STARTING ? "PLEASE WAIT" : "OK  RETRY";
    center(284, 2, accent, action);
}
