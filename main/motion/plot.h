#pragma once
#include <stdint.h>
#include "instrument.h"

// RGB888 palette. The painter converts once per primitive to panel byte order.
enum {
    W = 240, H = 320, ROWS = 40,
    INK = 0x0A1320, PANEL = 0x142434, LINE = 0x2D4253,
    PAPER = 0xF4F7E9, MUTED = 0x9BB5BF, MINT = 0x51E8BC,
    SUN = 0xFFC061, BLUE = 0x7FC1FF, PINK = 0xFF827F
};

typedef enum { STARTING, LIVE, MISSING, FAULT, STALE } status_t;
typedef struct {
    status_t status;
    instrument_t instrument;
    uint32_t received_ms;
} snapshot_t;

void rect(int x, int y, int w, int h, uint32_t color);
void disk(int x, int y, int radius, uint32_t color);
void text(int x, int y, int scale, uint32_t color, const char *s);
void center(int y, int scale, uint32_t color, const char *s);
void draw_instrument(const instrument_t *v, uint32_t now);
void paint(uint16_t *pixels, int y, const snapshot_t *state, int soc, uint32_t now);
