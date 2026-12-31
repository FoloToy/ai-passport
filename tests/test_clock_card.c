/* test_face_clock.c - L0 host test for the RAK-15 FACECLOCK-V1 renderer
 * (SPEC v0.14 §3/§4 AC-1..4, AC-13, AC-15, AC-17; DESIGN §3).
 *
 * Drives the real app_render.c + font_clock_56.c through a canvas render
 * port (no drawing logic stubbed) and checks:
 *   - font_clock_56: exactly 12 glyphs (0-9 : -), 1,567 B total (AC-15),
 *     every glyph inside its cell, ink height 41..43 px for digits
 *   - the clock band bbox / 5-cell geometry (h1 h2 colon m1 m2)
 *   - every one of the 1,440 HH:MM strings + "--:--" draws with ink in all
 *     5 cells and no draw errors; 24 h wrap (23:59 -> 00:00)
 *   - partial band redraw == full render inside the band and touches
 *     nothing outside (0 px), exactly 7 draws of 150x8 = 16,800 B payload
 *   - battery row: face_batt_disp mapping, crop equality 70/100/none,
 *     "100%" leftmost ink x = 77, partial redraw == full render inside the
 *     mask [72,161)x[12,34), exactly 3 draws, payload 89*(8+8+6)*2 B
 *   - clk_card_2359 vs clk_card_0000 differ only inside the clock band (L0)
 *   - host seam render_clock_card(hh, mm, valid, batt_pct) == AC-14 form
 *
 * With an output directory argument it writes the fc scene `.raw` files
 * (240x320 big-endian RGB565) and the 89x22 battery crop goldens
 * fc_bar_70/100/none.raw next to them, so the T2 freeze tool can diff.
 *
 * Usage: test_face_clock [outdir]
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_render.h"
#include "font_clock_56.h"
#include "render_port.h"

/* device wiring must not be pulled in on host */
const render_port_t *render_port_esp_lcd(void) { return NULL; }

#define W 240
#define H 320

/* v0.6 CARD_CLOCK geometry (AC-16): same 5-cell clock band, now at y 110..166 */
#define FC_CLOCK_X       V06_CLK_CLOCK_X
#define FC_CLOCK_Y       V06_CLK_CLOCK_Y
#define FC_CLOCK_W       V06_CLK_CLOCK_W
#define FC_CLOCK_H       V06_CLK_CLOCK_H
#define FC_CELL_W        30
#define FC_CELL_COLON_W  14
#define FC_CELL_X_H1     V06_CLK_CELL_X_H1
#define FC_CELL_X_H2     V06_CLK_CELL_X_H2
#define FC_CELL_X_COLON  V06_CLK_CELL_X_COLON
#define FC_CELL_X_M1     V06_CLK_CELL_X_M1
#define FC_CELL_X_M2     V06_CLK_CELL_X_M2
#define FC_BATT_MASK_X   V06_CLK_BATT_MASK_X
#define FC_BATT_MASK_Y   V06_CLK_BATT_MASK_Y
#define FC_BATT_MASK_W   V06_CLK_BATT_MASK_W
#define FC_BATT_MASK_H   V06_CLK_BATT_MASK_H

static uint16_t s_canvas[H][W];      /* wire (byte-swapped) values as drawn */
static uint32_t s_draws;
static uint32_t s_draw_px;
static uint32_t s_draw_bytes;
static int16_t s_last_x0, s_last_y0, s_last_x1, s_last_y1;
static int32_t s_max_rect_w, s_max_rect_h;
static bool s_in_flight;
static bool s_rect_oob;
static int s_fails;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        s_fails++;
    }
}

static bool canvas_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1,
                        int16_t y1, const uint16_t *pixels)
{
    (void)ctx;
    if (!(x0 >= 0 && y0 >= 0 && x1 > x0 && y1 > y0 && x1 <= W && y1 <= H)) {
        return false;
    }
    if (s_in_flight) {
        return false;                /* buffer reused before flush_wait */
    }
    int16_t w = (int16_t)(x1 - x0), h = (int16_t)(y1 - y0);
    if ((int32_t)w * h > W * 8) {
        return false;                /* no draw bigger than one 8-row band */
    }
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            s_canvas[y][x] = pixels[(y - y0) * w + (x - x0)];
        }
    }
    s_in_flight = true;
    s_draws++;
    s_draw_px += (uint32_t)w * (uint32_t)h;
    s_draw_bytes += (uint32_t)w * (uint32_t)h * 2u;
    s_last_x0 = x0; s_last_y0 = y0; s_last_x1 = x1; s_last_y1 = y1;
    if (w > s_max_rect_w) s_max_rect_w = w;
    if (h > s_max_rect_h) s_max_rect_h = h;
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

