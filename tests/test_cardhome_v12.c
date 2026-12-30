/* test_cardhome_v12.c - L0 host test for the CARDHOME-V1.2 HOME_GRID renderer
 * (SPEC v1.2 v0.5 §7.1 / §7.4 / §10, DESIGN §1-§5).
 *
 * Drives the real app_render.c through a canvas render_port (no stubs of
 * drawing logic) and checks:
 *   - the HOME_GRID geometry table (home_grid_layout): 2x2 cells 64x64 gap 8
 *     centred x 52..188 y 48..184, blank cell [124,188)x[120,184), preview
 *     panel [28,212)x[196,292), pill [84,156)x[254,278), rail pill
 *     [184,232)x[12,32), rail dots centres 195/208/221, battery outline
 *     [16,42)x[15,27)
 *   - the five HOME_GRID states S1/S2/S3/S5/S9: palette whitelist (AC-13),
 *     selected cell ACCENT 3 px border, unselected available cell card colour
 *     2 px border, preparing cell NEW_GREY 2 px border, blank cell NEW_BLANK
 *     + TILE 1 px border, preview panel fill/text/pill rules, bottom hints
 *     (right `OK 開始` only when the selected card is available), rail dot
 *     follows sel, battery moved to the top-left, no MOCHI text, icon ink
 *     (PokeMCP glyph has no ACCENT/red pixels - U3 closed)
 *   - the selection repaint render_home_grid_partial() is pixel-identical to
 *     a full render_home_grid() of the new state (0 px diff) for all six
 *     sel transitions and for the availability / battery changes, and its
 *     draw bytes stay inside the AC-14 budget estimate
 *   - the 15 device capture scenes (SPEC v1.2 manifest) equal the full
 *     reference frame from a dirty canvas (dump semantics)
 *   - Face / PokeMCP pages are byte-identical to the RAK-4 PASS goldens
 * With an output directory argument it writes the v12 host-golden `.raw`
 * files (240x320 big-endian RGB565, <scene_id>.raw).
 *
 * Usage: test_cardhome_v12 [outdir]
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
    expect(V12_CELL == 64 && V12_CELL_GAP == 8 && V12_CELL_STEP == 72,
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
    for (int k = 0; k < 3; k++) {
        char msg[64];
        snprintf(msg, sizeof(msg), "rail dot %d centre x=%d y=22", k,
                 195 + 13 * k);
        expect(L.dot[k].x == 192 + 13 * k && L.dot[k].y == 19 &&
               L.dot[k].w == 6 && L.dot[k].h == 6, msg);
    }
    expect(L.batt.x == 16 && L.batt.y == 15 && L.batt.w == 26 &&
           L.batt.h == 12, "battery outline [16,42)x[15,27)");
    expect(V12_COL_NEW_GREY == 0x840Fu && V12_COL_NEW_BLANK == 0x0841u,
           "NEW_GREY 0x840F / NEW_BLANK 0x0841 tokens");
    expect(V12_AVAIL_FACE == 1 && V12_AVAIL_POKEMCP == 2 &&
           V12_AVAIL_WIFI == 4 && V12_AVAIL_ALL == 7, "available mask bits");
    expect(V12_HINT_Y == 296 && V12_HINT_LEFT_X == 8 && V12_HINT_RIGHT_X == 232,
           "bottom hint line y 296..312");
}

/* -------------------------- palette whitelist (AC-13) ------------------- */

