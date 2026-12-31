/* test_cardhome_v06.c - L0 host test for the CARDHOME-V0.6 HOME_GRID renderer
 * (SPEC CARDHOME-V0.6 v0.6 rev4 §7.1 / §7.4 / §10, DESIGN §1-§5).
 *
 * Drives the real app_render.c through a canvas render_port (no stubs of
 * drawing logic) and checks:
 *   - the HOME_GRID geometry table (home_grid_layout): 2x2 cells 64x64 gap 8
 *     at [52,116)x[48,112) Face, [124,188)x[48,112) Clock, [52,116)x[120,184)
 *     PokeMCP, [124,188)x[120,184) WiFi Setting (no blank cell), preview
 *     panel [28,212)x[196,292), pill [84,156)x[254,278), rail pill
 *     [184,232)x[12,32) with 4 dots (centres 191/202/213/224), battery
 *     outline [16,42)x[15,27)
 *   - the HOME_GRID states S1..S5, S9: palette whitelist (AC-12: 8 tokens +
 *     NEW_GREY, no NEW_BLANK), whole-cell card fill (Face/Clock/Poke/WiFi
 *     colours, NEW_GREY preparing), outside ACCENT ring (3 px, bbox +5,
 *     2 px BG gap), 32x32 glyph ink inside [cx-16,cx+16)x[y0+4,y0+36),
 *     short label at y0+40, preview panel fill/text/pill rules, bottom
 *     hints (right `OK 開始` only when the selected card is available),
 *     4 rail dots follow sel, battery top-left, no MOCHI text
 *   - the selection repaint render_home_grid_partial() is pixel-identical to
 *     a full render_home_grid() of the new state (0 px diff) for all twelve
 *     sel transitions, the availability change and the battery change; the
 *     host draw account for 0->1 and 1->2 is printed (AC-13 pre-flash)
 *   - the device capture scenes equal the full reference frame from a dirty
 *     canvas (dump semantics)
 *   - Face / PokeMCP pages are byte-identical to the RAK-4 PASS goldens
 * With an output directory argument it writes the v06 host-golden `.raw`
 * files (240x320 big-endian RGB565, <scene_id>.raw).
 *
 * Usage: test_cardhome_v06 [outdir]
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "app_render.h"
#include "font_ui.h"
#include "render_port.h"
#include "wifi_sm.h"
#include "wifiset_golden.h"

/* device wiring must not be pulled in on host */
const render_port_t *render_port_esp_lcd(void) { return NULL; }

#define W 240
#define H 320

static uint16_t s_canvas[H][W];      /* wire (byte-swapped) values as drawn */
static uint32_t s_draws;
static uint32_t s_draw_px;
static bool s_in_flight;
static int s_fails;
static uint16_t s_snap[H][W];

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

static uint16_t wire_of(uint16_t col)
{
    return (uint16_t)((col << 8) | (col >> 8));
}

static uint16_t px(int x, int y)
{
    assert(x >= 0 && x < W && y >= 0 && y < H);
    return wire_of(s_canvas[y][x]);
}

static void clear_canvas(void)
{
    memset(s_canvas, 0, sizeof(s_canvas));
    s_draws = 0;
    s_draw_px = 0;
}

static void dirty_canvas(void)
{
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            s_canvas[y][x] = wire_of(0x1234u);
        }
    }
    s_draws = 0;
    s_draw_px = 0;
}

static char s_outdir[400];

static void write_raw(const char *scene_id)
{
    if (s_outdir[0] == '\0') {
        return;
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.raw", s_outdir, scene_id);
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t v = px(x, y);   /* logical RGB565 */
            uint8_t be[2] = { (uint8_t)(v >> 8), (uint8_t)(v & 0xFF) };
            assert(fwrite(be, 1, 2, f) == 2);
        }
    }
    fclose(f);
}

/* ---------------------------- geometry (DESIGN §1) ---------------------- */