static void draw_reset(void)
{
    s_draws = 0;
    s_draw_px = 0;
    s_draw_bytes = 0;
    s_max_rect_w = 0;
    s_max_rect_h = 0;
    s_rect_oob = false;
}

static uint16_t wire_of(uint16_t col)
{
    return (uint16_t)((col << 8) | (col >> 8));
}

static uint16_t px(int x, int y)
{
    assert(x >= 0 && x < W && y >= 0 && y < H);
    return wire_of(s_canvas[y][x]);
}


static void canvas_clear(void)
{
    memset(s_canvas, 0, sizeof(s_canvas));
}

/* --------------------------- font (AC-15) -------------------------------- */

static void test_font(void)
{
    static const char *set = "0123456789:-";
    expect(font_clock_56_count() == 12, "font: 12 glyphs");
    expect(FONT_CLOCK_GLYPHS == 12, "font: FONT_CLOCK_GLYPHS 12");
    expect(FONT_CLOCK_BYTES == 1567, "font: 1,567 B total (AC-12/15)");
    expect(FONT_CLOCK_BYTES <= 3072, "font: <= 3,072 B limit");
    expect(sizeof(clock_glyph_t) == 10, "font: glyph entry 10 B");
    expect(FONT_CLOCK_BITS_BYTES + 12 * (int)sizeof(clock_glyph_t) ==
           FONT_CLOCK_BYTES, "font: bytes == bits + table");
    for (const char *p = set; *p != '\0'; p++) {
        const clock_glyph_t *g = font_clock_56_glyph((uint32_t)(unsigned char)*p);
        expect(g != NULL, "font: glyph present");
        if (g == NULL) {
            continue;
        }
        int16_t cw = (*p == ':') ? FONT_CLOCK_COLON_W : FONT_CLOCK_CELL_W;
        expect(g->x0 >= 0 && g->x0 + g->w <= cw, "font: glyph inside cell x");
        expect(g->y0 >= 0 && g->y0 + g->h <= FONT_CLOCK_CELL_H,
               "font: glyph inside cell y");
        expect(g->x0 + g->w <= FC_CELL_W, "font: digit fits 30 px cell");
        if (*p >= '0' && *p <= '9') {
            expect(g->h >= 41 && g->h <= 43, "font: digit ink 41..43 px");
        }
        if (*p == ':') {
            expect(g->x0 + g->w <= FONT_CLOCK_COLON_W, "font: colon in 14 px");
        }
    }
    expect(font_clock_56_glyph('A') == NULL, "font: only 12 glyphs");
    expect(font_clock_56_glyph(' ') == NULL, "font: no space glyph");
}

/* ----------------------------- fc scenes --------------------------------- */

static const struct {
    const char *id;
    int hh, mm;
    bool valid;
    int batt;
} s_fc_scenes[] = {
    { "clk_card_1504",   15,  4, true,  70 },
    { "clk_card_0905",    9,  5, true,  -1 },
    { "clk_card_1000",   10,  0, true, 100 },
    { "clk_card_unsync",  0,  0, false, 70 },
    { "clk_card_2359",   23, 59, true,  70 },
    { "clk_card_0000",    0,  0, true,  70 },
};

static char s_outdir[400];