static const uint16_t s_palette[9] = {
    V1_COL_BG, V1_COL_INK, V1_COL_FACE, V1_COL_POKE, V1_COL_ACCENT,
    V1_COL_SAGE, V1_COL_TILE, V12_COL_NEW_GREY, V12_COL_NEW_BLANK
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

static const grid_case_t s_cases[5] = {
    { "v12_home_face", 0, V12_AVAIL_ALL },                       /* S1 */
    { "v12_home_pokemcp", 1, V12_AVAIL_ALL },                    /* S2 */
    { "v12_home_wifi", 2, V12_AVAIL_ALL },                       /* S3 */
    { "v12_home_poke_preparing", 1, V12_AVAIL_ALL & ~V12_AVAIL_POKEMCP },  /* S5 */
    { "v12_home_poke_preparing_unselected", 0,
      V12_AVAIL_ALL & ~V12_AVAIL_POKEMCP },                      /* S9 */
};

static const uint16_t s_card_col[3] = { V1_COL_FACE, V1_COL_POKE,
                                        V1_COL_SAGE };

/* probe one HOME_GRID frame already on the canvas */
static void check_grid_frame(const grid_case_t *c)
{
    char msg[128];
    const uint8_t sel = c->sel;
    const uint8_t avail = c->avail;
    const bool av = (avail & (1u << sel)) != 0u;
    home_grid_layout_t L;
    home_grid_layout(&L);

    snprintf(msg, sizeof(msg), "%s: palette whitelist (AC-13)", c->id);
    expect(palette_violations() == 0, msg);

    /* cells: TILE interior, borders, blank cell */
    for (int i = 0; i < 3; i++) {
        const home_rect_t *r = &L.cell[i];
        bool i_av = (avail & (1u << i)) != 0u;
        uint16_t edge = (i == (int)sel) ? V1_COL_ACCENT
                        : i_av ? s_card_col[i] : V12_COL_NEW_GREY;
        int ew = (i == (int)sel) ? 3 : 2;
        int16_t mx = (int16_t)(r->x + 32);
        snprintf(msg, sizeof(msg), "%s: cell %d border colour", c->id, i);
        expect(px(r->x + 1, r->y + 32) == edge, msg);
        snprintf(msg, sizeof(msg), "%s: cell %d border x=%d on the edge",
                 c->id, i, r->x + ew - 1);
        expect(px(r->x + ew - 1, r->y + 32) == edge, msg);
        snprintf(msg, sizeof(msg), "%s: cell %d border width %d", c->id, i, ew);
        expect(px(r->x + ew, r->y + 32) == V1_COL_TILE, msg);
        snprintf(msg, sizeof(msg), "%s: cell %d TILE interior", c->id, i);
        expect(px(r->x + 8, r->y + 58) == V1_COL_TILE, msg);
        /* icon ink inside the 24x24 icon zone */
        snprintf(msg, sizeof(msg), "%s: cell %d icon ink", c->id, i);
        expect(count_col(V1_COL_INK, mx - 12, r->y + 6, mx + 12, r->y + 30) > 40,
               msg);
        /* short label ink on the label row */
        snprintf(msg, sizeof(msg), "%s: cell %d short label ink", c->id, i);
        expect(count_col(V1_COL_INK, r->x + 4, r->y + 36, r->x + 60,
                         r->y + 52) > 20, msg);
    }
    /* PokeMCP glyph: neutral handheld, no red/ACCENT pixels (U3 closed) */
    snprintf(msg, sizeof(msg), "%s: PokeMCP glyph has no ACCENT pixels",
             c->id);
    expect(count_col(V1_COL_ACCENT, L.cell[1].x + 20, L.cell[1].y + 6,
                     L.cell[1].x + 44, L.cell[1].y + 30) == 0, msg);

    /* blank cell [124,188)x[120,184): NEW_BLANK + 1 px TILE outline */
    snprintf(msg, sizeof(msg), "%s: blank cell fill NEW_BLANK", c->id);
    expect(px(156, 152) == V12_COL_NEW_BLANK, msg);
    snprintf(msg, sizeof(msg), "%s: blank cell 1 px TILE outline", c->id);
    expect(px(124, 152) == V1_COL_TILE && px(125, 152) == V12_COL_NEW_BLANK,
           msg);
    snprintf(msg, sizeof(msg), "%s: blank cell has no icon/label",
             c->id);
    {
        int ink = 0;
        for (int y = 120; y < 184; y++) {
            for (int x = 124; x < 188; x++) {
                uint16_t v = px(x, y);
                /* corners outside the r8 shape stay screen BG */
                if (v != V12_COL_NEW_BLANK && v != V1_COL_TILE &&
                    v != V1_COL_BG) {
                    ink++;
                }
            }
        }
        expect(ink == 0, msg);
    }

    /* preview panel [28,212)x[196,292) */
    uint16_t pfill = av ? s_card_col[sel] : V12_COL_NEW_GREY;
    snprintf(msg, sizeof(msg), "%s: panel fill", c->id);
    expect(px(60, 270) == pfill && px(120, 200) == pfill, msg);
    snprintf(msg, sizeof(msg), "%s: panel corners are BG (r8)", c->id);
    expect(px(28, 196) == V1_COL_BG, msg);
    if (av) {
        uint16_t tcol = (sel == 1) ? V1_COL_INK : V1_COL_TILE;
        snprintf(msg, sizeof(msg), "%s: panel name + subtitle ink", c->id);
        expect(count_col(tcol, 28, 210, 212, 222) > 20 &&
               count_col(tcol, 28, 230, 212, 246) > 20, msg);
        snprintf(msg, sizeof(msg), "%s: OK pill present", c->id);
        expect(px(120, 255) == V1_COL_TILE && px(84, 254) == pfill, msg);
        snprintf(msg, sizeof(msg), "%s: pill text ink", c->id);
        expect(count_col(V1_COL_INK, 84, 256, 156, 276) > 30, msg);
    } else {
        snprintf(msg, sizeof(msg), "%s: preparing panel has no pill",
                 c->id);
        expect(px(120, 255) == V12_COL_NEW_GREY, msg);
        snprintf(msg, sizeof(msg), "%s: preparing name + 準備中 ink", c->id);
        expect(count_col(V1_COL_TILE, 28, 216, 212, 232) > 20 &&
               count_col(V1_COL_TILE, 28, 240, 212, 256) > 20, msg);
        snprintf(msg, sizeof(msg), "%s: preparing panel has no subtitle row",
                 c->id);
        expect(count_col(V1_COL_TILE, 28, 230, 212, 240) == 0, msg);
    }

    /* bottom hints: left always, right only when the selected card works */
    snprintf(msg, sizeof(msg), "%s: left hint ink", c->id);
    expect(count_nonbg(8, 296, 120, 312) > 50, msg);
    snprintf(msg, sizeof(msg), "%s: right hint rule", c->id);
    if (av) {
        expect(count_col(V1_COL_SAGE, 170, 296, 236, 312) > 30, msg);
    } else {
        expect(count_nonbg(170, 296, 236, 312) == 0, msg);
    }
    snprintf(msg, sizeof(msg), "%s: left hint ends before x=170", c->id);
    expect(count_nonbg(124, 296, 170, 312) == 0, msg);

    /* status bar: battery top-left, rail pill right */
    snprintf(msg, sizeof(msg), "%s: battery icon + pct text top-left",
             c->id);
    expect(count_nonbg(16, 15, 42, 27) > 60, msg);
    expect(count_nonbg(46, 14, 92, 30) > 30, msg);
    snprintf(msg, sizeof(msg), "%s: no MOCHI text between battery and rail",
             c->id);
    expect(count_nonbg(96, 0, 184, 44) == 0, msg);
    snprintf(msg, sizeof(msg), "%s: rail pill ACCENT + dot position", c->id);
    expect(px(185, 22) == V1_COL_ACCENT, msg);
    expect(px(195 + 13 * sel, 22) == V1_COL_BG, msg);
    for (int k = 0; k < 3; k++) {
        if (k == (int)sel) {
            continue;
        }
        snprintf(msg, sizeof(msg), "%s: rail dot %d INK", c->id, k);
        expect(px(195 + 13 * k, 22) == V1_COL_INK, msg);
    }
    for (int k = 0; k < 3; k++) {
        snprintf(msg, sizeof(msg), "%s: dot %d is 6 px wide", c->id, k);
        expect(px(192 + 13 * k - 1, 22) == V1_COL_ACCENT &&
               px(192 + 13 * k + 6, 22) == V1_COL_ACCENT, msg);
    }
}

static void check_grid_states(void)
{
    for (int i = 0; i < 5; i++) {
        char msg[96];
        clear_canvas();
        render_home_grid(s_cases[i].sel, s_cases[i].avail,
                         WIFISET_GOLDEN_BATTERY);
        snprintf(msg, sizeof(msg), "%s draw errors", s_cases[i].id);
        expect(render_draw_error_count() == 0, msg);
        check_grid_frame(&s_cases[i]);
        write_raw(s_cases[i].id);
    }
}

/* --------------------- partial == full (selection path) ----------------- */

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
    for (uint8_t avail_i = 0; avail_i < 2; avail_i++) {
        uint8_t avail = avail_i ? (uint8_t)(V12_AVAIL_ALL & ~V12_AVAIL_POKEMCP)
                                : (uint8_t)V12_AVAIL_ALL;
        for (int from = 0; from < 3; from++) {
            for (int to = 0; to < 3; to++) {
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
                         "partial %d->%d avail=%u == full (0 px diff)",
                         from, to, (unsigned)avail);
                expect(diff_canvas(s_snap) == 0, msg);
                snprintf(msg, sizeof(msg), "select %d->%d bytes=%lu", from,
                         to, (unsigned long)bytes);
                printf("INFO select %d->%d avail=0x%02x draws=%lu bytes=%lu "
                       "est_ms=%.1f\n", from, to, (unsigned)avail,
                       (unsigned long)draws, (unsigned long)bytes,
                       (double)bytes * 0.00049);
                /* AC-14 budget guard: far inside the 50 ms median domain
                 * at the measured 0.49 us/B draw rate (SDET measures the
                 * device value; this is the host-side byte budget). */
                expect(bytes <= 82000, "select frame draw bytes <= 82000");
                expect(render_draw_error_count() == 0, "select draw errors");
            }
        }
    }
    /* availability change and battery change on the selection path */
    clear_canvas();
    render_home_grid(1, V12_AVAIL_ALL, 98);
    render_home_grid_partial(1, V12_AVAIL_ALL & ~V12_AVAIL_POKEMCP, 98);
    snapshot(s_snap);
    clear_canvas();
    render_home_grid(1, V12_AVAIL_ALL & ~V12_AVAIL_POKEMCP, 98);
    expect(diff_canvas(s_snap) == 0, "partial availability change == full");
    clear_canvas();
    render_home_grid(0, V12_AVAIL_ALL, 98);
    render_home_grid_partial(0, V12_AVAIL_ALL, 87);
    snapshot(s_snap);
    clear_canvas();
    render_home_grid(0, V12_AVAIL_ALL, 87);
    expect(diff_canvas(s_snap) == 0, "partial battery change == full");
    /* partial without a base frame falls back to a full frame */
    render_face_card();
    clear_canvas();
    render_home_grid_partial(1, V12_AVAIL_ALL, 98);
    s_draws = 0;
    s_draw_px = 0;
    render_home_grid_partial(2, V12_AVAIL_ALL, 98);  /* base exists now */
    uint32_t bytes = s_draw_px * 2;
    clear_canvas();
    render_home_grid(2, V12_AVAIL_ALL, 98);
    expect(bytes > 0 && bytes <= 82000, "partial after card uses select path");
    (void)msg;
}