static void check_layout(void)
{
    home_grid_layout_t L;
    home_grid_layout(&L);
    expect(V06_CELL == 64 && V06_CELL_GAP == 8 && V06_CELL_STEP == 72,
           "cell 64 gap 8 step 72");
    const int16_t cx[4] = { 52, 124, 52, 124 };
    const int16_t cy[4] = { 48, 48, 120, 120 };
    for (int i = 0; i < 4; i++) {
        char msg[64];
        snprintf(msg, sizeof(msg), "cell[%d] = [%d,%d)x[%d,%d)", i, cx[i],
                 cx[i] + 64, cy[i], cy[i] + 64);
        expect(L.cell[i].x == cx[i] && L.cell[i].y == cy[i] &&
               L.cell[i].w == 64 && L.cell[i].h == 64, msg);
    }
    expect(L.cell[0].x + 64 + 8 == L.cell[1].x, "horizontal gutter 8");
    expect(L.cell[0].y + 64 + 8 == L.cell[2].y, "vertical gutter 8");
    expect(L.panel.x == 28 && L.panel.y == 196 && L.panel.w == 184 &&
           L.panel.h == 96, "panel [28,212)x[196,292)");
    expect(L.panel.y - (L.cell[2].y + 64) == 12, "grid-to-panel gap 12");
    expect(L.pill.x == 84 && L.pill.y == 254 && L.pill.w == 72 &&
           L.pill.h == 24, "pill [84,156)x[254,278)");
    expect(L.rail.x == 184 && L.rail.y == 12 && L.rail.w == 48 &&
           L.rail.h == 20, "rail pill [184,232)x[12,32)");
    for (int k = 0; k < 4; k++) {
        char msg[64];
        snprintf(msg, sizeof(msg), "rail dot %d centre x=%d y=22", k,
                 191 + 11 * k);
        expect(L.dot[k].x == 188 + 11 * k && L.dot[k].y == 19 &&
               L.dot[k].w == 6 && L.dot[k].h == 6, msg);
    }
    expect(L.dot[0].x == 188 && L.dot[3].x + 6 == 227,
           "dot set outer extent [188,227)");
    expect(L.batt.x == 16 && L.batt.y == 15 && L.batt.w == 26 &&
           L.batt.h == 12, "battery outline [16,42)x[15,27)");
    /* MIDNIGHT palette (DESIGN v0.7 §2): nine tokens, RGB565 (AC-12) */
    expect(V1_COL_BG == 0x0843u, "COL_BG 0x0843 token (v0.7)");
    expect(V1_COL_INK == 0xF77Cu, "COL_INK 0xF77C token (v0.7)");
    expect(V1_COL_FACE == 0xEF9Du, "COL_FACE 0xEF9D token (v0.7)");
    expect(V1_COL_CLOCK == 0xDD28u, "COL_CLOCK 0xDD28 token (v0.7)");
    expect(V1_COL_POKE == 0x1927u, "COL_POKE 0x1927 token (v0.7)");
    expect(V1_COL_ACCENT == 0xEA68u, "COL_ACCENT 0xEA68 token (v0.7)");
    expect(V1_COL_SAGE == 0xA536u, "COL_SAGE 0xA536 token (v0.7)");
    expect(V1_COL_TILE == 0x10A3u, "COL_TILE 0x10A3 token (v0.7)");
    expect(V06_COL_NEW_GREY == 0x8432u, "NEW_GREY 0x8432 token (v0.7)");
    expect(V06_AVAIL_FACE == 1 && V06_AVAIL_CLOCK == 2 &&
           V06_AVAIL_POKEMCP == 4 && V06_AVAIL_WIFI == 8 &&
           V06_AVAIL_ALL == 15, "available mask bits");
    expect(V06_HINT_Y == 296 && V06_HINT_LEFT_X == 8 &&
           V06_HINT_RIGHT_X == 232, "bottom hint line y 296..312");
    expect(V06_RING_OUT == 5 && V06_RING_R == 13 && V06_RING_W == 3,
           "ring bbox +5 r13 3 px");
    expect(V06_ICON_DY == 20 && V06_LABEL_DY == 40,
           "icon centre y0+20, label y0+40");
}