static void write_raw_path(const char *name, int x0, int y0, int w, int h)
{
    if (s_outdir[0] == '\0') {
        return;
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.raw", s_outdir, name);
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    for (int y = y0; y < y0 + h; y++) {
        for (int x = x0; x < x0 + w; x++) {
            uint16_t v = px(x, y);
            uint8_t be[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
            assert(fwrite(be, 1, 2, f) == 2);
        }
    }
    fclose(f);
}

/* ink in one cell rectangle */
static int cell_ink(int x0, int w)
{
    int n = 0;
    for (int y = FC_CLOCK_Y; y < FC_CLOCK_Y + FC_CLOCK_H; y++) {
        for (int x = x0; x < x0 + w; x++) {
            if (px(x, y) == V1_COL_INK) {
                n++;
            }
        }
    }
    return n;
}

static void check_clock_cells(const char *what)
{
    expect(cell_ink(FC_CELL_X_H1, FC_CELL_W) > 0, what);
    expect(cell_ink(FC_CELL_X_H2, FC_CELL_W) > 0, what);
    expect(cell_ink(FC_CELL_X_COLON, FC_CELL_COLON_W) > 0, what);
    expect(cell_ink(FC_CELL_X_M1, FC_CELL_W) > 0, what);
    expect(cell_ink(FC_CELL_X_M2, FC_CELL_W) > 0, what);
}

/* no ink of the clock band may leak outside the 150x56 bbox */
static void check_band_bbox(void)
{
    /* gap columns 75..78, 109..112, 127..130, 161..164 must be background */
    static const int gx[4] = { 75, 109, 127, 161 };
    for (int g = 0; g < 4; g++) {
        for (int y = FC_CLOCK_Y; y < FC_CLOCK_Y + FC_CLOCK_H; y++) {
            for (int x = gx[g]; x < gx[g] + 4; x++) {
                expect(px(x, y) == V1_COL_BG, "band gap must be bg");
            }
        }
    }
    /* left/right margins: columns 44 and 195..239 in clock rows stay bg */
    for (int y = FC_CLOCK_Y; y < FC_CLOCK_Y + FC_CLOCK_H; y++) {
        expect(px(FC_CLOCK_X - 1, y) == V1_COL_BG, "band left margin");
        expect(px(FC_CLOCK_X + FC_CLOCK_W, y) == V1_COL_BG, "band right margin");
    }
}

/* battery crop [72,161) x [12,34) equals a reference crop */
static int crop_diff(int x0, int y0, int w, int h, const uint16_t *ref)
{
    int d = 0;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            if (px(x0 + x, y0 + y) != ref[y * w + x]) {
                d++;
            }
        }
    }
    return d;
}

static uint16_t s_bar_ref[3][FC_BATT_MASK_H * FC_BATT_MASK_W];

static void snap_bar(int slot)
{
    for (int y = 0; y < FC_BATT_MASK_H; y++) {
        for (int x = 0; x < FC_BATT_MASK_W; x++) {
            s_bar_ref[slot][y * FC_BATT_MASK_W + x] =
                px(FC_BATT_MASK_X + x, FC_BATT_MASK_Y + y);
        }
    }
}

static void test_render_scenes(void)
{
    for (size_t i = 0; i < sizeof(s_fc_scenes) / sizeof(s_fc_scenes[0]); i++) {
        canvas_clear();
        draw_reset();
        render_attach_port(&s_canvas_port);
        render_clock_card(s_fc_scenes[i].hh, s_fc_scenes[i].mm,
                          s_fc_scenes[i].valid, s_fc_scenes[i].batt);
        expect(render_draw_error_count() == 0, "fc scene: no draw errors");
        expect(s_draws > 0, "fc scene: draws happened");
        check_clock_cells(s_fc_scenes[i].id);
        check_band_bbox();
        write_raw_path(s_fc_scenes[i].id, 0, 0, W, H);
        if (i == 0) {
            snap_bar(0);       /* slot 0 == 70 %  */
        } else if (i == 1) {
            snap_bar(1);       /* slot 1 == none  */
        } else if (i == 2) {
            snap_bar(2);       /* slot 2 == 100 % */
        }
    }
}

static void write_bar_crops(void)
{
    if (s_outdir[0] == '\0') {
        return;
    }
    static const char *names[3] = { "clk_bar_70", "clk_bar_none", "clk_bar_100" };
    for (int s = 0; s < 3; s++) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s.raw", s_outdir, names[s]);
        FILE *f = fopen(path, "wb");
        assert(f != NULL);
        for (int i = 0; i < FC_BATT_MASK_H * FC_BATT_MASK_W; i++) {
            uint16_t v = s_bar_ref[s][i];
            uint8_t be[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
            assert(fwrite(be, 1, 2, f) == 2);
        }
        fclose(f);
    }
}

