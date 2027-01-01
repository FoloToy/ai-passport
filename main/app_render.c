// app_render.c - CARDHOME-V0.6 direct renderer (SPEC CARDHOME-V0.6 v0.6):
// 4-card icon HOME_GRID, CARD_CLOCK page (clock band y 110..166 + battery
// row), Face / PokeMCP card pages and the WIFISET-V1 scenes (v0.5.3,
// unchanged).
//
// Everything is painted through an injectable render_port (render_port.h):
// the device port wraps esp_lcd_panel_draw_bitmap, host tests drive the
// same code against a canvas port (no drawing logic is stubbed).
//
// Drawing rules kept from the DEF-20261222-LCD-01 fix: 8-row band buffer
// s_band (3.75 KB, no framebuffer), RGB565 byte swap per pixel, exclusive
// end coordinates, contiguous w*rows spans, flush_wait before buffer reuse,
// draw errors counted (never swallowed).
//
// Text goes through font_ui_compose(): each text line clears only its own
// horizontal window over its 18-row ink span [y, y+18) with the flat colour
// behind it and composes the glyphs of one 8-row band.  18 = FONT_UI_LINE_H:
// 18 glyphs ( ) , / ; @ Q [ \ ] g j p q y { | } descend to y+17, so a
// 16-row clip would cut their tails (RAK-38 golden HOLD 2026-12-31).
//
// V0.6 partial redraw (SPEC v0.6 §7.1, AC-13): render_home_grid_partial()
// recomposes the preview panel (12 strips), the two cells whose selection
// changed (ring bbox 74x74, 10 strips each) and the rail pill (3 strips)
// through x-clipped 8-row strips (band_begin/band_end), 35 draws /
// 59,152 B per select, and equals a full frame of the new state pixel for
// pixel.  The 8-row band buffer s_band stays the only frame-sized scratch
// (3.75 KB).
#include "app_render.h"

#include "font_ui.h"
#include "font_clock_56.h"
#include "render_port.h"
#include "wifi_qr.h"

#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "render";

#define BAND_ROWS    8
#define TEXT_CELL_H  16     /* glyph cell rows y..y+15 (design grid)      */
#define TEXT_INK_H   FONT_UI_LINE_H  /* 18: glyph ink span y..y+17 — 18 glyphs
                                        * ( ) , / ; @ Q [ \ ] g j p q y { | }
                                        * descend to y+17 (was clipped at y+16) */
#define SCREEN_W     240
#define SCREEN_H     320

static uint16_t s_band[SCREEN_W * BAND_ROWS];   /* 240*8*2 = 3.75 KB */
static const render_port_t *s_port;             /* mock-injectable surface */
static uint32_t s_draw_err;                     /* failed draw / flush timeouts */

/* ---- band-compose partial redraw state (SPEC v0.6 §7.1; AC-13) --------- */
/* Strip-compose target: band_begin(x0, y0, w, rows) makes every primitive
 * write into s_band (w*rows pixels) instead of drawing; rows == 0 means
 * direct draw.  Partial repaints compose one x-clipped strip per 8-row band
 * (panel 184 wide, a cell ring bbox 74 wide, the rail pill 48 wide), so a
 * select frame costs 35 draws / 59,152 B instead of the v0.5 span-by-span
 * path (396 draws / 73,632 B). */
static int16_t s_strip_x0;
static int16_t s_strip_w;
static int16_t s_strip_y0;
static int16_t s_strip_rows;

static void band_begin(int16_t x0, int16_t y0, int16_t w, int16_t rows)
{
    s_strip_x0 = x0;
    s_strip_y0 = y0;
    s_strip_w = w;
    s_strip_rows = rows;
}

static void band_end(void)
{
    s_strip_rows = 0;
}

static struct {
    uint8_t sel;                /* selected card of the painted HOME_GRID   */
    uint8_t avail;              /* available[4] bit mask of that frame      */
    uint8_t battery;            /* battery pct of that frame                */
    uint8_t valid;              /* 1: a HOME_GRID frame is on the panel     */
} s_prev;

void render_attach_port(const render_port_t *port)
{
    s_port = port;
}

uint32_t render_draw_error_count(void)
{
    return s_draw_err;
}

/* ST7789 reads big-endian RGB565 off the wire; the colour constants are
 * logical RGB565. fill_rows() swaps on the way out and font_ui_compose()
 * gets the already-swapped colour. */
static uint16_t wire_of(uint16_t col)
{
    return (uint16_t)((col << 8) | (col >> 8));
}

/* --------------------------- primitive fills ----------------------------- */

static void fill_rows(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t col)
{
    if (s_port == NULL || w <= 0 || h <= 0 || x < 0 || y < 0 ||
        x + w > SCREEN_W || y + h > SCREEN_H) {
        return;
    }
    uint16_t wire = wire_of(col);
    if (s_strip_rows > 0) {
        /* strip-compose: clip to the strip, write rows, no draw yet */
        int16_t y0 = (y > s_strip_y0) ? y : s_strip_y0;
        int16_t y1 = (int16_t)(y + h);
        if (y1 > s_strip_y0 + s_strip_rows) {
            y1 = (int16_t)(s_strip_y0 + s_strip_rows);
        }
        int16_t xa = (x > s_strip_x0) ? x : s_strip_x0;
        int16_t xb = (int16_t)(x + w);
        if (xb > s_strip_x0 + s_strip_w) {
            xb = (int16_t)(s_strip_x0 + s_strip_w);
        }
        if (xb <= xa || y1 <= y0) {
            return;
        }
        for (int16_t r = y0; r < y1; r++) {
            uint16_t *dst = &s_band[(r - s_strip_y0) * s_strip_w +
                                    (xa - s_strip_x0)];
            for (int16_t i = 0; i < (int16_t)(xb - xa); i++) {
                dst[i] = wire;
            }
        }
        return;
    }
    for (int16_t yy = 0; yy < h; yy += BAND_ROWS) {
        int16_t rows = (h - yy < BAND_ROWS) ? (int16_t)(h - yy) : BAND_ROWS;
        /* draw_bitmap wants w*rows CONTIGUOUS pixels (w*rows <= 240*8). */
        for (int16_t r = 0; r < rows; r++) {
            for (int16_t i = 0; i < w; i++) {
                s_band[r * w + i] = wire;
            }
        }
        /* End coordinates are EXCLUSIVE (esp_lcd convention). */
        if (!s_port->draw(s_port->ctx, x, (int16_t)(y + yy), (int16_t)(x + w),
                          (int16_t)(y + yy + rows), s_band)) {
            s_draw_err++;
            ESP_LOGE(TAG, "fill_rows(%d,%d %dx%d) draw failed (%lu total)",
                     (int)x, (int)(y + yy), (int)w, (int)rows,
                     (unsigned long)s_draw_err);
            continue;
        }
        if (!s_port->flush_wait(s_port->ctx, 100)) {
            s_draw_err++;   /* timed out: counted, not silently ignored */
        }
    }
}

static void fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t col)
{
    fill_rows(x, y, w, h, col);
}

/* exact integer sqrt for the corner spans (TC-RENDER-005). */
int16_t render_isqrt32(uint32_t v)
{
    uint32_t r = 0;
    while ((r + 1) * (r + 1) <= v) {
        r++;
    }
    return (int16_t)r;
}

static int16_t isqrt32(uint32_t v)
{
    return render_isqrt32(v);
}