/* -------------------------- palette whitelist (AC-12) ------------------- */

static const uint16_t s_palette[9] = {
    V1_COL_BG, V1_COL_INK, V1_COL_FACE, V1_COL_CLOCK, V1_COL_POKE,
    V1_COL_ACCENT, V1_COL_SAGE, V1_COL_TILE, V06_COL_NEW_GREY
};

static int palette_violations(void)
{
    int bad = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t v = px(x, y);
            bool ok = false;
            for (int i = 0; i < 9; i++) {
                if (v == s_palette[i]) {
                    ok = true;
                    break;
                }
            }
            if (!ok) {
                bad++;
            }
        }
    }
    return bad;
}

static int count_col(uint16_t col, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            if (px(x, y) == col) {
                n++;
            }
        }
    }
    return n;
}

static int count_nonbg(int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            if (px(x, y) != V1_COL_BG) {
                n++;
            }
        }
    }
    return n;
}

/* --------------------------- HOME_GRID states --------------------------- */

typedef struct {
    const char *id;
    uint8_t sel;
    uint8_t avail;
} grid_case_t;

static const grid_case_t s_cases[6] = {
    { "v06_home_face", 0, V06_AVAIL_ALL },                       /* S1 */
    { "v06_home_clock", 1, V06_AVAIL_ALL },                      /* S2 */
    { "v06_home_pokemcp", 2, V06_AVAIL_ALL },                    /* S3 */
    { "v06_home_wifi", 3, V06_AVAIL_ALL },                       /* S4 */
    { "v06_home_poke_preparing", 2,
      V06_AVAIL_ALL & ~V06_AVAIL_POKEMCP },                      /* S5 */
    { "v06_home_poke_preparing_unselected", 0,
      V06_AVAIL_ALL & ~V06_AVAIL_POKEMCP },                      /* S9 */
};

static const uint16_t s_card_col[4] = { V1_COL_FACE, V1_COL_CLOCK,
                                        V1_COL_POKE, V1_COL_SAGE };
static const uint16_t s_glyph_col[4] = { V1_COL_TILE, V1_COL_TILE,
                                         V1_COL_INK, V1_COL_TILE };