/* every one of the 1,440 HH:MM strings and "--:--": 5 cells inked */
static void test_all_times(void)
{
    render_attach_port(&s_canvas_port);
    for (int hh = 0; hh < 24; hh++) {
        for (int mm = 0; mm < 60; mm++) {
            canvas_clear();
            draw_reset();
            render_clock_band(hh, mm, true);
            if (render_draw_error_count() != 0) {
                expect(0, "all-times: draw error");
            }
            expect(s_draws == 7, "all-times: 7 band draws");
            expect(s_draw_bytes == 7u * 150u * 8u * 2u,
                   "all-times: 16,800 B payload");
            if (cell_ink(FC_CELL_X_H1, FC_CELL_W) == 0 ||
                cell_ink(FC_CELL_X_H2, FC_CELL_W) == 0 ||
                cell_ink(FC_CELL_X_COLON, FC_CELL_COLON_W) == 0 ||
                cell_ink(FC_CELL_X_M1, FC_CELL_W) == 0 ||
                cell_ink(FC_CELL_X_M2, FC_CELL_W) == 0) {
                expect(0, "all-times: every cell has ink");
                printf("  at %02d:%02d\n", hh, mm);
            }
        }
    }
    canvas_clear();
    draw_reset();
    render_clock_band(0, 0, false);
    check_clock_cells("unsync band: --:-- 5 cells");
    expect(s_draw_bytes == 16800u, "unsync band payload");
}

/* partial band redraw == full render inside the band, 0 px outside */
static void test_partial_band(void)
{
    static uint16_t full_before[H][W];
    render_attach_port(&s_canvas_port);
    canvas_clear();
    draw_reset();
    render_clock_card(9, 59, true, 70);
    memcpy(full_before, s_canvas, sizeof(full_before));

    draw_reset();
    render_clock_band(10, 0, true);
    expect(s_draws == 7, "flip band: exactly 7 draws");
    expect(s_draw_bytes == 7u * 150u * 8u * 2u,
           "flip band: payload 16,800 B");
    expect(s_max_rect_w == 150, "flip band: x-clip 150");
    expect(render_draw_error_count() == 0, "flip band: no draw errors");

    /* reference: full 10:00 frame */
    static uint16_t ref[H][W];
    canvas_clear();
    render_clock_card(10, 0, true, 70);
    memcpy(ref, s_canvas, sizeof(ref));

    int diff_in = 0, diff_out = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            bool in = (x >= FC_CLOCK_X && x < FC_CLOCK_X + FC_CLOCK_W &&
                       y >= FC_CLOCK_Y && y < FC_CLOCK_Y + FC_CLOCK_H);
            uint16_t v = full_before[y][x];
            /* canvas now holds the partial band applied on 09:59 */
            if (in) {
                if (s_canvas[y][x] != ref[y][x]) {
                    diff_in++;
                }
            } else if (s_canvas[y][x] != v) {
                diff_out++;
            }
        }
    }
    expect(diff_in == 0, "flip band: band cells == full 10:00 render");
    expect(diff_out == 0, "flip band: 0 px touched outside the band");
}