/* rounded rect: straight middle + merged per-row corner spans */
static void fill_rr(int16_t x, int16_t y, int16_t w, int16_t h,
                    int16_t r, uint16_t col)
{
    if (r <= 0 || r > 48 || w < 2 * r || h < 2 * r) {
        fill_rect(x, y, w, h, col);
        return;
    }
    fill_rect(x, (int16_t)(y + r), w, (int16_t)(h - 2 * r), col);

    /* corner offset for row j measured from the round edge (0..r-1) */
    int16_t span[48];
    for (int16_t j = 0; j < r; j++) {
        uint32_t dy = (uint32_t)(r - j) - 1u;          /* inner-most offset */
        uint32_t v = (uint32_t)r * (uint32_t)r - dy * dy;
        int16_t dx = (v == 0u) ? r : (int16_t)((uint32_t)r - (uint32_t)isqrt32(v));
        if (dx > r) dx = r;
        if (dx < 0) dx = 0;
        span[j] = dx;
    }

    int16_t run_start = 0;
    for (int16_t j = 1; j <= r; j++) {
        if (j != r && span[j] == span[run_start]) {
            continue;
        }
        int16_t dxv = span[run_start];
        int16_t len = (int16_t)(j - run_start);
        int16_t spanw = (int16_t)(w - 2 * dxv);
        if (spanw > 0) {
            fill_rect((int16_t)(x + dxv), (int16_t)(y + run_start), spanw, len, col);
            fill_rect((int16_t)(x + dxv), (int16_t)(y + h - j), spanw, len, col);
        }
        run_start = j;
    }
}

/* ------------------------------- text ----------------------------------- */

typedef enum { ANCHOR_LT, ANCHOR_RT, ANCHOR_MT } text_anchor_t;

/* Draw one line through the band composer. `bg` is the flat colour behind
 * the text (card fill / panel / screen); only the horizontal text window
 * [pen-4, pen+total+4) is rewritten, so neighbouring elements in the same
 * rows survive. Anchors mirror the design reference: lt = x, rt = x-total,
 * mt = x-(total+1)/2. */
static void text_draw(int16_t x, int16_t y, const char *s, uint16_t col,
                      text_anchor_t anchor, uint16_t bg)
{
    if (s_port == NULL) {
        return;
    }
    int16_t total = font_ui_text_width(s);
    int16_t pen = x;
    if (anchor == ANCHOR_RT) {
        pen = (int16_t)(x - total);
    } else if (anchor == ANCHOR_MT) {
        pen = (int16_t)(x - (total + 1) / 2);
    }
    int16_t bx = (int16_t)(pen - 4);
    int16_t bx1 = (int16_t)(pen + total + 4);
    if (bx < 0) bx = 0;
    if (bx1 > SCREEN_W) bx1 = SCREEN_W;
    if (bx1 <= bx) {
        return;
    }
    int16_t bw = (int16_t)(bx1 - bx);
    uint16_t wbg = wire_of(bg);
    uint16_t wcol = wire_of(col);
    if (s_strip_rows > 0) {
        /* strip-compose: clear the text ink rows and compose inside strip,
         * clipped to the 18-row ink span [y, y+18) like the direct path:
         * glyph descenders ((),/;@Q[\]gjpqy{|}) reach y+17. */
        if (y + TEXT_INK_H <= s_strip_y0 || y >= s_strip_y0 + s_strip_rows) {
            return;
        }
        int16_t xa = (bx > s_strip_x0) ? bx : s_strip_x0;
        int16_t xb = bx1;
        if (xb > s_strip_x0 + s_strip_w) {
            xb = (int16_t)(s_strip_x0 + s_strip_w);
        }
        if (xb <= xa) {
            return;
        }
        for (int16_t r = 0; r < s_strip_rows; r++) {
            int16_t yy = (int16_t)(s_strip_y0 + r);
            if (yy < y || yy >= y + TEXT_INK_H) {
                continue;
            }
            for (int16_t i = 0; i < (int16_t)(xb - xa); i++) {
                s_band[r * s_strip_w + (xa - s_strip_x0) + i] = wbg;
            }
        }
        int16_t by0 = (s_strip_y0 > y) ? s_strip_y0 : y;
        int16_t by1 = (s_strip_y0 + s_strip_rows < y + TEXT_INK_H)
                          ? (int16_t)(s_strip_y0 + s_strip_rows)
                          : (int16_t)(y + TEXT_INK_H);
        if (by1 > by0) {
            (void)font_ui_compose(pen, y, s, wcol,
                                  &s_band[(by0 - s_strip_y0) * s_strip_w],
                                  s_strip_x0, by0, s_strip_w,
                                  (int16_t)(by1 - by0));
        }
        return;
    }
    for (int16_t by = (int16_t)(y & ~7); by < y + TEXT_INK_H;
         by = (int16_t)(by + BAND_ROWS)) {
        if (by < 0 || by + BAND_ROWS > SCREEN_H) {
            continue;
        }
        /* v0.6: flush only the rows of the text ink span [y, y+18) that
         * fall in this 8-row band, so a text line never repaints pixels
         * above or below its glyphs (the strip-compose path does the same;
         * partial == full by construction).  18 rows = FONT_UI_LINE_H so
         * descenders (y+16, y+17) are not cut (RAK-38 HOLD 2026-12-31). */
        int16_t lo = (by < y) ? y : by;
        int16_t hi = (by + BAND_ROWS > y + TEXT_INK_H)
                         ? (int16_t)(y + TEXT_INK_H)
                         : (int16_t)(by + BAND_ROWS);
        if (hi <= lo) {
            continue;
        }
        for (int16_t i = 0; i < (int16_t)(bw * BAND_ROWS); i++) {
            s_band[i] = wbg;
        }
        if (font_ui_compose(pen, y, s, wcol, s_band, bx, by, bw, BAND_ROWS) == 0) {
            continue;
        }
        if (!s_port->draw(s_port->ctx, bx, lo, (int16_t)(bx + bw), hi,
                          &s_band[(lo - by) * bw])) {
            s_draw_err++;
            ESP_LOGE(TAG, "text band (%d,%d %dx%d) draw failed (%lu total)",
                     (int)bx, (int)by, (int)bw, (int)BAND_ROWS,
                     (unsigned long)s_draw_err);
            continue;
        }
        if (!s_port->flush_wait(s_port->ctx, 100)) {
            s_draw_err++;
        }
    }
}

/* ------------------------------ scene paints ----------------------------- */

void render_init(void)
{
    if (s_port == NULL) {
        /* device default wiring; host tests attach a mock port first */
        render_attach_port(render_port_esp_lcd());
    }
    if (s_port == NULL) {
        ESP_LOGE(TAG, "render_init: no draw surface attached");
        return;
    }
    s_draw_err = 0;
    s_prev.valid = 0;                            /* panel no longer shows HOME */
    fill_rect(0, 0, SCREEN_W, SCREEN_H, V1_COL_BG);
}

/* Five-band self-test page (visual loop L1/L2): pure RGB565 primaries in
 * 64-row bands. Panel-side faults (INVERT_COLOR, MADCTL/BGR, backlight)
 * are invisible pre-SPI and stay with the L2 photo check. */
void render_colorpage(void)
{
    s_prev.valid = 0;
    fill_rect(0,   0, SCREEN_W, 64, 0xF800u);   /* red   */
    fill_rect(0,  64, SCREEN_W, 64, 0x07E0u);   /* green */
    fill_rect(0, 128, SCREEN_W, 64, 0x001Fu);   /* blue  */
    fill_rect(0, 192, SCREEN_W, 64, 0xFFFFu);   /* white */
    fill_rect(0, 256, SCREEN_W, 64, 0x0000u);   /* black */
}

/* --------------------------- shape primitives ---------------------------- */

/* pixel (x,y) centre inside the ellipse inscribed in the pixel box
 * [x0, x0+w) x [y0, y0+h): exact integer test, no floats. */
static int inside_ellipse(int16_t x, int16_t y, int16_t x0, int16_t y0,
                          int16_t w, int16_t h)
{
    if (w <= 0 || h <= 0) {
        return 0;
    }
    int32_t X = 2 * (int32_t)(x - x0) + 1 - w;
    int32_t Y = 2 * (int32_t)(y - y0) + 1 - h;
    int64_t lhs = (int64_t)X * X * h * h + (int64_t)Y * Y * w * w;
    int64_t rhs = (int64_t)w * h * w * h;
    return lhs <= rhs;
}

