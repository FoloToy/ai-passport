// app_render.c - CARDHOME-V1.2 direct renderer (SPEC v1.2 v0.5) + WIFISET-V1
// card scenes (WIFISET-V1 v0.5.3).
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
// Text goes through font_ui_compose(): each text line fills only its own
// horizontal window with the flat colour behind it, composes the glyphs of
// one 8-row band and issues one draw per band that got ink.
//
// V1.2 partial redraw (SPEC v1.2 §7.1): render_home_grid_partial() repaints
// only the preview panel, the two cells whose border changed, the rail dots
// and (when it follows the selection) the right hint / battery through the
// same primitives, so the result equals a full frame of the new state.  The
// 8-row band buffer s_band stays the only frame-sized scratch (3.75 KB).
#include "app_render.h"

#include "font_ui.h"
#include "render_port.h"
#include "wifi_qr.h"

#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "render";

#define BAND_ROWS    8
#define TEXT_CELL_H  16     /* glyph cell rows y..y+15 */
#define SCREEN_W     240
#define SCREEN_H     320

static uint16_t s_band[SCREEN_W * BAND_ROWS];   /* 240*8*2 = 3.75 KB */
static const render_port_t *s_port;             /* mock-injectable surface */
static uint32_t s_draw_err;                     /* failed draw / flush timeouts */