/* probe one HOME_GRID frame already on the canvas */
static void check_grid_frame(const grid_case_t *c)
{
    char msg[128];
    const uint8_t sel = c->sel;
    const uint8_t avail = c->avail;
    const bool av = (avail & (1u << sel)) != 0u;
    home_grid_layout_t L;
    home_grid_layout(&L);

    snprintf(msg, sizeof(msg), "%s: palette whitelist (AC-12)", c->id);
    expect(palette_violations() == 0, msg);

    /* cells: whole-cell card fill, no border; selected cell outside ring */
    for (int i = 0; i < 4; i++) {
        const home_rect_t *r = &L.cell[i];
        bool i_av = (avail & (1u << i)) != 0u;
        uint16_t fill = i_av ? s_card_col[i] : V06_COL_NEW_GREY;
        snprintf(msg, sizeof(msg), "%s: cell %d fill colour", c->id, i);
        expect(px(r->x + 1, r->y + 32) == fill, msg);
        expect(px(r->x + 32, r->y + 1) == fill, msg);
        expect(px(r->x + 62, r->y + 32) == fill, msg);
        expect(px(r->x + 32, r->y + 62) == fill, msg);
        if (i != (int)sel) {
            snprintf(msg, sizeof(msg), "%s: cell %d corner r8", c->id, i);
            expect(px(r->x, r->y) == V1_COL_BG, msg);
        }
        /* no border: the edge pixel is the fill, not ACCENT */
        snprintf(msg, sizeof(msg), "%s: cell %d no border", c->id, i);
        expect(px(r->x, r->y + 32) == fill, msg);

        /* glyph ink inside the 32x32 band [cx-16,cx+16)x[y0+4,y0+36) */
        int16_t cx = (int16_t)(r->x + 32);
        uint16_t gcol = i_av ? s_glyph_col[i] : V1_COL_TILE;
        int ink = count_col(gcol, cx - 16, r->y + 4, cx + 16, r->y + 36);
        snprintf(msg, sizeof(msg), "%s: cell %d glyph ink in 32x32 band", c->id,
                 i);
        expect(ink > 40, msg);
        /* nothing above the band (rows y0..y0+3 stay fill) */
        snprintf(msg, sizeof(msg), "%s: cell %d rows above glyph clean", c->id,
                 i);
        expect(count_col(gcol, r->x, r->y, r->x + 64, r->y + 4) == 0, msg);
        /* short label ink in rows y0+40..y0+56 */
        int lcol = count_col(gcol, r->x, r->y + 40, r->x + 64, r->y + 56);
        snprintf(msg, sizeof(msg), "%s: cell %d short label ink", c->id, i);
        expect(lcol > 10, msg);
        /* rows y0+36..y0+39 are fill (gap between glyph and label) */
        snprintf(msg, sizeof(msg), "%s: cell %d glyph/label gap", c->id, i);
        expect(count_col(gcol, r->x, r->y + 36, r->x + 64, r->y + 40) == 0,
               msg);

        if (i == (int)sel) {
            /* ring bbox [x0-5,x1+5)x[y0-5,y1+5) r13, ACCENT 3 px, 2 px gap */
            snprintf(msg, sizeof(msg), "%s: cell %d ring left edge", c->id, i);
            expect(px(r->x - 5, r->y + 32) == V1_COL_ACCENT, msg);
            expect(px(r->x - 4, r->y + 32) == V1_COL_ACCENT, msg);
            expect(px(r->x - 3, r->y + 32) == V1_COL_ACCENT, msg);
            snprintf(msg, sizeof(msg), "%s: cell %d ring 2 px BG gap", c->id,
                     i);
            expect(px(r->x - 2, r->y + 32) == V1_COL_BG, msg);
            expect(px(r->x - 1, r->y + 32) == V1_COL_BG, msg);
            snprintf(msg, sizeof(msg), "%s: cell %d ring top edge", c->id, i);
            expect(px(r->x + 32, r->y - 5) == V1_COL_ACCENT, msg);
            expect(px(r->x + 32, r->y - 2) == V1_COL_BG, msg);
            snprintf(msg, sizeof(msg), "%s: cell %d ring right edge", c->id,
                     i);
            expect(px(r->x + 64 + 4, r->y + 32) == V1_COL_ACCENT, msg);
            snprintf(msg, sizeof(msg), "%s: cell %d ring bottom edge", c->id,
                     i);
            expect(px(r->x + 32, r->y + 64 + 4) == V1_COL_ACCENT, msg);
        } else {
            /* non-selected: no ring on the outward-facing bbox edge (the
             * inward edges can sit inside a neighbouring ring bbox) */
            int16_t pxo = (i % 2 == 0) ? (int16_t)(r->x - 5)
                                       : (int16_t)(r->x + 64 + 4);
            snprintf(msg, sizeof(msg), "%s: cell %d no ring", c->id, i);
            expect(px(pxo, r->y + 32) == V1_COL_BG, msg);
        }
    }

    /* preview panel */
    {
        const home_rect_t *p = &L.panel;
        uint16_t fill = av ? s_card_col[sel] : V06_COL_NEW_GREY;
        uint16_t tcol = (av && sel == V1_CARD_POKEMCP) ? V1_COL_INK
                                                       : V1_COL_TILE;
        snprintf(msg, sizeof(msg), "%s: panel fill", c->id);
        expect(px(p->x + 4, p->y + 4) == fill, msg);
        expect(px(p->x + p->w - 5, p->y + p->h - 5) == fill, msg);
        expect(px(p->x, p->y) == V1_COL_BG, "panel r8 corner");
        snprintf(msg, sizeof(msg), "%s: panel name ink", c->id);
        expect(count_col(tcol, p->x + 20, p->y + (av ? 14 : 20),
                         p->x + p->w - 20, p->y + (av ? 30 : 36)) > 10, msg);
        if (av && sel == V1_CARD_WIFI) {
            /* RAK-38 HOLD 2026-12-31: text clip is the 18-row ink span
             * [y, y+18); `WiFi Setting` g descender rows y+16/y+17
             * (226/227) must not be cut (regression: 16-row clip lost it). */
            snprintf(msg, sizeof(msg),
                     "%s: panel name g descender rows 226-227", c->id);
            expect(count_col(tcol, p->x + 20, p->y + 30,
                             p->x + p->w - 20, p->y + 32) > 0, msg);
        }
        if (av) {
            snprintf(msg, sizeof(msg), "%s: panel subtitle ink", c->id);
            expect(count_col(tcol, p->x + 20, p->y + 34,
                             p->x + p->w - 20, p->y + 50) > 10, msg);
            snprintf(msg, sizeof(msg), "%s: panel pill TILE + OK text", c->id);
            expect(px(L.pill.x + 4, L.pill.y + 4) == V1_COL_TILE, msg);
            expect(count_col(V1_COL_INK, L.pill.x + 4, L.pill.y + 4,
                             L.pill.x + L.pill.w - 4, L.pill.y + 20) > 10,
                   msg);
        } else {
            snprintf(msg, sizeof(msg), "%s: preparing panel text", c->id);
            expect(count_col(tcol, p->x + 20, p->y + 44, p->x + p->w - 20,
                             p->y + 60) > 10, msg);
            snprintf(msg, sizeof(msg), "%s: preparing panel has no pill", c->id);
            expect(count_col(V1_COL_TILE, L.pill.x, L.pill.y + 10,
                             L.pill.x + L.pill.w,
                             L.pill.y + L.pill.h) == 0, msg);
        }
    }

    /* rail pill: 4 dots, selected dot = BG, the other three INK */
    {
        snprintf(msg, sizeof(msg), "%s: rail pill ACCENT", c->id);
        expect(px(L.rail.x + 2, L.rail.y + 10) == V1_COL_ACCENT, msg);
        for (int k = 0; k < 4; k++) {
            uint16_t want = (k == (int)sel) ? V1_COL_BG : V1_COL_INK;
            snprintf(msg, sizeof(msg), "%s: rail dot %d", c->id, k);
            expect(px(L.dot[k].x + 3, L.dot[k].y + 3) == want, msg);
        }
    }

    /* bottom hints */
    snprintf(msg, sizeof(msg), "%s: hint left ink", c->id);
    expect(count_col(V1_COL_INK, 8, 296, 130, 312) > 20, msg);
    snprintf(msg, sizeof(msg), "%s: hint right OK 開始 only when available",
             c->id);
    int right_sage = count_col(V1_COL_SAGE, 160, 296, 236, 312);
    expect(av ? (right_sage > 10) : (right_sage == 0), msg);
    /* RAK-38 HOLD 2026-12-31: the 18-row ink span [y, y+18) restores the
     * `/` descender of `UP/DOWN 切換` at row 312 (was clipped at y+16) and
     * paints nothing below the span (rows 314..319 stay BG). */
    snprintf(msg, sizeof(msg), "%s: hint slash descender row 312", c->id);
    expect(count_col(V1_COL_INK, 8, 312, 130, 313) > 0, msg);
    snprintf(msg, sizeof(msg), "%s: rows 314..319 stay BG", c->id);
    expect(count_nonbg(0, 314, W, H) == 0, msg);

    /* status row: battery top-left, percentage text from x=46 */
    snprintf(msg, sizeof(msg), "%s: battery outline + pct text", c->id);
    expect(px(L.batt.x + 1, L.batt.y + 6) == V1_COL_INK, msg);
    expect(count_col(V1_COL_INK, 46, 14, 96, 30) > 10, msg);
    /* no MOCHI text anywhere: rows 0..11 (above the status row) stay BG
     * except the rail pill */
    snprintf(msg, sizeof(msg), "%s: rows 0..11 clean outside rail", c->id);
    expect(count_nonbg(0, 0, 184, 12) == 0, msg);
}