/* filled ellipse: one fill per vertical run of equal row spans */
static void fill_ellipse(int16_t x0, int16_t y0, int16_t w, int16_t h,
                         uint16_t col)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    int16_t run_y = 0, run_x = 0, run_w = 0;
    for (int16_t row = 0; row <= h; row++) {
        int16_t sx = -1, sw = 0;
        if (row < h) {
            for (int16_t cx = 0; cx < w; cx++) {
                if (inside_ellipse((int16_t)(x0 + cx), (int16_t)(y0 + row),
                                   x0, y0, w, h)) {
                    if (sx < 0) {
                        sx = cx;
                    }
                    sw = (int16_t)(cx - sx + 1);
                }
            }
        }
        if (row < h && sw == run_w && sx == run_x && run_w > 0) {
            continue;                       /* same span: extend the run */
        }
        if (run_w > 0) {
            fill_rect((int16_t)(x0 + run_x), (int16_t)(y0 + run_y), run_w,
                      (int16_t)(row - run_y), col);
        }
        run_y = row;
        run_x = sx;
        run_w = sw;
    }
}

/* Stroke of an ellipse arc symmetric around the downward axis (90 deg):
 * angles [90-a, 90+a]; cos_a/sin_a are cos/sin of `a` scaled by 1e5, so the
 * cone test |dx|*cos_a <= dy*sin_a stays integer. Stroke width w goes
 * inward from the outer ellipse. */
static int in_arc(int16_t x, int16_t y, int16_t x0, int16_t y0, int16_t w,
                  int16_t h, int16_t width, int32_t cos_a, int32_t sin_a)
{
    if (!inside_ellipse(x, y, x0, y0, w, h)) {
        return 0;
    }
    if (inside_ellipse(x, y, (int16_t)(x0 + width), (int16_t)(y0 + width),
                       (int16_t)(w - 2 * width), (int16_t)(h - 2 * width))) {
        return 0;
    }
    int32_t px = 2 * (int32_t)(x - x0) + 1 - w;
    int32_t py = 2 * (int32_t)(y - y0) + 1 - h;
    if (py < 0) {
        return 0;
    }
    int32_t ax = (px < 0) ? -px : px;
    return (int64_t)ax * cos_a <= (int64_t)py * sin_a;
}

static void fill_arc_sym(int16_t x0, int16_t y0, int16_t w, int16_t h,
                         int16_t width, int32_t cos_a, int32_t sin_a,
                         uint16_t col)
{
    for (int16_t row = 0; row < h; row++) {
        int16_t sx = -1, last = -1;
        for (int16_t cx = 0; cx < w; cx++) {
            if (in_arc((int16_t)(x0 + cx), (int16_t)(y0 + row), x0, y0, w, h,
                       width, cos_a, sin_a)) {
                if (sx < 0) {
                    sx = cx;
                }
                last = cx;
            } else if (sx >= 0) {
                fill_rect((int16_t)(x0 + sx), (int16_t)(y0 + row),
                          (int16_t)(last - sx + 1), 1, col);
                sx = -1;
            }
        }
        if (sx >= 0) {
            fill_rect((int16_t)(x0 + sx), (int16_t)(y0 + row),
                      (int16_t)(last - sx + 1), 1, col);
        }
    }
}

/* horizontal inset of a rounded-rect row (same span rule as fill_rr) */
static int16_t rr_inset(int16_t row, int16_t h, int16_t r)
{
    if (r <= 0 || row < 0 || row >= h) {
        return 0;
    }
    int16_t rr = (r > 48) ? 48 : r;
    if (rr > h / 2) {
        rr = (int16_t)(h / 2);
    }
    int16_t j;
    if (row < rr) {
        j = row;
    } else if (row >= h - rr) {
        j = (int16_t)(h - 1 - row);
    } else {
        return 0;
    }
    uint32_t dy = (uint32_t)(rr - j) - 1u;
    uint32_t v = (uint32_t)rr * (uint32_t)rr - dy * dy;
    int16_t dx = (v == 0u) ? rr : (int16_t)((uint32_t)rr - (uint32_t)isqrt32(v));
    if (dx > rr) dx = rr;
    if (dx < 0) dx = 0;
    return dx;
}

/* rounded-rect outline: outer rounded rect minus the inner one inset by
 * `width` (inner radius r-width), drawn as per-row left/right spans. */
static void rr_outline(int16_t x, int16_t y, int16_t w, int16_t h,
                       int16_t r, int16_t width, uint16_t col)
{
    if (width <= 0 || w <= 2 * width || h <= 2 * width) {
        fill_rr(x, y, w, h, r, col);
        return;
    }
    int16_t ih = (int16_t)(h - 2 * width);
    int16_t ir = (int16_t)(r - width);
    if (ir < 0) ir = 0;
    for (int16_t row = 0; row < h; row++) {
        int16_t o = rr_inset(row, h, r);
        int16_t ax0 = (int16_t)(x + o), ax1 = (int16_t)(x + w - o);
        int16_t row_in = (int16_t)(row - width);
        if (row_in < 0 || row_in >= ih) {
            fill_rect(ax0, (int16_t)(y + row), (int16_t)(ax1 - ax0), 1, col);
            continue;
        }
        int16_t i = rr_inset(row_in, ih, ir);
        int16_t bx0 = (int16_t)(x + width + i), bx1 = (int16_t)(x + w - width - i);
        if (bx0 > ax0) {
            fill_rect(ax0, (int16_t)(y + row), (int16_t)(bx0 - ax0), 1, col);
        }
        if (bx1 < ax1) {
            fill_rect(bx1, (int16_t)(y + row), (int16_t)(ax1 - bx1), 1, col);
        }
    }
}

/* -------------------------- original icons ------------------------------- */

/* Generic handheld console glyph (not a Pokeball). size 24 = Home tile
 * (design ref s=0.6), size 44 = PokeMCP page tile (s=1.1). */
static void icon_handheld(int16_t cx, int16_t cy, int size, uint16_t col)
{
    if (size == 24) {
        int16_t x0 = (int16_t)(cx - 8), y0 = (int16_t)(cy - 5);
        rr_outline(x0, y0, 16, 11, 2, 2, col);
        fill_rect((int16_t)(cx - 3), (int16_t)(y0 + 2), 7, 4, col);
        fill_ellipse((int16_t)(x0 + 2), (int16_t)(y0 + 7), 3, 3, col);
        fill_ellipse((int16_t)(x0 + 11), (int16_t)(y0 + 7), 3, 3, col);
    } else {
        int16_t x0 = (int16_t)(cx - 14), y0 = (int16_t)(cy - 10);
        rr_outline(x0, y0, 29, 20, 4, 2, col);
        fill_rect((int16_t)(cx - 6), (int16_t)(y0 + 4), 13, 8, col);
        fill_ellipse((int16_t)(x0 + 4), (int16_t)(y0 + 12), 5, 5, col);
        fill_ellipse((int16_t)(x0 + 20), (int16_t)(y0 + 12), 5, 5, col);
    }
}

/* ----------------------------- layout (AC-06/08) ------------------------- */

/* ---------------------- CARDHOME-V0.6 HOME_GRID paint -------------------- */
/* SPEC CARDHOME-V0.6 §7.1 / DESIGN §1-§5: status bar (battery top-left,
 * 4-dot rail pill right), 2x2 filled icon grid (4 cards, no blank cell),
 * preview panel under the grid and the bottom hint line.  Every cell is
 * filled with its card colour, carries a 32x32 glyph (3 px strokes, band
 * [cx-16,cx+16) x [y0+4,y0+36)) and a short label at y0+40; the selected
 * cell gets an outside ACCENT ring (3 px, bbox expanded by 5, 2 px BG gap).
 * render_home_grid() paints the whole frame; render_home_grid_partial()
 * recomposes only the panel, the two cells whose selection changed and the
 * rail through 8-row x-clipped strips and equals the full frame pixel for
 * pixel (host test asserts 0 px diff). */

