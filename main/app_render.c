// app_render.c - direct renderer for the Mochi card shell + face.
//
// All scenes (C face, B cards, debug color page) are composed from span
// fills pushed through an injectable render_port (render_port.h). On the
// device the port wraps esp_lcd_panel_draw_bitmap and the 8-row band
// buffer s_band; host tests drive the same code against a mock surface
// (DEF-20261222-LCD-01, tests/test_render_port.c + visual loop L0 in
// tests/test_render_golden.c).
//
// 2026-12-23 note: this file was rebuilt after an accidental working-tree
// loss. The band pipeline, isqrt, face and card scene code are the
// reviewed fix1 implementations; fill_rr's span-run merge, icon_draw and
// vname were rewritten to the same geometry contracts (corner spans are
// exact, runs are merged per equal inset) since their exact bodies were
// not recoverable. Golden images must be regenerated from THIS build.
#include "app_render.h"

#include "fw_types.h"
#include "font_ui.h"
#include "render_port.h"

#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "render";

#define BAND_ROWS 8
static uint16_t s_band[FW_SCREEN_W * BAND_ROWS];   /* 240*8*2 = 3.75 KB */
static const render_port_t *s_port;                /* mock-injectable surface */
static uint32_t s_draw_err;                        /* failed draw_bitmap calls */

void render_attach_port(const render_port_t *port)
{
    s_port = port;
}

uint32_t render_draw_error_count(void)
{
    return s_draw_err;
}

/* RGB565 palette (precomputed) */
#define COL_BG      0x0862u   /* #0E0E14 backdrop                    */
#define COL_CARD_BG 0x1083u   /* #14121A card interior                */
#define COL_PREP    0x2CF1u   /* #2E9E8F teal (prep card)            */
#define COL_POST    0xED07u   /* #E8A33D amber (postcard card)       */
#define COL_STAT    0x7B5Bu   /* #7C6BD9 violet (status card)        */
#define COL_CREAM   0xF718u   /* #F2E3C6 face body                   */
#define COL_DARK    0x0000u
#define COL_WHITE   0xFFFFu
#define COL_GRAY    0x630Cu   /* dim text                            */
#define COL_ACCENT  0xF800u   /* progress fill                       */
#define COL_BLUSH   0xFD18u   /* pink blush                          */

/* --------------------------- primitive fills ----------------------------- */