/* --------------------- device capture scenes (dump semantics) ----------- */

typedef struct {
    const char *id;
    int kind;          /* 0 HOME_GRID, 1 face card, 2 pokemcp card, 4 wifi */
    uint8_t sel;
    uint8_t avail;
    wifi_scene_t ws;
} cap_scene_t;

static const cap_scene_t s_cap[15] = {
    { "v12_home_face", 0, 0, V12_AVAIL_ALL, WIFI_SCENE_NONE },
    { "v12_home_pokemcp", 0, 1, V12_AVAIL_ALL, WIFI_SCENE_NONE },
    { "v12_home_wifi", 0, 2, V12_AVAIL_ALL, WIFI_SCENE_NONE },
    { "v12_home_poke_preparing", 0, 1, V12_AVAIL_ALL & ~V12_AVAIL_POKEMCP,
      WIFI_SCENE_NONE },
    { "v12_home_poke_preparing_unselected", 0, 0,
      V12_AVAIL_ALL & ~V12_AVAIL_POKEMCP, WIFI_SCENE_NONE },
    { "v12_entered_face", 1, 0, 0, WIFI_SCENE_NONE },
    { "v12_entered_pokemcp", 2, 0, 0, WIFI_SCENE_NONE },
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
        render_pokemcp_card();
    } else {
        wifi_view_t v;
        v.scene = s->ws;
        v.ap_ssid = WIFISET_GOLDEN_AP_SSID;
        v.ap_pass = WIFISET_GOLDEN_AP_PASS;
        v.ssid = WIFISET_GOLDEN_SSID;
        v.ip = WIFISET_GOLDEN_IP;
        render_wifi(&v);
    }
}