static const uint16_t s_v06_fill[4] = { V1_COL_FACE, V1_COL_CLOCK,
                                        V1_COL_POKE, V1_COL_SAGE };
static const char *const s_v06_name[4] = { "Face", "Clock", "PokeMCP",
                                           "WiFi Setting" };
static const char *const s_v06_short[4] = { "Face", "Clock", "Poke", "WiFi" };
static const char *const s_v06_sub[4] = { "待機臉", "查看時間", "手動模式",
                                          "掃描配網" };

void home_grid_layout(home_grid_layout_t *out)
{
    for (int i = 0; i < V06_CELL_COUNT; i++) {
        out->cell[i].x = (int16_t)(V06_GRID_X + (i % 2) * V06_CELL_STEP);
        out->cell[i].y = (int16_t)(V06_GRID_Y + (i / 2) * V06_CELL_STEP);
        out->cell[i].w = V06_CELL;
        out->cell[i].h = V06_CELL;
    }
    out->panel = (home_rect_t){ V06_PANEL_X, V06_PANEL_Y, V06_PANEL_W,
                                V06_PANEL_H };
    out->pill = (home_rect_t){ V06_PILL_X, V06_PILL_Y, V06_PILL_W, V06_PILL_H };
    out->rail = (home_rect_t){ V06_RAIL_X, V06_RAIL_Y, V06_RAIL_W, V06_RAIL_H };
    for (int k = 0; k < V06_CELL_COUNT; k++) {
        out->dot[k] = (home_rect_t){
            (int16_t)(V06_RAIL_DOT_X0 + k * V06_RAIL_DOT_STEP),
            V06_RAIL_DOT_Y, V06_RAIL_DOT, V06_RAIL_DOT
        };
    }
    out->batt = (home_rect_t){ V06_BATT_X, V06_BATT_Y, V06_BATT_W, V06_BATT_H };
}

/* Upward arc for the WiFi glyph: radius r, stroke `width`, inside the
 * +/-45 deg wedge around the vertical, fan origin (cx, cy). */
static void v06_arc_up(int16_t cx, int16_t cy, int16_t r, int16_t width,
                       uint16_t col)
{
    int16_t ri = (int16_t)(r - width);
    for (int16_t dy = (int16_t)(-r); dy <= 0; dy++) {
        int32_t o2 = (int32_t)r * (int32_t)r - (int32_t)dy * (int32_t)dy;
        int16_t outer = isqrt32((uint32_t)o2);
        if (outer > -dy) {
            outer = (int16_t)(-dy);        /* stay inside the 45 deg wedge */
        }
        int16_t inner = -1;
        int32_t i2 = (int32_t)ri * (int32_t)ri - (int32_t)dy * (int32_t)dy;
        if (i2 >= 0) {
            inner = isqrt32((uint32_t)i2);
        }
        int16_t len = (int16_t)(outer - inner);
        if (len <= 0) {
            continue;
        }
        fill_rect((int16_t)(cx - outer), (int16_t)(cy + dy), len, 1, col);
        fill_rect((int16_t)(cx + inner + 1), (int16_t)(cy + dy), len, 1, col);
    }
}

/* Face glyph (DESIGN §4): filled rounded square 32x32 r10; two rounded eye
 * slots and the 15..165 deg smile arc are cut out (hole = cell fill). */
static void v06_icon_face(int16_t cx, int16_t cy, uint16_t col, uint16_t hole)
{
    fill_rr((int16_t)(cx - 16), (int16_t)(cy - 16), 32, 32, 10, col);
    fill_rr((int16_t)(cx - 9), (int16_t)(cy - 7), 6, 11, 2, hole);
    fill_rr((int16_t)(cx + 4), (int16_t)(cy - 7), 6, 11, 2, hole);
    fill_arc_sym((int16_t)(cx - 8), (int16_t)(cy - 2), 17, 15, 3, 25882, 96593,
                 hole);  /* 15..165 deg */
}

/* Clock glyph (DESIGN §4): 32 px ring stroke 3, hour hand to (0,-10),
 * minute hand to (+8,0) (3 px wide), centre dot 5x5. */
static void v06_icon_clock(int16_t cx, int16_t cy, uint16_t col)
{
    rr_outline((int16_t)(cx - 16), (int16_t)(cy - 16), 32, 32, 16, 3, col);
    fill_rect((int16_t)(cx - 1), (int16_t)(cy - 10), 3, 11, col);
    fill_rect(cx, (int16_t)(cy - 1), 9, 3, col);
    fill_ellipse((int16_t)(cx - 2), (int16_t)(cy - 2), 5, 5, col);
}

/* PokeMCP glyph (DESIGN §4): neutral handheld 32x22 r8 outline 3, left
 * D-pad, two round buttons 5x5 on the right. */
static void v06_icon_poke(int16_t cx, int16_t cy, uint16_t col)
{
    rr_outline((int16_t)(cx - 16), (int16_t)(cy - 11), 32, 22, 8, 3, col);
    fill_rect((int16_t)(cx - 11), (int16_t)(cy - 4), 4, 8, col);
    fill_rect((int16_t)(cx - 14), (int16_t)(cy - 1), 10, 4, col);
    fill_ellipse((int16_t)(cx + 7), (int16_t)(cy - 6), 5, 5, col);
    fill_ellipse((int16_t)(cx + 7), (int16_t)(cy + 1), 5, 5, col);
}

/* WiFi glyph (DESIGN §4): three upward arcs r 16/10/5 centred (cx, cy+7)
 * stroke 3 plus the 6x6 centre dot. */
static void v06_icon_wifi(int16_t cx, int16_t cy, uint16_t col)
{
    int16_t oy = (int16_t)(cy + 7);
    v06_arc_up(cx, oy, 16, 3, col);
    v06_arc_up(cx, oy, 10, 3, col);
    v06_arc_up(cx, oy, 5, 3, col);
    fill_ellipse((int16_t)(cx - 3), (int16_t)(cy + 4), 6, 6, col);
}

/* Left status: battery icon [16,42)x[15,27) + nub + charge, percentage text
 * from x=46 (y 14..33).  The text window clears from x = 42, so the text is
 * drawn first and the icon (nub at 42..44) after it. */
static void grid_batt_paint(const home_grid_layout_t *L, uint8_t pct)
{
    if (pct > 100u) {
        pct = 100u;
    }
    char buf[8];
    snprintf(buf, sizeof(buf), "%u%%", (unsigned)pct);
    text_draw(V06_BATT_PCT_X, V06_BATT_PCT_Y, buf, V1_COL_INK, ANCHOR_LT,
              V1_COL_BG);
    /* clear the icon box (outline + nub) so a shrinking charge bar leaves
     * no residue on the selection / battery-repaint path */
    fill_rect(L->batt.x, L->batt.y,
              (int16_t)(L->batt.w + V06_BATT_NUB_W + 1), L->batt.h,
              V1_COL_BG);
    rr_outline(L->batt.x, L->batt.y, L->batt.w, L->batt.h, 3, 2, V1_COL_INK);
    fill_rect(V06_BATT_NUB_X, (int16_t)(L->batt.y + 3), V06_BATT_NUB_W,
              V06_BATT_NUB_H, V1_COL_INK);
    int iw = (int)((20 * (int)pct + 50) / 100);
    if (iw > 0) {
        fill_rect((int16_t)(L->batt.x + 3), (int16_t)(L->batt.y + 3),
                  (int16_t)iw, 6, V1_COL_INK);
    }
}