static void check_grid_states(void)
{
    for (int i = 0; i < 6; i++) {
        clear_canvas();
        render_home_grid(s_cases[i].sel, s_cases[i].avail, 98);
        check_grid_frame(&s_cases[i]);
        write_raw(s_cases[i].id);
    }
    /* v06_home_off: power OFF is not a rendered frame (panel off) - the
     * golden is the 240x320 all-0x0000 frame (v0.7: power layer, NOT
     * COL_BG 0x0843; AC-12 does not apply). */
    memset(s_canvas, 0, sizeof(s_canvas));
    expect(count_col(0x0000u, 0, 0, W, H) == W * H,
           "v06_home_off all 0x0000");
    write_raw("v06_home_off");
}

/* ------------------- partial == full (AC-13 pre-flash) ------------------ */

static int diff_canvas(const uint16_t ref[H][W])
{
    int n = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            if (s_canvas[y][x] != ref[y][x]) {
                n++;
            }
        }
    }
    return n;
}

static void snapshot(uint16_t dst[H][W])
{
    memcpy(dst, s_canvas, sizeof(s_canvas));
}

static void check_partial_equal(void)
{
    char msg[128];
    uint32_t ac13_draws[2] = { 0, 0 };
    uint32_t ac13_bytes[2] = { 0, 0 };
    for (uint8_t avail_i = 0; avail_i < 2; avail_i++) {
        uint8_t avail = avail_i
                            ? (uint8_t)(V06_AVAIL_ALL & ~V06_AVAIL_POKEMCP)
                            : (uint8_t)V06_AVAIL_ALL;
        for (int from = 0; from < 4; from++) {
            for (int to = 0; to < 4; to++) {
                if (from == to) {
                    continue;
                }
                clear_canvas();
                render_home_grid((uint8_t)from, avail, 98);
                s_draws = 0;
                s_draw_px = 0;
                render_home_grid_partial((uint8_t)to, avail, 98);
                uint32_t bytes = s_draw_px * 2;
                uint32_t draws = s_draws;
                snapshot(s_snap);
                clear_canvas();
                render_home_grid((uint8_t)to, avail, 98);
                snprintf(msg, sizeof(msg),
                         "partial %d->%d avail=0x%02x == full (0 px diff)",
                         from, to, (unsigned)avail);
                expect(diff_canvas(s_snap) == 0, msg);
                printf("INFO select %d->%d avail=0x%02x draws=%lu bytes=%lu "
                       "xfer_ms=%.1f\n", from, to, (unsigned)avail,
                       (unsigned long)draws, (unsigned long)bytes,
                       (double)bytes * 0.00049);
                if (avail_i == 0 && from == 0 && to == 1) {
                    ac13_draws[0] = draws;
                    ac13_bytes[0] = bytes;
                }
                if (avail_i == 0 && from == 1 && to == 2) {
                    ac13_draws[1] = draws;
                    ac13_bytes[1] = bytes;
                }
            }
        }
        /* availability change at the same sel (S5 -> S2 style) */
        clear_canvas();
        render_home_grid(2, (uint8_t)(V06_AVAIL_ALL & ~V06_AVAIL_POKEMCP), 98);
        render_home_grid_partial(2, V06_AVAIL_ALL, 98);
        snapshot(s_snap);
        clear_canvas();
        render_home_grid(2, V06_AVAIL_ALL, 98);
        expect(diff_canvas(s_snap) == 0,
               "partial avail change == full (0 px diff)");
    }
    /* battery change on a selection frame */
    clear_canvas();
    render_home_grid(0, V06_AVAIL_ALL, 98);
    render_home_grid_partial(1, V06_AVAIL_ALL, 70);
    snapshot(s_snap);
    clear_canvas();
    render_home_grid(1, V06_AVAIL_ALL, 70);
    expect(diff_canvas(s_snap) == 0, "partial + battery change == full");

    /* AC-13 host draw account (pre-flash estimate): the v0.6 strip path
     * costs 35 draws / 59,152 B per select; pure transfer 29.0 ms at the
     * measured 0.49 us/B, plus per-draw overhead. */
    printf("AC13 host draw account: 0->1 draws=%lu bytes=%lu | 1->2 draws=%lu "
           "bytes=%lu\n", (unsigned long)ac13_draws[0],
           (unsigned long)ac13_bytes[0], (unsigned long)ac13_draws[1],
           (unsigned long)ac13_bytes[1]);
    expect(ac13_draws[0] == 35 && ac13_bytes[0] == 59152,
           "select 0->1 draw account 35 draws / 59,152 B");
    expect(ac13_draws[1] == 35 && ac13_bytes[1] == 59152,
           "select 1->2 draw account 35 draws / 59,152 B");
}