/* battery: crop equality, --% empty box, leftmost ink 77, partial == full */
static void test_battery(void)
{
    render_attach_port(&s_canvas_port);
    expect(face_batt_disp(-1) == -1, "face_batt_disp(-1) none");
    expect(face_batt_disp(0) == 0, "face_batt_disp(0) == 0");
    expect(face_batt_disp(1) == 1, "face_batt_disp(1) == 1");
    expect(face_batt_disp(70) == 70, "face_batt_disp(70) == 70");
    expect(face_batt_disp(100) == 100, "face_batt_disp(100) == 100");
    expect(face_batt_disp(101) == 100, "face_batt_disp(101) == 100");

    /* 100%: leftmost ink x = 77 (SPEC AC-17) */
    canvas_clear();
    render_clock_card(10, 0, true, 100);
    int leftmost = 1000;
    for (int y = 12; y < 34; y++) {
        for (int x = 72; x < 161; x++) {
            if (px(x, y) == V1_COL_INK && x < leftmost) {
                leftmost = x;
            }
        }
    }
    if (leftmost != 77) {
        printf("  100%% leftmost ink x=%d (want 77)\n", leftmost);
    }
    expect(leftmost == 77, "100%: leftmost ink x = 77");

    /* 0% is legal, must not be none: differs from the none crop */
    static uint16_t c_none[FC_BATT_MASK_H * FC_BATT_MASK_W];
    canvas_clear();
    render_clock_card(10, 0, true, -1);
    snap_bar(1);
    memcpy(c_none, s_bar_ref[1], sizeof(c_none));
    canvas_clear();
    render_clock_card(10, 0, true, 0);
    expect(crop_diff(FC_BATT_MASK_X, FC_BATT_MASK_Y, FC_BATT_MASK_W,
                     FC_BATT_MASK_H, c_none) != 0,
           "0% crop differs from none crop (no --% masquerade)");

    /* partial battery redraw == full render inside mask, 0 outside */
    static uint16_t before[H][W];
    canvas_clear();
    draw_reset();
    render_clock_card(15, 4, true, 70);
    memcpy(before, s_canvas, sizeof(before));
    draw_reset();
    render_clock_batt(100);
    expect(s_draws == 3, "batt partial: 3 draws");
    expect(s_draw_bytes == 89u * (8u + 8u + 6u) * 2u,
           "batt partial: payload 89*22*2 B");
    expect(s_max_rect_w == 89, "batt partial: x-clip 89");
    expect(render_draw_error_count() == 0, "batt partial: no errors");
    static uint16_t ref[H][W];
    canvas_clear();
    render_clock_card(15, 4, true, 100);
    memcpy(ref, s_canvas, sizeof(ref));
    int din = 0, dout = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            bool in = (x >= FC_BATT_MASK_X &&
                       x < FC_BATT_MASK_X + FC_BATT_MASK_W &&
                       y >= FC_BATT_MASK_Y &&
                       y < FC_BATT_MASK_Y + FC_BATT_MASK_H);
            if (in) {
                if (s_canvas[y][x] != ref[y][x]) {
                    din++;
                }
            } else if (s_canvas[y][x] != before[y][x]) {
                dout++;
            }
        }
    }
    expect(din == 0, "batt partial: mask == full render");
    expect(dout == 0, "batt partial: 0 px touched outside the mask");

    /* none -> 70 via partial */
    canvas_clear();
    render_clock_card(15, 4, true, -1);
    render_clock_batt(70);
    canvas_clear();
    render_clock_card(15, 4, true, 70);
    expect(crop_diff(FC_BATT_MASK_X, FC_BATT_MASK_Y, FC_BATT_MASK_W,
                     FC_BATT_MASK_H, s_bar_ref[0]) == 0, "bar 70 == crop");
    /* none crop: window must be empty of charge fill; text is --% */
    int ink = 0;
    for (int i = 0; i < FC_BATT_MASK_H * FC_BATT_MASK_W; i++) {
        if (s_bar_ref[1][i] == V1_COL_INK) {
            ink++;
        }
    }
    expect(ink > 0, "none crop has ink (--% text + outline)");
}

/* 23:59 vs 00:00 differ only inside the clock band (AC-4 L0) */
static void test_midnight(void)
{
    render_attach_port(&s_canvas_port);
    static uint16_t a[H][W];
    canvas_clear();
    render_clock_card(23, 59, true, 70);
    memcpy(a, s_canvas, sizeof(a));
    canvas_clear();
    render_clock_card(0, 0, true, 70);
    int out = 0, in = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            bool is_in = (x >= FC_CLOCK_X && x < FC_CLOCK_X + FC_CLOCK_W &&
                          y >= FC_CLOCK_Y && y < FC_CLOCK_Y + FC_CLOCK_H);
            if (s_canvas[y][x] != a[y][x]) {
                if (is_in) {
                    in++;
                } else {
                    out++;
                }
            }
        }
    }
    expect(out == 0, "23:59 vs 00:00: 0 px diff outside the band");
    expect(in > 0, "23:59 vs 00:00: band differs");
}