/* Right status: ACCENT rail pill [184,232)x[12,32) with 4 dots (centres
 * 191/202/213/224, Ø6, cy 22); the dot of the selected card is BG, the
 * other three INK (AC-11). */
static void grid_rail_paint(const home_grid_layout_t *L, uint8_t sel)
{
    fill_rr(L->rail.x, L->rail.y, L->rail.w, L->rail.h, V06_RAIL_R,
            V1_COL_ACCENT);
    for (int k = 0; k < V06_CELL_COUNT; k++) {
        fill_ellipse(L->dot[k].x, L->dot[k].y, L->dot[k].w, L->dot[k].h,
                     (k == (int)sel) ? V1_COL_BG : V1_COL_INK);
    }
}

/* One grid cell: whole cell filled with the card colour (NEW_GREY when
 * preparing), r8, no border; 32x32 glyph at (cx, y0+20) + short label at
 * y0+40 (colour TILE; PokeMCP INK); selected cell adds the outside ACCENT
 * ring [x0-5,x1+5) x [y0-5,y1+5) r13 3 px. */
static void grid_cell_paint(const home_grid_layout_t *L, int idx, uint8_t sel,
                            uint8_t avail)
{
    const home_rect_t *r = &L->cell[idx];
    bool av = (avail & (1u << idx)) != 0u;
    uint16_t fill = av ? s_v06_fill[idx] : V06_COL_NEW_GREY;
    uint16_t glyph = (av && idx == V1_CARD_POKEMCP) ? V1_COL_INK : V1_COL_TILE;
    fill_rr(r->x, r->y, r->w, r->h, V06_CELL_R, fill);
    int16_t cx = (int16_t)(r->x + r->w / 2);
    int16_t cy = (int16_t)(r->y + V06_ICON_DY);
    switch (idx) {
    case V1_CARD_FACE:
        v06_icon_face(cx, cy, glyph, fill);
        break;
    case V1_CARD_CLOCK:
        v06_icon_clock(cx, cy, glyph);
        break;
    case V1_CARD_POKEMCP:
        v06_icon_poke(cx, cy, glyph);
        break;
    default:
        v06_icon_wifi(cx, cy, glyph);
        break;
    }
    text_draw(cx, (int16_t)(r->y + V06_LABEL_DY), s_v06_short[idx], glyph,
              ANCHOR_MT, fill);
    if (idx == (int)sel) {
        rr_outline((int16_t)(r->x - V06_RING_OUT),
                   (int16_t)(r->y - V06_RING_OUT),
                   (int16_t)(r->w + 2 * V06_RING_OUT),
                   (int16_t)(r->h + 2 * V06_RING_OUT), V06_RING_R, V06_RING_W,
                   V1_COL_ACCENT);
    }
}

/* Preview panel [28,212)x[196,292): card colour fill (NEW_GREY preparing),
 * full name + subtitle + `OK 開始` pill [84,156)x[254,278) when available;
 * NEW_GREY + name (py0+20) + `準備中` (py0+44), no pill, when preparing. */
static void grid_panel_paint(const home_grid_layout_t *L, uint8_t sel,
                             uint8_t avail)
{
    const home_rect_t *p = &L->panel;
    bool av = (avail & (1u << sel)) != 0u;
    uint16_t fill = av ? s_v06_fill[sel] : V06_COL_NEW_GREY;
    uint16_t tcol = (av && sel == V1_CARD_POKEMCP) ? V1_COL_INK : V1_COL_TILE;
    int16_t cx = (int16_t)(p->x + p->w / 2);
    fill_rr(p->x, p->y, p->w, p->h, V06_PANEL_R, fill);
    if (av) {
        text_draw(cx, (int16_t)(p->y + 14), s_v06_name[sel], tcol, ANCHOR_MT,
                  fill);
        text_draw(cx, (int16_t)(p->y + 34), s_v06_sub[sel], tcol, ANCHOR_MT,
                  fill);
        fill_rr(L->pill.x, L->pill.y, L->pill.w, L->pill.h, V06_PILL_R,
                V1_COL_TILE);
        text_draw(cx, (int16_t)(L->pill.y + 4), "OK 開始", V1_COL_INK,
                  ANCHOR_MT, V1_COL_TILE);
    } else {
        text_draw(cx, (int16_t)(p->y + 20), s_v06_name[sel], tcol, ANCHOR_MT,
                  fill);
        text_draw(cx, (int16_t)(p->y + 44), "準備中", tcol, ANCHOR_MT, fill);
    }
}

/* Right bottom hint `OK 開始` (SAGE) only when the selected card is
 * available; whole text window cleared to BG when it is not (AC-07). */
static void grid_hint_right_paint(bool show)
{
    int16_t total = font_ui_text_width("OK 開始");
    int16_t x0 = (int16_t)(V06_HINT_RIGHT_X - total - 4);
    int16_t x1 = (int16_t)(V06_HINT_RIGHT_X + 4);
    fill_rect(x0, V06_HINT_Y, (int16_t)(x1 - x0), TEXT_INK_H, V1_COL_BG);
    if (show) {
        text_draw(V06_HINT_RIGHT_X, V06_HINT_Y, "OK 開始", V1_COL_SAGE,
                  ANCHOR_RT, V1_COL_BG);
    }
}

static void grid_hints_paint(uint8_t sel, uint8_t avail)
{
    text_draw(V06_HINT_LEFT_X, V06_HINT_Y, "UP/DOWN 切換", V1_COL_INK,
              ANCHOR_LT, V1_COL_BG);
    grid_hint_right_paint((avail & (1u << sel)) != 0u);
}

void render_home_grid(uint8_t sel, uint8_t avail, uint8_t battery_pct)
{
    if (s_port == NULL) {
        return;
    }
    if (sel > V1_CARD_WIFI) {
        sel = 0;
    }
    avail = (uint8_t)(avail & V06_AVAIL_ALL);
    home_grid_layout_t L;
    home_grid_layout(&L);
    band_end();
    fill_rect(0, 0, SCREEN_W, SCREEN_H, V1_COL_BG);
    grid_batt_paint(&L, battery_pct);
    grid_rail_paint(&L, sel);
    for (int i = 0; i < V06_CELL_COUNT; i++) {
        grid_cell_paint(&L, i, sel, avail);
    }
    grid_panel_paint(&L, sel, avail);
    grid_hints_paint(sel, avail);
    s_prev.sel = sel;
    s_prev.avail = avail;
    s_prev.battery = battery_pct;
    s_prev.valid = 1;
}

/* Partial repaint through x-clipped 8-row strips: one draw per band. */
typedef struct {
    const home_grid_layout_t *L;
    int kind;            /* 0 cell, 1 panel, 2 rail */
    int idx;
    uint8_t sel;
    uint8_t avail;
} strip_job_t;

static void strip_job_paint(void *p)
{
    strip_job_t *j = (strip_job_t *)p;
    if (j->kind == 0) {
        grid_cell_paint(j->L, j->idx, j->sel, j->avail);
    } else if (j->kind == 1) {
        grid_panel_paint(j->L, j->sel, j->avail);
    } else {
        grid_rail_paint(j->L, j->sel);
    }
}

static void strip_region(int16_t x0, int16_t y0, int16_t w, int16_t h,
                         void (*paint)(void *), void *ctx)
{
    for (int16_t by = y0; by < (int16_t)(y0 + h); by = (int16_t)(by + BAND_ROWS)) {
        int16_t rows = (int16_t)(y0 + h - by);
        if (rows > BAND_ROWS) {
            rows = BAND_ROWS;
        }
        band_begin(x0, by, w, rows);
        fill_rect(x0, by, w, rows, V1_COL_BG);
        paint(ctx);
        band_end();
        if (!s_port->draw(s_port->ctx, x0, by, (int16_t)(x0 + w),
                          (int16_t)(by + rows), s_band)) {
            s_draw_err++;
            ESP_LOGE(TAG, "strip (%d,%d %dx%d) draw failed (%lu total)",
                     (int)x0, (int)by, (int)w, (int)rows,
                     (unsigned long)s_draw_err);
        } else if (!s_port->flush_wait(s_port->ctx, 100)) {
            s_draw_err++;
        }
    }
}