/* ---------------------- device capture scenes (v0.6) -------------------- */

typedef struct {
    const char *id;
    uint8_t kind;      /* 0 HOME, 1 face, 2 clock, 3 pokemcp, 4 wifi */
    uint8_t sel;       /* HOME sel; clock hh                          */
    uint8_t avail;     /* HOME avail; clock mm                        */
    uint8_t extra;     /* wifi scene; clock: 0 valid 70 %, 1 unsync
                          70 %, 2 valid --% (none)                    */
} cap_scene_t;

static const cap_scene_t s_cap[] = {
    { "v06_home_face", 0, 0, V06_AVAIL_ALL, 0 },
    { "v06_home_clock", 0, 1, V06_AVAIL_ALL, 0 },
    { "v06_home_pokemcp", 0, 2, V06_AVAIL_ALL, 0 },
    { "v06_home_wifi", 0, 3, V06_AVAIL_ALL, 0 },
    { "v06_home_poke_preparing", 0, 2,
      V06_AVAIL_ALL & ~V06_AVAIL_POKEMCP, 0 },
    { "v06_home_poke_preparing_unselected", 0, 0,
      V06_AVAIL_ALL & ~V06_AVAIL_POKEMCP, 0 },
    { "v06_entered_face", 1, 0, 0, 0 },
    { "clk_card_1504", 2, 15, 4, 0 },
    { "clk_card_0905", 2, 9, 5, 2 },
    { "clk_card_1000", 2, 10, 0, 0 },
    { "clk_card_unsync", 2, 0, 0, 1 },
    { "clk_card_2359", 2, 23, 59, 0 },
    { "clk_card_0000", 2, 0, 0, 0 },
    { "v06_entered_pokemcp", 3, 0, 0, 0 },
    { "ws_qr", 4, 0, 0, WIFI_SCENE_QR },
    { "ws_wait", 4, 0, 0, WIFI_SCENE_WAIT },
    { "ws_join", 4, 0, 0, WIFI_SCENE_JOIN },
    { "ws_ok", 4, 0, 0, WIFI_SCENE_DONE },
    { "ws_fail_pass", 4, 0, 0, WIFI_SCENE_FAIL_PASS },
    { "ws_fail_notfound", 4, 0, 0, WIFI_SCENE_FAIL_NOTFOUND },
    { "ws_fail_other", 4, 0, 0, WIFI_SCENE_FAIL_OTHER },
    { "ws_timeout", 4, 0, 0, WIFI_SCENE_TIMEOUT },
};