/* ---- HOME_GRID partial redraw state (SPEC v1.2 §7.1) ------------------- */
static int16_t s_band_y = -1;                   /* >=0: compose into s_band */
static struct {
    uint8_t sel;                /* selected card of the painted HOME_GRID   */
    uint8_t avail;              /* available[3] bit mask of that frame      */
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
    if (s_band_y >= 0) {
        /* band-compose: write the rows inside the band, no draw yet */
        int16_t y0 = (y > s_band_y) ? y : s_band_y;
        int16_t y1 = (int16_t)(y + h);
        if (y1 > s_band_y + BAND_ROWS) {
            y1 = (int16_t)(s_band_y + BAND_ROWS);
        }
        for (int16_t r = y0; r < y1; r++) {
            uint16_t *dst = &s_band[(r - s_band_y) * SCREEN_W + x];
            for (int16_t i = 0; i < w; i++) {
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
    if (s_band_y >= 0) {
        /* band-compose: only the band this text line touches */
        if (y + TEXT_CELL_H <= s_band_y || y >= s_band_y + BAND_ROWS) {
            return;
        }
        for (int16_t r = 0; r < BAND_ROWS; r++) {
            for (int16_t i = 0; i < bw; i++) {
                s_band[r * SCREEN_W + bx + i] = wbg;
            }
        }
        (void)font_ui_compose(pen, y, s, wcol, s_band, 0, s_band_y, SCREEN_W,
                              BAND_ROWS);
        return;
    }
    for (int16_t by = (int16_t)(y & ~7); by < y + TEXT_CELL_H;
         by = (int16_t)(by + BAND_ROWS)) {
        if (by < 0 || by + BAND_ROWS > SCREEN_H) {
            continue;
        }
        for (int16_t i = 0; i < (int16_t)(bw * BAND_ROWS); i++) {
            s_band[i] = wbg;
        }
        if (font_ui_compose(pen, y, s, wcol, s_band, bx, by, bw, BAND_ROWS) == 0) {
            continue;
        }
        if (!s_port->draw(s_port->ctx, bx, by, (int16_t)(bx + bw),
                          (int16_t)(by + BAND_ROWS), s_band)) {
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

/* ---------------------- CARDHOME-V1.2 HOME_GRID paint -------------------- */
/* SPEC v1.2 §7.1/§7.4, DESIGN §1-§5: status bar (battery top-left, rail pill
 * right), 2x2 icon grid (fourth cell blank), preview panel under the grid and
 * the bottom hint line.  render_home_grid() paints the whole frame; the
 * selection path (render_home_grid_partial) repaints only the preview panel
 * and the cells whose border changes (+ rail dots and the right hint when
 * they follow the selection) and produces exactly the pixels of a full frame
 * of the new state. */

static const uint16_t s_v12_fill[3] = { V1_COL_FACE, V1_COL_POKE,
                                        V1_COL_SAGE };
static const char *const s_v12_name[3] = { "Face", "PokeMCP", "WiFi Setting" };
static const char *const s_v12_short[3] = { "Face", "Poke", "WiFi" };
static const char *const s_v12_sub[3] = { "待機臉", "手動模式", "掃描配網" };

void home_grid_layout(home_grid_layout_t *out)
{
    for (int i = 0; i < V12_CELL_COUNT; i++) {
        out->cell[i].x = (int16_t)(V12_GRID_X + (i % 2) * V12_CELL_STEP);
        out->cell[i].y = (int16_t)(V12_GRID_Y + (i / 2) * V12_CELL_STEP);
        out->cell[i].w = V12_CELL;
        out->cell[i].h = V12_CELL;
    }
    out->panel = (home_rect_t){ V12_PANEL_X, V12_PANEL_Y, V12_PANEL_W,
                                V12_PANEL_H };
    out->pill = (home_rect_t){ V12_PILL_X, V12_PILL_Y, V12_PILL_W, V12_PILL_H };
    out->rail = (home_rect_t){ V12_RAIL_X, V12_RAIL_Y, V12_RAIL_W, V12_RAIL_H };
    for (int k = 0; k < 3; k++) {
        out->dot[k] = (home_rect_t){
            (int16_t)(V12_RAIL_DOT_X0 + k * V12_RAIL_DOT_STEP),
            V12_RAIL_DOT_Y, V12_RAIL_DOT, V12_RAIL_DOT
        };
    }
    out->batt = (home_rect_t){ V12_BATT_X, V12_BATT_Y, V12_BATT_W, V12_BATT_H };
}

/* WiFi Setting glyph (DESIGN §4): INK arcs r = 11/7/3 (stroke 2 px) opening
 * upward inside a +/-45 deg wedge around the vertical, fan origin (cx, cy),
 * plus the Ø4 centre dot. */
static void v12_arc_up(int16_t cx, int16_t cy, int16_t r, int16_t width,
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

/* Face glyph (DESIGN §4): INK rounded square 20x20 r4, two BG eye ellipses
 * (4x3) and the BG smile arc (width 10, 20..160 deg). */
static void v12_icon_face(int16_t cx, int16_t cy)
{
    fill_rr((int16_t)(cx - 10), (int16_t)(cy - 10), 20, 20, 4, V1_COL_INK);
    fill_ellipse((int16_t)(cx - 6), (int16_t)(cy - 4), 4, 3, V1_COL_BG);
    fill_ellipse((int16_t)(cx + 2), (int16_t)(cy - 4), 4, 3, V1_COL_BG);
    fill_arc_sym((int16_t)(cx - 5), cy, 11, 10, 2, 34202, 93969, V1_COL_BG);
}

/* PokeMCP glyph (DESIGN §4, U3 closed): neutral handheld - INK rounded
 * rectangle 20x16 r3 outline 2 px, left D-pad (2x8 + 8x2) at (-6,0), two
 * 2x2 INK buttons at (+5,-3) and (+8,+2). */
static void v12_icon_poke(int16_t cx, int16_t cy)
{
    rr_outline((int16_t)(cx - 10), (int16_t)(cy - 8), 20, 16, 3, 2, V1_COL_INK);
    fill_rect((int16_t)(cx - 7), (int16_t)(cy - 4), 2, 8, V1_COL_INK);
    fill_rect((int16_t)(cx - 10), (int16_t)(cy - 1), 8, 2, V1_COL_INK);
    fill_rect((int16_t)(cx + 4), (int16_t)(cy - 4), 2, 2, V1_COL_INK);
    fill_rect((int16_t)(cx + 7), (int16_t)(cy + 1), 2, 2, V1_COL_INK);
}

/* WiFi Setting glyph: three arcs + centre dot, fan origin (cx, cy+3). */
static void v12_icon_wifi(int16_t cx, int16_t cy)
{
    int16_t oy = (int16_t)(cy + 3);
    v12_arc_up(cx, oy, 11, 2, V1_COL_INK);
    v12_arc_up(cx, oy, 7, 2, V1_COL_INK);
    v12_arc_up(cx, oy, 3, 2, V1_COL_INK);
    fill_ellipse((int16_t)(cx - 2), (int16_t)(cy + 1), 4, 4, V1_COL_INK);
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
    text_draw(V12_BATT_PCT_X, V12_BATT_PCT_Y, buf, V1_COL_INK, ANCHOR_LT,
              V1_COL_BG);
    /* clear the icon box (outline + nub) so a shrinking charge bar leaves
     * no residue on the selection / battery-repaint path */
    fill_rect(L->batt.x, L->batt.y,
              (int16_t)(L->batt.w + V12_BATT_NUB_W + 1), L->batt.h,
              V1_COL_BG);
    rr_outline(L->batt.x, L->batt.y, L->batt.w, L->batt.h, 3, 2, V1_COL_INK);
    fill_rect(V12_BATT_NUB_X, (int16_t)(L->batt.y + 3), V12_BATT_NUB_W,
              V12_BATT_NUB_H, V1_COL_INK);
    int iw = (int)((20 * (int)pct + 50) / 100);
    if (iw < 1) {
        iw = 1;
    }
    fill_rect((int16_t)(L->batt.x + 3), (int16_t)(L->batt.y + 3),
              (int16_t)iw, 6, V1_COL_INK);
}

/* Right status: ACCENT rail pill [184,232)x[12,32) with 3 dots; the dot of
 * the selected card is BG, the other two INK (AC-09). */
static void grid_rail_paint(const home_grid_layout_t *L, uint8_t sel)
{
    fill_rr(L->rail.x, L->rail.y, L->rail.w, L->rail.h, V12_RAIL_R,
            V1_COL_ACCENT);
    for (int k = 0; k < 3; k++) {
        fill_ellipse(L->dot[k].x, L->dot[k].y, L->dot[k].w, L->dot[k].h,
                     (k == (int)sel) ? V1_COL_BG : V1_COL_INK);
    }
}

/* One grid cell: TILE fill, border (ACCENT 3 px when selected, card colour
 * 2 px when available, NEW_GREY 2 px when preparing), icon at (cx, y0+18),
 * short label at y0+36.  Cell 3 is the blank cell (NEW_BLANK + 1 px TILE
 * outline, no icon, no text). */
static void grid_cell_paint(const home_grid_layout_t *L, int idx, uint8_t sel,
                            uint8_t avail)
{
    const home_rect_t *r = &L->cell[idx];
    if (idx == V12_CELL_COUNT - 1) {
        fill_rr(r->x, r->y, r->w, r->h, V12_CELL_R, V12_COL_NEW_BLANK);
        rr_outline(r->x, r->y, r->w, r->h, V12_CELL_R, 1, V1_COL_TILE);
        return;
    }
    fill_rr(r->x, r->y, r->w, r->h, V12_CELL_R, V1_COL_TILE);
    uint16_t edge;
    int16_t ew;
    if (idx == (int)sel) {
        edge = V1_COL_ACCENT;
        ew = 3;
    } else if ((avail & (1u << idx)) != 0u) {
        edge = s_v12_fill[idx];
        ew = 2;
    } else {
        edge = V12_COL_NEW_GREY;
        ew = 2;
    }
    rr_outline(r->x, r->y, r->w, r->h, V12_CELL_R, ew, edge);
    int16_t cx = (int16_t)(r->x + r->w / 2);
    int16_t cy = (int16_t)(r->y + V12_ICON_DY);
    if (idx == V1_CARD_FACE) {
        v12_icon_face(cx, cy);
    } else if (idx == V1_CARD_POKEMCP) {
        v12_icon_poke(cx, cy);
    } else {
        v12_icon_wifi(cx, cy);
    }
    text_draw(cx, (int16_t)(r->y + V12_CELL_LABEL_DY), s_v12_short[idx],
              V1_COL_INK, ANCHOR_MT, V1_COL_TILE);
}

/* Preview panel [28,212)x[196,292): available card = card colour fill +
 * full name (py0+14) + subtitle (py0+34) + `OK 開始` pill [84,156)x[254,278);
 * preparing = NEW_GREY fill + full name (py0+20) + `準備中` (py0+44), no pill.
 * Text colours: Face / WiFi TILE, PokeMCP INK, preparing TILE. */
static void grid_panel_paint(const home_grid_layout_t *L, uint8_t sel,
                             uint8_t avail)
{
    const home_rect_t *p = &L->panel;
    int id = (int)sel;
    bool av = (avail & (1u << id)) != 0u;
    uint16_t fill = av ? s_v12_fill[id] : V12_COL_NEW_GREY;
    uint16_t tcol = (av && id == V1_CARD_POKEMCP) ? V1_COL_INK : V1_COL_TILE;
    int16_t cx = (int16_t)(p->x + p->w / 2);
    fill_rr(p->x, p->y, p->w, p->h, V12_PANEL_R, fill);
    if (av) {
        text_draw(cx, (int16_t)(p->y + 14), s_v12_name[id], tcol, ANCHOR_MT,
                  fill);
        text_draw(cx, (int16_t)(p->y + 34), s_v12_sub[id], tcol, ANCHOR_MT,
                  fill);
        fill_rr(L->pill.x, L->pill.y, L->pill.w, L->pill.h, V12_PILL_R,
                V1_COL_TILE);
        text_draw(cx, (int16_t)(L->pill.y + 4), "OK 開始", V1_COL_INK,
                  ANCHOR_MT, V1_COL_TILE);
    } else {
        text_draw(cx, (int16_t)(p->y + 20), s_v12_name[id], tcol, ANCHOR_MT,
                  fill);
        text_draw(cx, (int16_t)(p->y + 44), "準備中", tcol, ANCHOR_MT, fill);
    }
}

/* Right bottom hint `OK 開始` (SAGE) only when the selected card is
 * available; whole text window cleared to BG when it is not (AC-05). */
static void grid_hint_right_paint(bool show)
{
    int16_t total = font_ui_text_width("OK 開始");
    int16_t x0 = (int16_t)(V12_HINT_RIGHT_X - total - 4);
    int16_t x1 = (int16_t)(V12_HINT_RIGHT_X + 4);
    fill_rect(x0, V12_HINT_Y, (int16_t)(x1 - x0), TEXT_CELL_H, V1_COL_BG);
    if (show) {
        text_draw(V12_HINT_RIGHT_X, V12_HINT_Y, "OK 開始", V1_COL_SAGE,
                  ANCHOR_RT, V1_COL_BG);
    }
}

static void grid_hints_paint(uint8_t sel, uint8_t avail)
{
    text_draw(V12_HINT_LEFT_X, V12_HINT_Y, "UP/DOWN 切換", V1_COL_INK,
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
    home_grid_layout_t L;
    home_grid_layout(&L);
    s_band_y = -1;
    fill_rect(0, 0, SCREEN_W, SCREEN_H, V1_COL_BG);
    grid_batt_paint(&L, battery_pct);
    grid_rail_paint(&L, sel);
    for (int i = 0; i < V12_CELL_COUNT; i++) {
        grid_cell_paint(&L, i, sel, avail);
    }
    grid_panel_paint(&L, sel, avail);
    grid_hints_paint(sel, avail);
    s_prev.sel = sel;
    s_prev.avail = avail;
    s_prev.battery = battery_pct;
    s_prev.valid = 1;
}

void render_home_grid_partial(uint8_t sel, uint8_t avail, uint8_t battery_pct)
{
    if (s_port == NULL) {
        return;
    }
    if (sel > V1_CARD_WIFI) {
        sel = 0;
    }
    if (!s_prev.valid) {
        render_home_grid(sel, avail, battery_pct);   /* no base frame: full */
        return;
    }
    home_grid_layout_t L;
    home_grid_layout(&L);
    uint8_t old_sel = s_prev.sel;
    bool old_av = (s_prev.avail & (1u << old_sel)) != 0u;
    bool new_av = (avail & (1u << sel)) != 0u;
    if (s_prev.avail != avail) {
        for (int i = 0; i < V12_CELL_COUNT; i++) {
            grid_cell_paint(&L, i, sel, avail);
        }
    } else if (old_sel != sel) {
        grid_cell_paint(&L, (int)old_sel, sel, avail);
        grid_cell_paint(&L, (int)sel, sel, avail);
    }
    if (old_sel != sel || s_prev.avail != avail) {
        grid_rail_paint(&L, sel);
        if (old_av != new_av) {
            grid_hint_right_paint(new_av);
        }
    }
    grid_panel_paint(&L, sel, avail);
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
    const uint16_t wwhite = wire_of(V1_COL_FACE);   /* 0xEF19 white */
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