static void repaint_cell(const home_grid_layout_t *L, int idx, uint8_t sel,
                         uint8_t avail)
{
    const home_rect_t *r = &L->cell[idx];
    strip_job_t j = { L, 0, idx, sel, avail };
    strip_region((int16_t)(r->x - V06_RING_OUT),
                 (int16_t)(r->y - V06_RING_OUT),
                 (int16_t)(r->w + 2 * V06_RING_OUT),
                 (int16_t)(r->h + 2 * V06_RING_OUT), strip_job_paint, &j);
}

void render_home_grid_partial(uint8_t sel, uint8_t avail, uint8_t battery_pct)
{
    if (s_port == NULL) {
        return;
    }
    if (sel > V1_CARD_WIFI) {
        sel = 0;
    }
    avail = (uint8_t)(avail & V06_AVAIL_ALL);
    if (!s_prev.valid) {
        render_home_grid(sel, avail, battery_pct);   /* no base frame: full */
        return;
    }
    home_grid_layout_t L;
    home_grid_layout(&L);
    uint8_t old_sel = s_prev.sel;
    bool old_av = (s_prev.avail & (1u << old_sel)) != 0u;
    bool new_av = (avail & (1u << sel)) != 0u;
    band_end();
    if (s_prev.avail != avail) {
        /* non-selected cells first, the selected cell (its ring) last: the
         * 74x74 ring bboxes of diagonal neighbours overlap by 2 px, so the
         * BG clear of a later strip must not erase the ring. */
        for (int i = 0; i < V06_CELL_COUNT; i++) {
            if (i != (int)sel) {
                repaint_cell(&L, i, sel, avail);
            }
        }
        repaint_cell(&L, (int)sel, sel, avail);
    } else if (old_sel != sel) {
        repaint_cell(&L, (int)old_sel, sel, avail);
        repaint_cell(&L, (int)sel, sel, avail);
    }
    if (old_sel != sel || s_prev.avail != avail) {
        strip_job_t j = { &L, 2, 0, sel, avail };
        strip_region(L.rail.x, L.rail.y, L.rail.w, L.rail.h, strip_job_paint,
                     &j);
        if (old_av != new_av) {
            grid_hint_right_paint(new_av);
        }
    }
    {
        strip_job_t j = { &L, 1, 0, sel, avail };
        strip_region(L.panel.x, L.panel.y, L.panel.w, L.panel.h,
                     strip_job_paint, &j);
    }
    if (battery_pct != s_prev.battery) {
        grid_batt_paint(&L, battery_pct);
    }
    s_prev.sel = sel;
    s_prev.avail = avail;
    s_prev.battery = battery_pct;
    s_prev.valid = 1;
}

static void draw_footer(const char *s)
{
    text_draw(SCREEN_W / 2, V1_FOOTER_Y, s, V1_COL_SAGE, ANCHOR_MT, V1_COL_BG);
}

void render_face_card(void)
{
    if (s_port == NULL) {
        return;
    }
    s_prev.valid = 0;
    fill_rect(0, 0, SCREEN_W, SCREEN_H, V1_COL_BG);
    fill_ellipse(73, 119, 26, 42, V1_COL_INK);
    fill_ellipse(141, 119, 26, 42, V1_COL_INK);
    fill_arc_sym(98, 166, 45, 45, 5, 42262, 90631, V1_COL_INK);  /* 25..155 deg */
    fill_ellipse(218, 14, 8, 8, V1_COL_ACCENT);                  /* status_dot  */
    draw_footer("長按 OK 返回");
}

void render_pokemcp_card(void)
{
    if (s_port == NULL) {
        return;
    }
    s_prev.valid = 0;
    fill_rect(0, 0, SCREEN_W, SCREEN_H, V1_COL_BG);
    fill_rr(40, 64, 160, 168, 24, V1_COL_POKE);
    fill_rr(84, 84, 72, 72, 18, V1_COL_TILE);
    icon_handheld(120, 120, 44, V1_COL_INK);
    text_draw(SCREEN_W / 2, 170, "PokeMCP", V1_COL_INK, ANCHOR_MT, V1_COL_POKE);
    text_draw(SCREEN_W / 2, 198, "準備中", V1_COL_INK, ANCHOR_MT, V1_COL_POKE);
    draw_footer("長按 OK 返回");
}

/* ====================== CARD_CLOCK page (v0.6 AC-16) ===================== */

/* Battery row (DESIGN §1.3): text "%u%%" / "--%%" ANCHOR_RT at x=118, cell
 * rows [14,30); icon box 26x12 at (124,15) + nub 3x6 at (150,18); charge
 * fill round(20*pct) wide from x=127 (0 % = empty), none for unknown. */
static void clock_batt_paint(int batt_pct)
{
    char buf[16];   /* gcc -Wformat-truncation: "%u%%" may need 12 bytes */
    int disp = face_batt_disp(batt_pct);
    if (disp < 0) {
        snprintf(buf, sizeof(buf), "--%%");
    } else {
        snprintf(buf, sizeof(buf), "%u%%", (unsigned)disp);
    }
    text_draw(118, 14, buf, V1_COL_INK, ANCHOR_RT, V1_COL_BG);
    rr_outline(124, 15, 26, 12, 3, 2, V1_COL_INK);
    fill_rect(150, 18, 3, 6, V1_COL_INK);
    if (disp >= 0) {
        int iw = (20 * disp + 50) / 100;
        if (iw > 0) {
            fill_rect(127, 18, (int16_t)iw, 6, V1_COL_INK);
        }
    }
}

/* Blit one 56 px clock glyph at cell origin (cx, cy) into the active strip.
 * The 12 glyphs come from font_clock_56 (Noto Sans TC Medium 500, 1-bpp). */
static void clock_glyph_blit(int16_t cx, int16_t cy, char ch)
{
    const clock_glyph_t *g = font_clock_56_glyph((uint32_t)(unsigned char)ch);
    if (g == NULL || s_strip_rows <= 0) {
        return;
    }
    const uint8_t *bits = font_clock_56_bits();
    uint16_t wire = wire_of(V1_COL_INK);
    int16_t gx = (int16_t)(cx + g->x0);
    int16_t gy = (int16_t)(cy + g->y0);
    for (int16_t r = 0; r < (int16_t)g->h; r++) {
        int16_t y = (int16_t)(gy + r);
        if (y < s_strip_y0 || y >= s_strip_y0 + s_strip_rows) {
            continue;
        }
        uint16_t *dst = &s_band[(y - s_strip_y0) * s_strip_w];
        for (int16_t c = 0; c < (int16_t)g->w; c++) {
            uint32_t bit = (uint32_t)g->off + (uint32_t)r * (uint32_t)g->w +
                           (uint32_t)c;
            if (((bits[bit >> 3] >> (7 - (bit & 7))) & 1u) == 0u) {
                continue;
            }
            int16_t x = (int16_t)(gx + c);
            if (x < s_strip_x0 || x >= s_strip_x0 + s_strip_w) {
                continue;
            }
            dst[x - s_strip_x0] = wire;
        }
    }
}

/* Compose one 8-row strip (y0..y0+7) of the clock band into s_band:
 * background clear + the five cells h1 h2 : m1 m2. The caller flushes. */