static void scene_paint(const cap_scene_t *s)
{
    if (s->kind == 0) {
        render_home_grid(s->sel, s->avail, WIFISET_GOLDEN_BATTERY);
    } else if (s->kind == 1) {
        render_face_card();
    } else if (s->kind == 2) {
        int batt = (s->sel == 10 && s->avail == 0) ? 100
                 : (s->extra == 2) ? -1 : 70;
        render_clock_card(s->sel, s->avail, s->extra != 1, batt);
    } else if (s->kind == 3) {
        render_pokemcp_card();
    } else {
        wifi_view_t v;
        v.scene = (wifi_scene_t)s->extra;
        v.ap_ssid = WIFISET_GOLDEN_AP_SSID;
        v.ap_pass = WIFISET_GOLDEN_AP_PASS;
        v.ssid = WIFISET_GOLDEN_SSID;
        v.ip = WIFISET_GOLDEN_IP;
        render_wifi(&v);
    }
}

static void check_scenes(void)
{
    int n = (int)(sizeof(s_cap) / sizeof(s_cap[0]));
    for (int i = 0; i < n; i++) {
        char msg[128];
        dirty_canvas();
        scene_paint(&s_cap[i]);
        snprintf(msg, sizeof(msg), "scene %s draw errors", s_cap[i].id);
        expect(render_draw_error_count() == 0, msg);
        expect(s_draws > 0, "scene drew something");
        snapshot(s_snap);
        clear_canvas();
        scene_paint(&s_cap[i]);
        snprintf(msg, sizeof(msg),
                 "scene %s: dirty canvas + device sequence == full frame",
                 s_cap[i].id);
        expect(diff_canvas(s_snap) == 0, msg);
        write_raw(s_cap[i].id);
    }
}