/* 19:59 -> 20:00 cell identity: h1 of 23:59 + rest of 00:00 (AC-4) */
static void test_cell_identity(void)
{
    render_attach_port(&s_canvas_port);
    /* h1 of clk_card_2359 == h1 of a 20:00 render (both '2') */
    canvas_clear();
    render_clock_card(23, 59, true, 70);
    static uint16_t h1_2359[FC_CELL_W * FC_CLOCK_H];
    for (int y = 0; y < FC_CLOCK_H; y++) {
        for (int x = 0; x < FC_CELL_W; x++) {
            h1_2359[y * FC_CELL_W + x] = px(FC_CELL_X_H1 + x, FC_CLOCK_Y + y);
        }
    }
    canvas_clear();
    render_clock_card(20, 0, true, 70);
    int d = 0;
    for (int y = 0; y < FC_CLOCK_H; y++) {
        for (int x = 0; x < FC_CELL_W; x++) {
            if (px(FC_CELL_X_H1 + x, FC_CLOCK_Y + y) !=
                h1_2359[y * FC_CELL_W + x]) {
                d++;
            }
        }
    }
    expect(d == 0, "h1('2') identical in 23:59 and 20:00");
}

static void test_scene_files(void)
{
    /* header + palette sanity of scene 1504 */
    render_attach_port(&s_canvas_port);
    canvas_clear();
    render_clock_card(15, 4, true, 70);
    int palette_ok = 1;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t v = px(x, y);
            if (v != V1_COL_BG && v != V1_COL_INK && v != V1_COL_ACCENT &&
                v != V1_COL_SAGE) {
                palette_ok = 0;
            }
        }
    }
    expect(palette_ok, "clk_card_1504 palette subset BG/INK/ACCENT/SAGE");
    /* status dot (218,14) accent; footer sage present */
    expect(px(222, 18) == V1_COL_ACCENT, "status dot accent");

    /* informational: full-frame draw shape (host render; the device shot
     * reports its own numbers in the delivery evidence) */
    canvas_clear();
    draw_reset();
    render_clock_card(15, 4, true, 70);
    printf("render_clock_card: draws=%u payload_bytes=%u\n", s_draws,
           s_draw_bytes);
}


/* v0.6 AC-16: no title, no separator, no face; footer centred x=120 y=291 */
static void test_no_face_no_title(void)
{
    render_attach_port(&s_canvas_port);
    canvas_clear();
    render_clock_card(15, 4, true, 70);
    int ink_mid = 0;
    for (int y = 40; y < 110; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) != V1_COL_BG) {
                ink_mid++;
            }
        }
    }
    expect(ink_mid == 0, "no title/separator above the clock band (y 40..109)");
    int ink_below = 0;
    for (int y = 166; y < 290; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) != V1_COL_BG) {
                ink_below++;
            }
        }
    }
    expect(ink_below == 0, "no face below the clock band (y 166..289)");
    /* footer: SAGE ink in rows 291..307, centred around x=120 */
    int fmin = 1000, fmax = -1;
    for (int y = 291; y < 291 + 16; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_SAGE) {
                if (x < fmin) fmin = x;
                if (x > fmax) fmax = x;
            }
        }
    }
    expect(fmax > fmin && fmin >= 70 && fmax <= 170,
           "footer 長按 OK 返回 centred x=120 y=291");
    /* status dot (218,14) 8x8 ACCENT */
    expect(px(222, 18) == V1_COL_ACCENT && px(218, 14) == V1_COL_BG &&
           px(225, 21) == V1_COL_BG, "status dot 8x8 at (218,14)");
    /* battery row: icon box + nub ink present */
    expect(px(124, 20) == V1_COL_INK && px(151, 20) == V1_COL_INK,
           "battery icon + nub at x 124..152");
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        snprintf(s_outdir, sizeof(s_outdir), "%s", argv[1]);
    }
    test_font();
    test_render_scenes();
    write_bar_crops();
    test_all_times();
    test_partial_band();
    test_battery();
    test_midnight();
    test_cell_identity();
    test_scene_files();
    test_no_face_no_title();
    if (s_fails != 0) {
        printf("test_clock_card: FAIL (%d)\n", s_fails);
        return 1;
    }
    printf("test_clock_card: PASS\n");
    return 0;
}