static void fill_rows(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t col)
{
    if (s_port == NULL || w <= 0 || h <= 0 || x < 0 || y < 0 ||
        x + w > FW_SCREEN_W || y + h > FW_SCREEN_H) {
        return;
    }
    /* ST7789 reads big-endian RGB565 off the wire; the host buffer is LE.
     * (The LVGL path gets this via its flush swap_bytes flag; raw
     * esp_lcd_panel_draw_bitmap does not swap.) */
    uint16_t wire = (uint16_t)((col << 8) | (col >> 8));
    for (int16_t yy = 0; yy < h; yy += BAND_ROWS) {
        int16_t rows = (h - yy < BAND_ROWS) ? (int16_t)(h - yy) : BAND_ROWS;
        /* draw_bitmap expects w*rows CONTIGUOUS pixels, not a fixed
         * 240-stride band row: stepping by w keeps every narrow span
         * (160 px face, 16 px eyes, text runs) aligned.
         * w*rows <= FW_SCREEN_W * BAND_ROWS == sizeof(s_band)/2, safe. */
        for (int16_t r = 0; r < rows; r++) {
            for (int16_t i = 0; i < w; i++) {
                s_band[r * w + i] = wire;
            }
        }
        /* End coordinates are EXCLUSIVE: the ST7789 driver sends
         * (x_end - x_start) * (y_end - y_start) pixels and programs
         * CASET/RASET to end-1. Inclusive ends lost the last row/column
         * of every span and rejected all 1 px draws outright.
         * The return value is checked (never silently swallowed); the
         * SPI color transfer is queued DMA, so wait for trans-done
         * before this buffer is reused by the next band. */
        if (!s_port->draw(s_port->ctx, x, y + yy, x + w, y + yy + rows,
                          s_band)) {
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

/* bridge for the generated font blitter (font_ui.c): one glyph row run.
 * 1 px tall spans were rejected outright before the exclusive-end fix, so
 * text exercises exactly the geometry the regression suite guards. */
void font_ui_paint_run(int16_t x, int16_t y, int16_t w, uint16_t col)
{
    fill_rect(x, y, w, 1, col);
}

/* exact integer sqrt for the corner spans (r <= 48 here, v <= 48*48).
 * The old bit-hack mis-initialised its power-of-4 scan (isqrt(16)=3,
 * isqrt(100)=7) and skewed every corner row; this trivial loop is
 * obviously correct and <= 48 iterations at <= 2*48 calls per fill_rr.
 * Exposed (non-static) for the host regression suite (TC-RENDER-005). */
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
    fill_rect(x, y + r, w, h - 2 * r, col);

    /* corner offset for row j measured from the round edge (0..r-1) */
    int16_t span[48];
    for (int16_t j = 0; j < r; j++) {
        uint32_t dy = (uint32_t)(r - j) - 1u;          /* inner-most offset */
        uint32_t v = (uint32_t)r * (uint32_t)r - dy * dy;
        int16_t dx = (v == 0u) ? r : (int16_t)((uint32_t)r - isqrt32(v));
        if (dx > r) dx = r;
        if (dx < 0) dx = 0;
        span[j] = dx;
    }

    /* merge consecutive rows with the same inset into one fill each, top
     * rows and their mirror at the bottom. dxv <= r <= w/2, so
     * w - 2*dxv >= 0 and the span never crosses the middle. */
    int16_t run_start = 0;
    for (int16_t j = 1; j <= r; j++) {
        if (j != r && span[j] == span[run_start]) {
            continue;
        }
        int16_t dxv = span[run_start];
        int16_t len = j - run_start;
        int16_t spanw = (int16_t)(w - 2 * dxv);
        if (spanw > 0) {
            fill_rect(x + dxv, y + run_start, spanw, len, col);
            fill_rect(x + dxv, y + h - j, spanw, len, col);
        }
        run_start = j;
    }
}

/* card title: opaque text on the card interior (bg runs behind glyphs) */
static void vname(int16_t x, int16_t y, const char *s, uint16_t col)
{
    font_ui_text(x, y, s, col, 0u);
}

/* ------------------------------ icons ------------------------------------ */

/* 18x18 cell glyphs drawn from primitives; decorative, single colour. */
static void icon_draw(int16_t x, int16_t y, uint8_t icon, uint16_t col)
{
    switch (icon) {
    case CF_ICON_POKEBALL: {
        fill_rr(x + 3, y + 3, 12, 12, 6, col);
        fill_rect(x + 3, y + 8, 12, 2, COL_CARD_BG);   /* split band */
        fill_rect(x + 7, y + 7, 4, 4, COL_CARD_BG);    /* centre button */
        break;
    }
    case CF_ICON_LETTER:                                  /* envelope */
        fill_rect(x, y + 3, 18, 1, col);
        fill_rect(x, y + 14, 18, 1, col);
        fill_rect(x, y + 3, 1, 12, col);
        fill_rect(x + 17, y + 3, 1, 12, col);
        for (int16_t i = 0; i < 9; i++) {
            fill_rect(x + i, y + 4 + i, 1, 1, col);     /* left flap  */
            fill_rect(x + 17 - i, y + 4 + i, 1, 1, col); /* right flap */
        }
        break;
    case CF_ICON_SWORDS:                                  /* crossed swords */
        for (int16_t i = 0; i < 14; i++) {
            fill_rect(x + 2 + i, y + 2 + i, 2, 1, col);
            fill_rect(x + 2 + i, y + 15 - i, 2, 1, col);
        }
        break;
    case CF_ICON_HEART:
        fill_rr(x, y + 2, 9, 9, 4, col);
        fill_rr(x + 9, y + 2, 9, 9, 4, col);
        for (int16_t i = 0; i < 8; i++) {                /* tapering tip */
            fill_rect(x + i, y + 10 + i, (int16_t)(18 - 2 * i), 1, col);
        }
        break;
    case CF_ICON_BATTERY:
        fill_rect(x, y + 4, 16, 1, col);
        fill_rect(x, y + 13, 16, 1, col);
        fill_rect(x, y + 4, 1, 10, col);
        fill_rect(x + 15, y + 4, 1, 10, col);
        fill_rect(x + 16, y + 7, 2, 4, col);              /* nub */
        fill_rect(x + 3, y + 7, 8, 3, col);               /* charge bar */
        break;
    default: /* CF_ICON_PLANE */
        for (int16_t i = 0; i < 10; i++) {
            fill_rect(x + i, y + 10 - i, 2, 2, col);
        }
        fill_rect(x + 8, y, 4, 18, col);
        break;
    }
}

static void progress_bar(int16_t x, int16_t y, int16_t w, uint8_t pct, uint16_t col)
{
    fill_rect(x, y, w, 8, COL_CARD_BG);
    fill_rect(x, y, w, 1, COL_GRAY);
    fill_rect(x, y + 7, w, 1, COL_GRAY);
    fill_rect(x, y, 1, 8, COL_GRAY);
    fill_rect(x + w - 1, y, 1, 8, COL_GRAY);
    if (pct <= 100u) {
        int16_t fw = (int16_t)(((int32_t)w - 4) * pct / 100);
        fill_rect(x + 2, y + 2, fw, 4, col);
    }
}

/* ------------------------------ scene paints ------------------------------ */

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
    fill_rect(0, 0, FW_SCREEN_W, FW_SCREEN_H, COL_BG);
}

/* Five-band self-test page (visual loop L1/L2): pure RGB565 primaries in
 * 64-row bands. The boot dump of this page auto-judges byte swap in the
 * decoder (red band must read 0x00F8 on the wire); panel-side faults
 * (INVERT_COLOR, MADCTL/BGR, backlight) are invisible pre-SPI and stay
 * with the L2 photo check. Compiled for all builds (tiny; unreferenced
 * code is gc-sectioned out of release images). */
void render_colorpage(void)
{
    fill_rect(0,   0, FW_SCREEN_W, 64, 0xF800u);   /* red   */
    fill_rect(0,  64, FW_SCREEN_W, 64, 0x07E0u);   /* green */
    fill_rect(0, 128, FW_SCREEN_W, 64, 0x001Fu);   /* blue  */
    fill_rect(0, 192, FW_SCREEN_W, 64, 0xFFFFu);   /* white */
    fill_rect(0, 256, FW_SCREEN_W, 64, 0x0000u);   /* black */
}

void render_face(const face_ctx_t *f)
{
    fill_rect(0, 0, FW_SCREEN_W, FW_SCREEN_H, COL_BG);
    fill_rr(40, 80, 160, 160, 48, COL_CREAM);

    face_frame_t fr = face_frame(f);
    if (fr.eyes_open) {
        fill_rr(82, 132, 16, 26, 7, COL_DARK);
        fill_rr(142, 132, 16, 26, 7, COL_DARK);
    } else {
        fill_rect(78, 142, 24, 5, COL_DARK);
        fill_rect(138, 142, 24, 5, COL_DARK);
    }
    if (fr.mouth == 2) {            /* big smile + blush (HAPPY) */
        fill_rect(92, 192, 10, 4, COL_DARK);
        fill_rect(102, 198, 36, 4, COL_DARK);
        fill_rect(138, 192, 10, 4, COL_DARK);
        fill_rr(52, 168, 18, 10, 5, COL_BLUSH);
        fill_rr(170, 168, 18, 10, 5, COL_BLUSH);
    } else if (fr.mouth == 1) {     /* small smile (NORMAL) */
        fill_rect(102, 194, 10, 4, COL_DARK);
        fill_rect(112, 198, 16, 4, COL_DARK);
        fill_rect(128, 194, 10, 4, COL_DARK);
    } else {
        fill_rect(108, 198, 24, 4, COL_DARK);
    }
}

static uint16_t card_color(card_id_t id)
{
    switch (id) {
    case CARD_PREP:     return COL_PREP;
    case CARD_POSTCARD: return COL_POST;
    default:            return COL_STAT;
    }
}

/* UTF-8 literals below are all inside the UI charset subset
 * (tools/charset_ui.txt + ASCII); out-of-subset card payloads degrade to a
 * tofu box via font_ui_text(). */
static const char *card_name(card_id_t id)
{
    switch (id) {
    case CARD_PREP:     return "\xE6\xBA\x96\xE5\x82\x99\xE5\x8D\xA1";              /* 準備卡 */
    case CARD_POSTCARD: return "\xE6\x98\x8E\xE4\xBF\xA1\xE7\x89\x87\xE5\x8D\xA1";  /* 明信片卡 */
    default:            return "\xE7\x8B\x80\xE6\x85\x8B\xE5\x8D\xA1";              /* 狀態卡 */
    }
}

static void paint_card(int16_t x, card_id_t id, const shell_content_t *c)
{
    uint16_t col = card_color(id);
    fill_rr(x, CS_CARD_Y0, CS_CARD_W, CS_CARD_H, 12, col);
    fill_rr(x + 6, CS_CARD_Y0 + 6, CS_CARD_W - 12, CS_CARD_H - 12, 10, COL_CARD_BG);
    vname(x + 12, CS_CARD_Y0 + 16, card_name(id), col);

    int16_t tx = (int16_t)(x + 44);
    int16_t tw = (int16_t)(CS_CARD_W - 56);        /* content column */
    int16_t ty = CS_CARD_Y0 + 20;
    char buf[24];

    if (id == CARD_PREP) {
        font_ui_text(tx, ty,       "\xE9\x9A\x8A\xE4\xBC\x8D", COL_WHITE, FONT_UI_NO_BG); /* 隊伍 */
        font_ui_text(tx, ty + 34,  "\xE6\x89\x93\xE6\xB3\x95", COL_WHITE, FONT_UI_NO_BG); /* 打法 */
        font_ui_text(tx, ty + 68,  "\xE5\xA0\xB4\xE6\xAC\xA1", COL_WHITE, FONT_UI_NO_BG); /* 場次 */
        font_ui_text(tx, ty + 102, "\xE8\xB3\xBD\xE5\x88\xB6", COL_WHITE, FONT_UI_NO_BG); /* 賽制 */
        font_ui_text(tx, ty + 150, "\xE5\x87\xBA\xE7\x99\xBC", COL_GRAY, FONT_UI_NO_BG);  /* 出發 */
    } else if (id == CARD_POSTCARD) {
        if (c->has_postcard) {
            icon_draw(tx, ty, c->post.icon, COL_POST);
            font_ui_text(tx, ty + 28, c->post.title, COL_WHITE, FONT_UI_NO_BG);
            font_ui_text(tx, ty + 60, c->post.line, COL_GRAY, FONT_UI_NO_BG);
            if (c->post.progress != 255u) {
                progress_bar(tx, ty + 100, tw, c->post.progress, COL_ACCENT);
            }
        } else if (c->syncing) {
            font_ui_text(tx, ty,      "\xE5\x90\x8C\xE6\xAD\xA5\xE4\xB8\xAD", COL_WHITE, FONT_UI_NO_BG); /* 同步中 */
            font_ui_text(tx, ty + 34, "\xE8\xAB\x8B\xE7\xA8\x8D\xE5\x80\x99", COL_GRAY, FONT_UI_NO_BG);  /* 請稍候 */
        } else {
            font_ui_text(tx, ty,      "\xE7\x84\xA1\xE8\xB3\x87\xE6\x96\x99", COL_GRAY, FONT_UI_NO_BG);   /* 無資料 */
        }
    } else { /* CARD_STATUS */
        snprintf(buf, sizeof(buf), "\xE9\x9B\xBB\xE9\x87\x8F %3u%%", (unsigned)c->battery); /* 電量 */
        font_ui_text(tx, ty, buf, COL_WHITE, FONT_UI_NO_BG);
        font_ui_text(tx, ty + 34,
                     c->ble_connected ? "\xE8\x97\x8D\xE7\x89\x99 \xE9\x80\xA3\xE7\xB7\x9A"    /* 藍牙 連線 */
                                      : "\xE8\x97\x8D\xE7\x89\x99 \xE6\x96\xB7\xE7\xB7\x9A",  /* 藍牙 斷線 */
                     COL_WHITE, FONT_UI_NO_BG);
        snprintf(buf, sizeof(buf), "seq %lu", (unsigned long)c->seq);
        font_ui_text(tx, ty + 68, buf, COL_GRAY, FONT_UI_NO_BG);
        font_ui_text(tx, ty + 102,
                     c->out ? "\xE5\xA4\x96\xE5\x87\xBA\xE4\xB8\xAD"        /* 外出中 */
                            : "\xE4\xBC\x91\xE6\x81\xAF\xE4\xB8\xAD",      /* 休息中 */
                     COL_GRAY, FONT_UI_NO_BG);
    }
}

void render_shell(const card_shell_t *cs, const shell_content_t *c)
{
    fill_rect(0, 0, FW_SCREEN_W, FW_SCREEN_H, COL_BG);
    cs_rect_t cur, next;
    cs_layout(cs, &cur, &next);

    if (cs_switching(cs)) {
        /* old card sits still-ish underneath, incoming slides over it */
        paint_card(cur.x, (card_id_t)cs->cur, c);
        paint_card(next.x, (card_id_t)cs->pending, c);
    } else {
        paint_card(cur.x, cs_current(cs), c);
        if (!cs->entered) {
            /* idle peek: the right-switch target's edge at the right side */
            card_id_t peek = (card_id_t)((cs->cur + 1) % CARD_COUNT);
            fill_rr(next.x, next.y, CS_EDGE_PX, next.h, 12, card_color(peek));
        }
    }
}