static void clock_clock_strip(int16_t y0, int hh, int mm, bool valid)
{
    char d[5];
    if (valid) {
        d[0] = (char)('0' + (hh / 10) % 10);
        d[1] = (char)('0' + hh % 10);
        d[2] = ':';
        d[3] = (char)('0' + (mm / 10) % 10);
        d[4] = (char)('0' + mm % 10);
    } else {
        d[0] = '-';
        d[1] = '-';
        d[2] = ':';
        d[3] = '-';
        d[4] = '-';
    }
    band_begin(V06_CLK_CLOCK_X, y0, V06_CLK_CLOCK_W, BAND_ROWS);
    fill_rect(V06_CLK_CLOCK_X, y0, V06_CLK_CLOCK_W, BAND_ROWS, V1_COL_BG);
    clock_glyph_blit(V06_CLK_CELL_X_H1, V06_CLK_CLOCK_Y, d[0]);
    clock_glyph_blit(V06_CLK_CELL_X_H2, V06_CLK_CLOCK_Y, d[1]);
    clock_glyph_blit(V06_CLK_CELL_X_COLON, V06_CLK_CLOCK_Y, d[2]);
    clock_glyph_blit(V06_CLK_CELL_X_M1, V06_CLK_CLOCK_Y, d[3]);
    clock_glyph_blit(V06_CLK_CELL_X_M2, V06_CLK_CLOCK_Y, d[4]);
    band_end();
    if (!s_port->draw(s_port->ctx, V06_CLK_CLOCK_X, y0,
                      (int16_t)(V06_CLK_CLOCK_X + V06_CLK_CLOCK_W),
                      (int16_t)(y0 + BAND_ROWS), s_band)) {
        s_draw_err++;
        ESP_LOGE(TAG, "clock band y=%d draw failed (%lu total)", (int)y0,
                 (unsigned long)s_draw_err);
    } else if (!s_port->flush_wait(s_port->ctx, 100)) {
        s_draw_err++;
    }
}

/* 7 strips: y = 110,118,...,158 (ends exactly at 166). */
static void clock_band_draw(int hh, int mm, bool valid)
{
    for (int i = 0; i < V06_CLK_CLOCK_H / BAND_ROWS; i++) {
        clock_clock_strip((int16_t)(V06_CLK_CLOCK_Y + i * BAND_ROWS), hh, mm,
                          valid);
    }
}

void render_clock_band(int hh, int mm, bool valid)
{
    if (s_port == NULL) {
        return;
    }
    s_prev.valid = 0;
    clock_band_draw(hh, mm, valid);
}

void render_clock_batt(int batt_pct)
{
    static const int16_t ys[3] = { 12, 20, 28 };
    static const int16_t hs[3] = { 8, 8, 6 };
    if (s_port == NULL) {
        return;
    }
    s_prev.valid = 0;
    for (int i = 0; i < 3; i++) {
        band_begin(V06_CLK_BATT_MASK_X, ys[i], V06_CLK_BATT_MASK_W, hs[i]);
        fill_rect(V06_CLK_BATT_MASK_X, ys[i], V06_CLK_BATT_MASK_W, hs[i],
                  V1_COL_BG);
        clock_batt_paint(batt_pct);
        band_end();
        if (!s_port->draw(s_port->ctx, V06_CLK_BATT_MASK_X, ys[i],
                          (int16_t)(V06_CLK_BATT_MASK_X + V06_CLK_BATT_MASK_W),
                          (int16_t)(ys[i] + hs[i]), s_band)) {
            s_draw_err++;
            ESP_LOGE(TAG, "batt strip y=%d draw failed (%lu total)",
                     (int)ys[i], (unsigned long)s_draw_err);
        } else if (!s_port->flush_wait(s_port->ctx, 100)) {
            s_draw_err++;
        }
    }
}

/* Full CARD_CLOCK frame: bg, battery row, status dot, footer and the clock
 * band; no title, no separator, no face (AC-16(a)(c)(d)). */
void render_clock_card(int hh, int mm, bool valid, int batt_pct)
{
    if (s_port == NULL) {
        return;
    }
    s_prev.valid = 0;
    band_end();
    fill_rect(0, 0, SCREEN_W, SCREEN_H, V1_COL_BG);
    clock_batt_paint(batt_pct);
    fill_ellipse(218, 14, 8, 8, V1_COL_ACCENT);                  /* status_dot */
    draw_footer("長按 OK 返回");
    clock_band_draw(hh, mm, valid);
}

/* ====================== WIFISET-V1 scenes (v0.5.3) ======================= */

/* DESIGN §3.2-3.6 rows (16 px text cells) */
#define WS_TITLE_Y       10   /* band 8..30   */
#define WS_HINT_Y       232   /* band 232..248 */
#define WS_PASS_Y       254   /* band 254..270 */
#define WS_SSID_Y       272   /* band 272..288 */
#define WS_JOIN_TITLE_Y 132   /* centred block */
#define WS_JOIN_SSID_Y  160
#define WS_JOIN_DOT_Y   202
#define WS_OK_TITLE_Y    48   /* band 48..64   */
#define WS_OK_SSID_Y     96   /* band 96..112  */
#define WS_OK_IP_Y      128   /* band 128..144 */
#define WS_OK_HINT_Y    180   /* band 180..196 */

int16_t render_text_width(const char *s)
{
    return font_ui_text_width(s);
}

static size_t utf8_step(const char *p)
{
    unsigned char b = (unsigned char)*p;
    if (b < 0x80u) {
        return 1;
    }
    if ((b >> 5) == 0x6u) {
        return 2;
    }
    if ((b >> 4) == 0xEu) {
        return 3;
    }
    if ((b >> 3) == 0x1Eu) {
        return 4;
    }
    return 1;
}

size_t wifi_fit_text(const char *in, char *out, size_t cap, int16_t max_px)
{
    if (out == NULL || cap == 0) {
        return 0;
    }
    if (in == NULL) {
        out[0] = '\0';
        return 0;
    }
    size_t n = strlen(in);
    if (font_ui_text_width(in) <= max_px) {
        size_t cp = (n < cap) ? n : cap - 1;
        memcpy(out, in, cp);
        out[cp] = '\0';
        return cp;
    }
    static const char ELL[] = "\xE2\x80\xA6";   /* U+2026 */
    const size_t ell = sizeof(ELL) - 1;          /* 3 bytes */
    if (cap <= ell) {
        out[0] = '\0';
        return 0;
    }
    char tmp[96];
    size_t best = 0;
    size_t cut = 0;
    while (in[cut] != '\0') {
        cut += utf8_step(in + cut);
        if (cut + ell + 1 > sizeof tmp || cut + ell + 1 > cap) {
            break;
        }
        memcpy(tmp, in, cut);
        memcpy(tmp + cut, ELL, ell + 1);
        if ((int16_t)font_ui_text_width(tmp) <= max_px) {
            best = cut;
        } else {
            break;
        }
    }
    if (best == 0) {
        out[0] = '\0';
        return 0;
    }
    memcpy(out, in, best);
    memcpy(out + best, ELL, ell + 1);
    return best + ell;
}

/* centred text line on the black WiFi-setting background */
static void wifi_text(int16_t y, const char *s, uint16_t col)
{
    text_draw(SCREEN_W / 2, y, s, col, ANCHOR_MT, V1_COL_BG);
}

/* QR symbol: white box [28,213)x[40,225) (185x185) + 29x29 modules at
 * s = 5 px from (48,60).  Band-composed in 24 draws of 8 rows (rows 40..224);
 * never materialised as a 185x185 RGB565 block (68,450 B) - SPEC §5. */