static void check_scenes(void)
{
    for (int i = 0; i < 15; i++) {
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
    /* v12_home_off: power OFF is not a rendered frame (panel off) - the
     * golden is the 240x320 all-zero frame. */
    memset(s_canvas, 0, sizeof(s_canvas));
    expect(count_nonbg(0, 0, W, H) == 0, "v12_home_off all black");
    write_raw("v12_home_off");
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
    expect(strcmp(hex, "c5b014902b0396704e7df15a8b5721a91d1588f6425d5b10b02ffc2063539c7a") == 0,
           "v11_face_card.raw SHA-256 equals the RAK-4 golden");
    render_pokemcp_card();
    wf_sha256_hex((const uint8_t *)s_canvas, sizeof(s_canvas), hex);
    expect(strcmp(hex, "9c29d3b5510205d058660acca1191e7a943ebd68ac64bed92887f5640656e290") == 0,
           "v11_pokemcp_card.raw SHA-256 equals the RAK-4 golden");
}

static bool s_failed_once;

static bool fail_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                      const uint16_t *pixels)
{
    (void)ctx; (void)x0; (void)y0; (void)x1; (void)y1; (void)pixels;
    if (!s_failed_once) {
        s_failed_once = true;
        return false;
    }
    return true;
}

static bool fail_wait(void *ctx, uint32_t timeout_ms)
{
    (void)ctx; (void)timeout_ms;
    return true;
}

