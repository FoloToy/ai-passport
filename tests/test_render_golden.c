/* test_render_golden.c - L0 host golden render for the visual loop.
 *
 * Replays the real renderer (app_render.c, no stubs of drawing logic)
 * into a 240x320 canvas port and writes each scene as a big-endian
 * RGB565 .raw (the same canonical form tools/dump_decode.py emits from
 * a device MODP dump), so Design goldens, device dumps and host renders
 * all diff against ONE format:
 *
 *   build/host-golden/face_normal.raw      C-bright face scene
 *   build/host-golden/colorpage.raw        5-color self-test page
 *   build/host-golden/shell_status.raw     B-shell status card
 *
 * Structural asserts below are the firmware-side gate (a regression in
 * geometry, stride, byte order or palette fails here in seconds, before
 * any device is flashed); the pixel diff against the Design golden PNG
 * belongs to SDET's harness (TC-RENDER-008+, tools/dump_decode.py).
 *
 * Usage: test_render_golden [outdir]   (defaults to the current dir)
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app_render.h"
#include "render_port.h"

/* device wiring must not be pulled in on host */
const render_port_t *render_port_esp_lcd(void) { return NULL; }

#define SCREEN_W 240
#define SCREEN_H 320

/* palette mirrors app_render.c (pre-swap RGB565) */
#define COL_BG      0x0862u
#define COL_CREAM   0xF718u
#define COL_DARK    0x0000u
#define COL_STAT    0x7B5Bu

static uint16_t wire_of(uint16_t col)
{
    return (uint16_t)((col << 8) | (col >> 8));
}

static uint16_t s_canvas[SCREEN_H][SCREEN_W];   /* wire bytes as drawn  */
static uint32_t s_draws;
static bool s_in_flight;

static bool canvas_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1,
                        int16_t y1, const uint16_t *pixels)
{
    (void)ctx;
    assert(x0 >= 0 && y0 >= 0 && x1 > x0 && y1 > y0);
    assert(x1 <= SCREEN_W && y1 <= SCREEN_H);
    assert(!s_in_flight);          /* flush_wait discipline still holds */

    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            s_canvas[y][x] = pixels[(y - y0) * (x1 - x0) + (x - x0)];
        }
    }
    s_in_flight = true;
    s_draws++;
    return true;
}

static bool canvas_flush_wait(void *ctx, uint32_t timeout_ms)
{
    (void)ctx;
    (void)timeout_ms;
    s_in_flight = false;
    return true;
}

static const render_port_t s_canvas_port = {
    .draw = canvas_draw,
    .flush_wait = canvas_flush_wait,
    .ctx = NULL,
};

/* canonical artifact: big-endian RGB565 per pixel (logical colour, the
 * same byte order the ST7789 sees after our wire swap). */
static void write_raw(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    for (int y = 0; y < SCREEN_H; y++) {
        for (int x = 0; x < SCREEN_W; x++) {
            /* canvas holds WIRE (swapped) values: swap back to logical */
            uint16_t v = wire_of(s_canvas[y][x]);
            uint8_t be[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
            assert(fwrite(be, 1, 2, f) == 2);
        }
    }
    fclose(f);
    printf("golden raw written: %s\n", path);
}

static uint16_t px(int x, int y)
{
    assert(x >= 0 && x < SCREEN_W && y >= 0 && y < SCREEN_H);
    return wire_of(s_canvas[y][x]);      /* logical colour at (x, y) */
}

int main(int argc, char **argv)
{
    const char *outdir = (argc > 1) ? argv[1] : ".";
    mkdir(outdir, 0755);                 /* ok if it already exists */

    render_attach_port(&s_canvas_port);

    /* ---- scene 1: C-bright face (NORMAL, eyes open) ---------------- */
    face_ctx_t f = { FACE_NORMAL, 0, 0, 0 };
    render_face(&f);
    assert(px(120, 160) == COL_CREAM);   /* face body centre            */
    assert(px(120, 60)  == COL_BG);      /* above the body (y=80 is the
                                           * face top edge, inset ~39)    */
    assert(px(5,   5)   == COL_BG);      /* screen corners              */
    assert(px(234, 314) == COL_BG);
    assert(px(90, 145)  == COL_DARK);    /* left eye interior           */
    assert(px(150, 145) == COL_DARK);    /* right eye interior          */
    assert(px(120, 200) == COL_DARK);    /* mouth run                   */
    write_raw(outdir, "face_normal.raw");

    /* ---- scene 2: 5-color self-test page -------------------------- */
    render_colorpage();
    struct { int y; uint16_t col; const char *name; } band[] = {
        { 32,  0xF800u, "red"   }, { 96,  0x07E0u, "green" },
        { 160, 0x001Fu, "blue"  }, { 224, 0xFFFFu, "white" },
        { 288, 0x0000u, "black" },
    };
    for (size_t i = 0; i < sizeof(band) / sizeof(band[0]); i++) {
        if (px(120, band[i].y) != band[i].col) {
            fprintf(stderr, "colorpage %s band: got 0x%04x, want 0x%04x\n",
                    band[i].name, px(120, band[i].y), band[i].col);
            assert(false);
        }
        if (px(3, band[i].y) != band[i].col || px(236, band[i].y) != band[i].col) {
            fprintf(stderr, "colorpage %s band: edge pixel torn\n", band[i].name);
            assert(false);
        }
    }
    write_raw(outdir, "colorpage.raw");

    /* ---- scene 3: B-shell status card ----------------------------- */
    card_shell_t cs;
    cs_init(&cs, CARD_STATUS);
    shell_content_t c = {
        .has_postcard = false, .post = { 0 },
        .battery = 77, .ble_connected = false, .seq = 5,
        .syncing = false, .out = false,
    };
    render_shell(&cs, &c);
    assert(px(5, 5) == COL_BG);          /* shell backdrop               */
    assert(px(120, 20) != COL_BG);       /* card header painted          */
    assert(px(120, 160) != COL_BG);      /* card body painted            */
    write_raw(outdir, "shell_status.raw");

    assert(!s_in_flight);
    assert(render_draw_error_count() == 0);

    printf("test_render_golden: PASS (%u band draws, 3 scenes)\n",
           (unsigned)s_draws);
    return 0;
}