static void wifi_qr_paint(const wifi_qr_t *qr)
{
    const uint16_t wbg = wire_of(V1_COL_BG);
    const uint16_t wwhite = wire_of(V1_COL_FACE);   /* 0xEF9D white */
    const uint16_t wblack = wire_of(V1_COL_BG);     /* 0x0000 black */
    for (int16_t by = WIFI_QR_BOX_Y; by < WIFI_QR_BOX_Y + WIFI_QR_BOX_PX;
         by = (int16_t)(by + BAND_ROWS)) {
        for (int16_t r = 0; r < BAND_ROWS; r++) {
            int16_t row = (int16_t)(by + r);
            uint16_t *line = &s_band[r * SCREEN_W];
            for (int16_t x = 0; x < SCREEN_W; x++) {
                line[x] = wbg;
            }
            if (row < WIFI_QR_BOX_Y || row >= WIFI_QR_BOX_Y + WIFI_QR_BOX_PX) {
                continue;
            }
            for (int16_t x = WIFI_QR_BOX_X; x < WIFI_QR_BOX_X + WIFI_QR_BOX_PX; x++) {
                line[x] = wwhite;
            }
            if (row < WIFI_QR_SYM_Y || row >= WIFI_QR_SYM_Y + WIFI_QR_SYMBOL_PX) {
                continue;
            }
            int my = (row - WIFI_QR_SYM_Y) / WIFI_QR_MODULE_PX;
            for (int mx = 0; mx < WIFI_QR_SIZE; mx++) {
                if (!wifi_qr_module(qr, mx, my)) {
                    continue;
                }
                int16_t x0 = (int16_t)(WIFI_QR_SYM_X + mx * WIFI_QR_MODULE_PX);
                for (int16_t dx = 0; dx < WIFI_QR_MODULE_PX; dx++) {
                    line[x0 + dx] = wblack;
                }
            }
        }
        if (!s_port->draw(s_port->ctx, 0, by, SCREEN_W,
                          (int16_t)(by + BAND_ROWS), s_band)) {
            s_draw_err++;
            ESP_LOGE(TAG, "wifi qr band y=%d draw failed (%lu total)",
                     (int)by, (unsigned long)s_draw_err);
            continue;
        }
        if (!s_port->flush_wait(s_port->ctx, 100)) {
            s_draw_err++;
        }
    }
}

/* Paints the WiFi Setting scene WITHOUT the QR symbol (bg + all text). */
void render_wifi_text(const wifi_view_t *v)
{
    if (s_port == NULL || v == NULL) {
        return;
    }
    s_prev.valid = 0;                  /* the panel no longer shows HOME */
    fill_rect(0, 0, SCREEN_W, SCREEN_H, V1_COL_BG);

    char buf[96];
    char fit[64];
    const char *ssid = (v->ssid != NULL) ? v->ssid : "";

    switch (v->scene) {
    case WIFI_SCENE_QR:
    case WIFI_SCENE_WAIT: {
        const char *ap_ssid = (v->ap_ssid != NULL) ? v->ap_ssid : "";
        const char *ap_pass = (v->ap_pass != NULL) ? v->ap_pass : "";
        wifi_text(WS_TITLE_Y, "WiFi Setting", V1_COL_INK);
        wifi_text(WS_HINT_Y, (v->scene == WIFI_SCENE_QR)
                                 ? "掃描 QR 加入 Wi-Fi"
                                 : "已連線，請在手機完成設定",
                  V1_COL_INK);
        snprintf(buf, sizeof buf, "密碼 %s", ap_pass);
        wifi_text(WS_PASS_Y, buf, V1_COL_ACCENT);
        /* SSID line `Wi-Fi <ap-ssid>`; when the full line would exceed the
         * 240 px screen the bare SSID is printed instead (SPEC §3.2). */
        snprintf(buf, sizeof buf, "Wi-Fi %s", ap_ssid);
        if (font_ui_text_width(buf) > SCREEN_W) {
            snprintf(buf, sizeof buf, "%s", ap_ssid);
        }
        wifi_text(WS_SSID_Y, buf, V1_COL_INK);
        draw_footer("長按 OK 返回");
        break;
    }
    case WIFI_SCENE_JOIN:
        wifi_text(WS_JOIN_TITLE_Y, "連線中…", V1_COL_INK);
        wifi_fit_text(ssid, fit, sizeof fit, SCREEN_W - 16);
        wifi_text(WS_JOIN_SSID_Y, fit, V1_COL_INK);
        fill_rr((int16_t)(SCREEN_W / 2 - 20), WS_JOIN_DOT_Y, 8, 8, 4,
                V1_COL_ACCENT);
        fill_rr((int16_t)(SCREEN_W / 2 - 4), WS_JOIN_DOT_Y, 8, 8, 4,
                V1_COL_SAGE);
        fill_rr((int16_t)(SCREEN_W / 2 + 12), WS_JOIN_DOT_Y, 8, 8, 4,
                V1_COL_SAGE);
        draw_footer("長按 OK 返回");
        break;
    case WIFI_SCENE_OK:
    case WIFI_SCENE_DONE:
        wifi_text(WS_OK_TITLE_Y, "已連線", V1_COL_SAGE);
        wifi_fit_text(ssid, fit, sizeof fit, SCREEN_W - 16);
        wifi_text(WS_OK_SSID_Y, fit, V1_COL_INK);
        snprintf(buf, sizeof buf, "IP %s",
                 (v->ip != NULL && v->ip[0] != '\0') ? v->ip : "--");
        wifi_text(WS_OK_IP_Y, buf, V1_COL_ACCENT);
        if (v->scene == WIFI_SCENE_DONE) {
            wifi_text(WS_OK_HINT_Y, "OK 重新設定", V1_COL_INK);
        }
        draw_footer("長按 OK 返回");
        break;
    case WIFI_SCENE_FAIL_PASS:
    case WIFI_SCENE_FAIL_NOTFOUND:
    case WIFI_SCENE_FAIL_OTHER:
    case WIFI_SCENE_TIMEOUT: {
        const char *big = "連線失敗";
        const char *small = NULL;
        if (v->scene == WIFI_SCENE_FAIL_PASS) {
            big = "無法連線";
            small = "密碼錯誤？";
        } else if (v->scene == WIFI_SCENE_FAIL_NOTFOUND) {
            big = "找不到此 Wi-Fi";
            small = "請用 2.4 GHz";
        } else if (v->scene == WIFI_SCENE_TIMEOUT) {
            big = "逾時";
            small = "按 OK 重試";
        }
        wifi_text(WS_OK_TITLE_Y, big, V1_COL_INK);
        if (small != NULL) {
            wifi_text(WS_OK_SSID_Y, small, V1_COL_INK);
        }
        wifi_text(WS_OK_HINT_Y, "OK 重試", V1_COL_ACCENT);
        draw_footer("長按 OK 返回");
        break;
    }
    case WIFI_SCENE_NONE:
    default:
        break;
    }
}

/* Paints ONLY the QR symbol box: white 185x185 patch [28,213)x[40,225) and
 * the 29x29 modules (s=5) from (48,60) in 24 band-compose draws of 8 rows.
 * The device times exactly this call for `wf: qr draw ms=` (SPEC §4.5:
 * "QR 繪完（24 band compose 完成）"). */
void render_wifi_qr(const char *ap_ssid, const char *ap_pass)
{
    if (s_port == NULL) {
        return;
    }
    char payload[64];
    wifi_qr_t qr;
    if (ap_ssid == NULL || ap_pass == NULL) {
        return;
    }
    if (wifi_qr_payload(ap_ssid, ap_pass, payload, sizeof payload) <= 0) {
        return;
    }
    if (!wifi_qr_encode(payload, &qr)) {
        return;
    }
    wifi_qr_paint(&qr);
}

/* Full scene = text part then (for ws_qr / ws_wait) the QR last. */
void render_wifi(const wifi_view_t *v)
{
    render_wifi_text(v);
    if (v != NULL && (v->scene == WIFI_SCENE_QR ||
                      v->scene == WIFI_SCENE_WAIT)) {
        render_wifi_qr(v->ap_ssid, v->ap_pass);
    }
}