static const render_port_t s_fail_port = {
    .draw = fail_draw,
    .flush_wait = fail_wait,
    .ctx = NULL,
};

static void check_text_metrics(void)
{
    printf("INFO width Face=%d Poke=%d WiFi=%d PokeMCP=%d WiFiSetting=%d\n",
           (int)render_text_width("Face"), (int)render_text_width("Poke"),
           (int)render_text_width("WiFi"), (int)render_text_width("PokeMCP"),
           (int)render_text_width("WiFi Setting"));
    printf("INFO width 待機臉=%d 手動模式=%d 掃描配網=%d 準備中=%d OK開始=%d "
           "UP-DOWN=%d\n",
           (int)render_text_width("待機臉"), (int)render_text_width("手動模式"),
           (int)render_text_width("掃描配網"), (int)render_text_width("準備中"),
           (int)render_text_width("OK 開始"),
           (int)render_text_width("UP/DOWN 切換"));
    /* DESIGN §5 limits: short labels <= 52 (cell 64 - 12 pad), names and
     * subtitles <= 152 (panel 184 - 32), pill text <= 72, left hint ends
     * before the right hint starts (x 8 + width <= 170). */
    expect(render_text_width("Face") <= 52 && render_text_width("Poke") <= 52 &&
           render_text_width("WiFi") <= 52, "short labels <= 52 px");
    expect(render_text_width("PokeMCP") <= 152 &&
           render_text_width("WiFi Setting") <= 152, "panel names <= 152 px");
    expect(render_text_width("待機臉") <= 152 &&
           render_text_width("手動模式") <= 152 &&
           render_text_width("掃描配網") <= 152 &&
           render_text_width("準備中") <= 152, "panel subtitles <= 152 px");
    expect(render_text_width("OK 開始") <= 72, "pill text <= 72 px");
    expect(8 + render_text_width("UP/DOWN 切換") <= 170,
           "left hint ends before the right hint");
    /* new glyphs present (no tofu): 7 added codepoints have real bitmaps */
    expect(font_ui_text_width("待") > 0 && font_ui_text_width("臉") > 0 &&
           font_ui_text_width("動") > 0 && font_ui_text_width("模") > 0 &&
           font_ui_text_width("式") > 0 && font_ui_text_width("配") > 0 &&
           font_ui_text_width("網") > 0, "7 new glyphs advance");
}

int main(int argc, char **argv)
{
    if (argc > 1) {
        snprintf(s_outdir, sizeof s_outdir, "%s", argv[1]);
        mkdir(s_outdir, 0755);
    }

    check_layout();
    check_text_metrics();

    render_attach_port(&s_canvas_port);
    render_init();
    expect(render_draw_error_count() == 0, "render_init draw errors");

    check_grid_states();
    check_partial_equal();
    check_scenes();
    check_rak4_pages();

    /* a dead draw surface must be counted, not swallowed */
    render_attach_port(&s_fail_port);
    uint32_t before = render_draw_error_count();
    render_home_grid(0, V12_AVAIL_ALL, 98);
    expect(render_draw_error_count() > before, "draw failures counted");
    render_attach_port(&s_canvas_port);

    expect(render_isqrt32(0) == 0 && render_isqrt32(1) == 1 &&
           render_isqrt32(16) == 4 && render_isqrt32(100) == 10 &&
           render_isqrt32(48u * 48u) == 48, "isqrt exact");

    if (s_fails != 0) {
        printf("FAILED %d\n", s_fails);
        return 1;
    }
    printf("PASS test_cardhome_v12 (HOME_GRID geometry, 5 states, palette "
           "whitelist, partial == full, 15 scenes, RAK-4 pages)\n");
    return 0;
}