/* ----------------------- Face / PokeMCP pages (RAK-4) ------------------- */

static void check_rak4_pages(void)
{
    char hex[65];
    render_face_card();
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t v = px(x, y);
            s_canvas[y][x] = wire_of(v);
        }
    }
    wf_sha256_hex((const uint8_t *)s_canvas, sizeof(s_canvas), hex);
    expect(strcmp(hex, "c2f61c3ba7e5d0fcc07510d980a7fb95070860c38e109236b6ce583ce6e9694e") == 0,
           "v11_face_card.raw SHA-256 equals the v0.7 refrozen golden (AC-15)");
    render_pokemcp_card();
    wf_sha256_hex((const uint8_t *)s_canvas, sizeof(s_canvas), hex);
    expect(strcmp(hex, "dd9a5fbff953f343c19be76a3709592787bb82bbb2a91e09662d5fb0da8e0e40") == 0,
           "v11_pokemcp_card.raw SHA-256 equals the v0.7 refrozen golden");
}

/* ------------------------ text metrics (AC-18) -------------------------- */

static void check_text_metrics(void)
{
    static const struct { const char *s; int max_px; } m[] = {
        { "Face", 64 }, { "Clock", 64 }, { "Poke", 64 }, { "WiFi", 64 },
        { "PokeMCP", 152 }, { "WiFi Setting", 152 },
        { "待機臉", 152 }, { "查看時間", 152 }, { "手動模式", 152 },
        { "掃描配網", 152 }, { "OK 開始", 72 }, { "UP/DOWN 切換", 120 },
        { "長按 OK 返回", 140 }, { "準備中", 152 },
    };
    for (size_t i = 0; i < sizeof(m) / sizeof(m[0]); i++) {
        int16_t w = font_ui_text_width(m[i].s);
        char msg[96];
        snprintf(msg, sizeof(msg), "text '%s' width %d <= %d", m[i].s, (int)w,
                 m[i].max_px);
        expect(w > 0 && w <= m[i].max_px, msg);
    }
    /* every glyph of the v0.6 strings is in the subset (no tofu): the
     * widths above are non-zero and the new chars 查/看/間 are covered */
    expect(font_ui_text_width("查") > 0 && font_ui_text_width("看") > 0 &&
           font_ui_text_width("間") > 0, "charset covers 查看間 (AC-18)");
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        snprintf(s_outdir, sizeof(s_outdir), "%s", argv[1]);
        mkdir(s_outdir, 0755);
    }

    check_text_metrics();

    render_attach_port(&s_canvas_port);
    render_init();
    expect(render_draw_error_count() == 0, "render_init draw errors");

    check_layout();
    check_grid_states();
    check_partial_equal();
    check_scenes();
    check_rak4_pages();

    if (s_fails != 0) {
        printf("FAILED %d\n", s_fails);
        return 1;
    }
    printf("PASS test_cardhome_v06 (4-card HOME_GRID, AC-01..AC-13 host "
           "checks, %d scenes)\n", (int)(sizeof(s_cap) / sizeof(s_cap[0])));
    return 0;
}
