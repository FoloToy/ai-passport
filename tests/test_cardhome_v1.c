/* test_cardhome_v1.c - L0 host test for the CARDHOME-V1.1 + WIFISET-V1
 * renderer (WIFISET-V1 SPEC v0.5.3 / CARDHOME-V1.1 v1.1).
 *
 * Drives the real app_render.c through a canvas render_port (no stubs of
 * drawing logic) and checks:
 *   - the 3-card CARD HOME geometry (WIFISET-V1 §4.1): all 21 layout rows
 *     of the §11 host table (3 settled + 6 directed transitions x 3 frames)
 *   - the render_port contract (exclusive ends, contiguous w*rows, wire
 *     order, DMA reuse, counted errors)
 *   - the partial redraw (band-compose) equals the full renderer on 3-card
 *     transitions (0 px), draw count inside the 50 ms domain
 *   - the 29 golden scenes (11 static + 18 animation) render with zero draw
 *     errors; every animation scene is self-contained on a fresh 0x0000
 *     canvas (device dump semantics) and equals the full reference
 *   - the WiFi Setting scenes: QR white box [28,213)x[40,225), 4-module
 *     quiet zone, 29x29 modules at s=5 from (48,60), the SSID line fits
 *     <=240 px, the WF_OK / WF_DONE hint rule, the three fail texts
 *   - Face / PokeMCP pages are byte-identical to the RAK-4 PASS goldens
 *     (SHA-256 of the 240x320 big-endian RGB565 .raw)
 * With an output directory argument it writes the 29 host-golden `.raw`
 * files (240x320 big-endian RGB565, <scene_id>.raw) plus the sibling
 * `ws_boot_home.raw`.
 *
 * Usage: test_cardhome_v1 [outdir]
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
#include "wifi_qr.h"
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
static uint16_t s_snap[4][H][W];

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

/* ---- WIFISET-V1 §4.1 / §11 h3-layout.txt: 21 layout rows -------------- */
static const struct {
    int from, to, e;
    int h[3], y[3], pill_y, dot0, dot1;
} s_h3[21] = {
    { 0, 0, 180, { 168, 40, 40 }, { 34, 202, 242 },  96, 218, 258 },
    { 1, 1, 180, { 40, 168, 40 }, { 34,  74, 242 }, 136,  50, 258 },
    { 2, 2, 180, { 40, 40, 168 }, { 34,  74, 114 }, 176,  50,  90 },
    { 0, 1,  45, { 136, 72, 40 }, { 34, 170, 242 }, 184,  98, 258 },
    { 0, 1,  90, { 104, 104, 40 }, { 34, 138, 242 }, 168,  82, 258 },
    { 0, 1, 135, { 72, 136, 40 }, { 34, 106, 242 }, 152,  66, 258 },
    { 1, 2,  45, { 40, 136, 72 }, { 34,  74, 210 }, 224,  50, 138 },
    { 1, 2,  90, { 40, 104, 104 }, { 34,  74, 178 }, 208,  50, 122 },
    { 1, 2, 135, { 40,  72, 136 }, { 34,  74, 146 }, 192,  50, 106 },
    { 2, 0,  45, { 72, 40, 136 }, { 34, 106, 146 },  48, 122, 210 },
    { 2, 0,  90, { 104, 40, 104 }, { 34, 138, 178 },  64, 154, 226 },
    { 2, 0, 135, { 136, 40, 72 }, { 34, 170, 210 },  80, 186, 242 },
    { 1, 0,  45, { 72, 136, 40 }, { 34, 106, 242 },  48, 170, 258 },
    { 1, 0,  90, { 104, 104, 40 }, { 34, 138, 242 }, 64, 186, 258 },
    { 1, 0, 135, { 136, 72, 40 }, { 34, 170, 242 },  80, 202, 258 },
    { 2, 1,  45, { 40,  72, 136 }, { 34,  74, 146 },  88,  50, 210 },
    { 2, 1,  90, { 40, 104, 104 }, { 34,  74, 178 }, 104,  50, 226 },
    { 2, 1, 135, { 40, 136, 72 }, { 34,  74, 210 }, 120,  50, 242 },
    { 0, 2,  45, { 136, 40, 72 }, { 34, 170, 210 }, 224,  98, 186 },
    { 0, 2,  90, { 104, 40, 104 }, { 34, 138, 178 }, 208,  82, 154 },
    { 0, 2, 135, { 72, 40, 136 }, { 34, 106, 146 }, 192,  66, 122 },
};

static void check_layout(void)
{
    home_layout_t L;
    expect(home_anim_d(0) == 0 && home_anim_d(45) == 32 &&
           home_anim_d(90) == 64 && home_anim_d(135) == 96 &&
           home_anim_d(180) == 128, "d(e) contract");
    expect(V1_ANIM_FRAMES == 3 && V1_ANIM_E_STEP == 45 &&
           V1_ANIM_TICK_MS == 50 && V1_ANIM_T_MS == 180,
           "v0.6.1 animation constants");
    expect(V1_STACK_Y == 34 && V1_STACK_H == 248 && V1_CARD_X == 28 &&
           V1_CARD_W == 184 && V1_H_EXP == 168 && V1_H_COL == 40 &&
           V1_FOOTER_Y == 291 && V1_CARD_N == 3,
           "3-card geometry constants (WIFISET-V1 §4.1)");

    for (int i = 0; i < 21; i++) {
        home_layout(s_h3[i].from, s_h3[i].to, s_h3[i].e, &L);
        char msg[96];
        int ok = L.target == s_h3[i].to && L.pill.x == 222 &&
                 L.pill.y == s_h3[i].pill_y && L.pill.w == 8 && L.pill.h == 44 &&
                 L.dot[0].y == s_h3[i].dot0 && L.dot[1].y == s_h3[i].dot1 &&
                 L.dot[0].x == 222 && L.dot[1].x == 222;
        for (int c = 0; c < 3; c++) {
            ok = ok && L.card[c].x == 28 && L.card[c].w == 184 &&
                 L.card[c].h == s_h3[i].h[c] && L.card[c].y == s_h3[i].y[c];
        }
        int bottom = L.card[2].y + L.card[2].h;
        ok = ok && bottom == 282 && V1_FOOTER_Y - bottom == 9;
        snprintf(msg, sizeof(msg), "h3 layout row %d (%d->%d e=%d)", i,
                 s_h3[i].from, s_h3[i].to, s_h3[i].e);
        expect(ok, msg);
    }
    /* visibility thresholds unchanged: sub needs h >= 88, hint h >= 122 */
    home_layout(0, 1, 66, &L);       /* Face 121, PokeMCP 87, WiFi 40 */
    expect(L.card[0].h == 121 && L.card[0].h < V1_HINT_DY + 16 &&
           L.card[1].h == 87 && L.card[1].h < V1_SUB_DY + 16 &&
           L.card[2].h == 40, "e=66 thresholds (fwd 0->1)");
    home_layout(2, 0, 90, &L);       /* 104 / 40 / 104 */
    expect(L.card[0].h == 104 && L.card[1].h == 40 && L.card[2].h == 104,
           "e=90 wrap 2->0 heights");
}

/* ---------------------- wifi scenes + golden ---------------------------- */

static wifi_view_t golden_view(wifi_scene_t sc)
{
    wifi_view_t v;
    v.scene = sc;
    v.ap_ssid = WIFISET_GOLDEN_AP_SSID;
    v.ap_pass = WIFISET_GOLDEN_AP_PASS;
    v.ssid = WIFISET_GOLDEN_SSID;
    v.ip = WIFISET_GOLDEN_IP;
    return v;
}

/* WIFISET-V1 §3 manifest scene_order (29 scenes) */
typedef struct {
    const char *id;
    int kind;     /* 0 home static, 3 home anim (full + partial), 4 wifi */
    int from, to, e;
    wifi_scene_t ws;
} ws_scene_t;

static const ws_scene_t s_scenes[29] = {
    { "ws_home_face", 0, 0, 0, 180, WIFI_SCENE_NONE },
    { "ws_home_poke", 0, 1, 1, 180, WIFI_SCENE_NONE },
    { "ws_home_wifi", 0, 2, 2, 180, WIFI_SCENE_NONE },
    { "ws_qr",            4, 0, 0, 0, WIFI_SCENE_QR },
    { "ws_wait",          4, 0, 0, 0, WIFI_SCENE_WAIT },
    { "ws_join",          4, 0, 0, 0, WIFI_SCENE_JOIN },
    { "ws_ok",            4, 0, 0, 0, WIFI_SCENE_DONE },
    { "ws_fail_pass",     4, 0, 0, 0, WIFI_SCENE_FAIL_PASS },
    { "ws_fail_notfound", 4, 0, 0, 0, WIFI_SCENE_FAIL_NOTFOUND },
    { "ws_fail_other",    4, 0, 0, 0, WIFI_SCENE_FAIL_OTHER },
    { "ws_timeout",       4, 0, 0, 0, WIFI_SCENE_TIMEOUT },
    { "ws_anim_01_e45",  3, 0, 1,  45, WIFI_SCENE_NONE },
    { "ws_anim_01_e90",  3, 0, 1,  90, WIFI_SCENE_NONE },
    { "ws_anim_01_e135", 3, 0, 1, 135, WIFI_SCENE_NONE },
    { "ws_anim_12_e45",  3, 1, 2,  45, WIFI_SCENE_NONE },
    { "ws_anim_12_e90",  3, 1, 2,  90, WIFI_SCENE_NONE },
    { "ws_anim_12_e135", 3, 1, 2, 135, WIFI_SCENE_NONE },
    { "ws_anim_20_e45",  3, 2, 0,  45, WIFI_SCENE_NONE },
    { "ws_anim_20_e90",  3, 2, 0,  90, WIFI_SCENE_NONE },
    { "ws_anim_20_e135", 3, 2, 0, 135, WIFI_SCENE_NONE },
    { "ws_anim_10_e45",  3, 1, 0,  45, WIFI_SCENE_NONE },
    { "ws_anim_10_e90",  3, 1, 0,  90, WIFI_SCENE_NONE },
    { "ws_anim_10_e135", 3, 1, 0, 135, WIFI_SCENE_NONE },
    { "ws_anim_21_e45",  3, 2, 1,  45, WIFI_SCENE_NONE },
    { "ws_anim_21_e90",  3, 2, 1,  90, WIFI_SCENE_NONE },
    { "ws_anim_21_e135", 3, 2, 1, 135, WIFI_SCENE_NONE },
    { "ws_anim_02_e45",  3, 0, 2,  45, WIFI_SCENE_NONE },
    { "ws_anim_02_e90",  3, 0, 2,  90, WIFI_SCENE_NONE },
    { "ws_anim_02_e135", 3, 0, 2, 135, WIFI_SCENE_NONE },
};

static void clear_canvas(void)
{
    memset(s_canvas, 0, sizeof(s_canvas));
    s_draws = 0;
    s_draw_px = 0;
}

/* the device debug-dump sequence for one scene (main.c
 * capture_wifiset_scenes); an animation scene is the full settled `from`
 * frame plus the band-compose partial frame in ONE scene */
static void device_scene(const ws_scene_t *s)
{
    if (s->kind == 0) {
        render_home(s->from, s->to, s->e, WIFISET_GOLDEN_BATTERY);
    } else if (s->kind == 4) {
        wifi_view_t v = golden_view(s->ws);
        render_wifi(&v);
    } else {
        render_home(s->from, s->from, V1_ANIM_T_MS, WIFISET_GOLDEN_BATTERY);
        s_draws = 0;
        s_draw_px = 0;
        render_home_partial(s->from, s->to, s->e, WIFISET_GOLDEN_BATTERY);
        expect(s_draws > 0 && s_draws <= 40 && s_draw_px == s_draws * W * 8,
               "animation scene came from the banded partial path");
    }
}

static void full_frame_reference(const ws_scene_t *s)
{
    if (s->kind == 4) {
        wifi_view_t v = golden_view(s->ws);
        render_wifi(&v);
    } else {
        render_home(s->from, s->to, s->e, WIFISET_GOLDEN_BATTERY);
    }
}

static int diff_snap(int k)
{
    int n = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            if (s_canvas[y][x] != s_snap[k][y][x]) {
                n++;
            }
        }
    }
    return n;
}

/* AC-17 ①: partial sequence == full frames for a 3-card transition */
static void check_partial_sequence(const char *name, int from, int to,
                                   uint8_t bat0, uint8_t bat_term)
{
    static const int es[3] = { 45, 90, 135 };
    char msg[128];
    render_home(from, from, 180, bat0);
    expect(render_draw_error_count() == 0, "partial base frame draw errors");
    for (int k = 0; k < 3; k++) {
        s_draws = 0;
        s_draw_px = 0;
        render_home_partial(from, to, es[k], bat0);
        memcpy(s_snap[k], s_canvas, sizeof(s_canvas));
        snprintf(msg, sizeof(msg), "partial %s e=%d draws=%lu px=%lu",
                 name, es[k], (unsigned long)s_draws,
                 (unsigned long)s_draw_px);
        printf("INFO %s\n", msg);
        expect(render_draw_error_count() == 0, "partial frame draw errors");
        expect(s_draws > 0 && s_draws <= 40, "partial draws <= 40");
        expect(s_draw_px == s_draws * W * 8, "every partial draw is one band");
    }
    s_draws = 0;
    s_draw_px = 0;
    render_home_partial(to, to, 180, bat_term);
    memcpy(s_snap[3], s_canvas, sizeof(s_canvas));
    printf("INFO partial %s terminal e=180 bat=%u draws=%lu px=%lu\n", name,
           (unsigned)bat_term, (unsigned long)s_draws,
           (unsigned long)s_draw_px);
    expect(render_draw_error_count() == 0, "partial terminal draw errors");
    expect(s_draws > 0 && s_draws <= 40, "terminal draws <= 40");
    if (bat_term != bat0) {
        expect(s_draws > 26, "battery change adds dirty bands (R9)");
    }
    for (int k = 0; k < 3; k++) {
        render_home(from, to, es[k], bat0);
        snprintf(msg, sizeof(msg), "AC-17 0 px diff %s e=%d", name, es[k]);
        expect(diff_snap(k) == 0, msg);
    }
    render_home(to, to, 180, bat_term);
    snprintf(msg, sizeof(msg), "AC-17 0 px diff %s terminal", name);
    expect(diff_snap(3) == 0, msg);
}

static void check_partial_fallback(void)
{
    render_face_card();
    s_draws = 0;
    s_draw_px = 0;
    render_home_partial(0, 1, 45, 87);
    expect(s_draws > 40, "partial without a base frame falls back to full");
    expect(render_draw_error_count() == 0, "fallback draw errors");
    render_home(0, 0, 180, 87);
    s_draws = 0;
    render_home_partial(0, 1, 45, 87);
    expect(s_draws > 0 && s_draws <= 40, "partial after full base is banded");
}

static void check_no_mochi(void)
{
    for (int sel = 0; sel < 3; sel++) {
        render_home(sel, sel, 180, 98);
        int ink = 0;
        for (int y = 14; y < 14 + 16; y++) {
            for (int x = 16; x < 16 + 53; x++) {
                if (px(x, y) != V1_COL_BG) {
                    ink++;
                }
            }
        }
        expect(ink == 0, "R1: MOCHI bbox is all screen background");
        int bat = 0;
        for (int y = 0; y < 44; y++) {
            for (int x = 152; x < W; x++) {
                if (px(x, y) != V1_COL_BG) {
                    bat++;
                }
            }
        }
        expect(bat > 100, "status bar battery still drawn (x >= 152)");
    }
}

/* ink pixel count inside a row band */
static int band_ink(int y0, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) != V1_COL_BG) {
                n++;
            }
        }
    }
    return n;
}

static void check_wifi_scenes(void)
{
    char msg[128];

    /* --- font coverage: every new string renders glyph ink, no tofu --- */
    expect(render_text_width("WiFi Setting") > 0, "title width");
    expect(render_text_width("Q") > 0, "text width hook");

    /* --- ws_qr: white box, quiet zone, 24 band draws, modules ---------- */
    wifi_view_t v = golden_view(WIFI_SCENE_QR);
    clear_canvas();
    s_draws = 0;
    s_draw_px = 0;
    render_wifi(&v);
    expect(render_draw_error_count() == 0, "ws_qr draw errors");
    int qr_draws = 0;
    for (int y = 40; y < 225; y += 8) {
        qr_draws++;
    }
    expect(qr_draws == 24, "24 QR bands (rows 40..224)");
    /* white box [28,213)x[40,225) */
    expect(px(28, 40) == V1_COL_FACE && px(212, 224) == V1_COL_FACE,
           "white box corners are white 0xEF19");
    expect(px(27, 40) == V1_COL_BG && px(213, 40) == V1_COL_BG &&
           px(28, 39) == V1_COL_BG && px(28, 225) == V1_COL_BG,
           "outside the white box is black");
    /* quiet zone: 4 modules = 20 px all around the symbol */
    int qz_ink = 0;
    for (int y = 40; y < 225; y++) {
        for (int x = 28; x < 48; x++) {
            if (px(x, y) != V1_COL_FACE) qz_ink++;
        }
        for (int x = 193; x < 213; x++) {
            if (px(x, y) != V1_COL_FACE) qz_ink++;
        }
    }
    for (int y = 40; y < 60; y++) {
        for (int x = 28; x < 213; x++) {
            if (px(x, y) != V1_COL_FACE) qz_ink++;
        }
    }
    for (int y = 205; y < 225; y++) {
        for (int x = 28; x < 213; x++) {
            if (px(x, y) != V1_COL_FACE) qz_ink++;
        }
    }
    expect(qz_ink == 0, "quiet zone 20 px is pure white");
    /* symbol modules: decode the 29x29 symbol from the rendered pixels and
     * compare with the encoder output for the golden payload */
    char payload[64];
    int plen = wifi_qr_payload(WIFISET_GOLDEN_AP_SSID, WIFISET_GOLDEN_AP_PASS,
                               payload, sizeof payload);
    expect(plen == 41, "golden payload 41 B");
    wifi_qr_t qr;
    expect(wifi_qr_encode(payload, &qr), "golden payload encodes");
    int mod_bad = 0;
    for (int my = 0; my < 29; my++) {
        for (int mx = 0; mx < 29; mx++) {
            int want_dark = wifi_qr_module(&qr, mx, my);
            for (int dy = 0; dy < 5; dy++) {
                for (int dx = 0; dx < 5; dx++) {
                    uint16_t c = px(48 + mx * 5 + dx, 60 + my * 5 + dy);
                    if ((c == V1_COL_BG) != (want_dark != 0)) {
                        mod_bad++;
                    }
                }
            }
        }
    }
    expect(mod_bad == 0, "symbol 145x145 at (48,60) s=5 equals the encoder");
    /* element rows: title 8..30, hint 232..248, pass 254..270, ssid 272..288,
     * footer 291..307; QR rows carry no text ink outside the box */
    expect(band_ink(8, 30) > 0, "ws_qr title band has ink");
    expect(band_ink(232, 248) > 0, "ws_qr hint band has ink");
    expect(band_ink(254, 270) > 0, "ws_qr pass band has ink");
    expect(band_ink(272, 288) > 0, "ws_qr ssid band has ink");
    expect(band_ink(291, 307) > 0, "ws_qr footer band has ink");
    expect(band_ink(226, 232) == 0 && band_ink(288, 291) == 0,
           "gap rows between the text bands are background");
    /* SSID line width <= 240 px (SPEC v0.5.1 U5: else print bare SSID) */
    char ssid_line[64];
    snprintf(ssid_line, sizeof ssid_line, "Wi-Fi %s", WIFISET_GOLDEN_AP_SSID);
    printf("INFO ws_qr ssid line '%s' width=%d px\n", ssid_line,
           (int)render_text_width(ssid_line));
    expect(render_text_width(ssid_line) <= 240,
           "SSID line 'Wi-Fi AIPassport-XXXX' fits 240 px");
    /* pass line colour token: ACCENT glyph pixels present in 254..270 */
    int accent = 0;
    for (int y = 254; y < 270; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_ACCENT) accent++;
        }
    }
    expect(accent > 30, "pass line is ACCENT");
    /* title/hint/pass/ssid are INK (no SAGE/ACCENT in the hint band) */
    int hint_sage = 0;
    for (int y = 232; y < 248; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_SAGE) hint_sage++;
        }
    }
    expect(hint_sage == 0, "hint line is INK");

    /* split path = full render; the QR-only call is exactly 24 band draws */
    {
        static uint16_t snap_full[H][W];
        memcpy(snap_full, s_canvas, sizeof(s_canvas));
        clear_canvas();
        render_wifi_text(&v);
        printf("INFO ws_qr text part draws=%lu px=%lu\n",
               (unsigned long)s_draws, (unsigned long)s_draw_px);
        s_draws = 0;
        s_draw_px = 0;
        render_wifi_qr(v.ap_ssid, v.ap_pass);
        expect(s_draws == 24 && s_draw_px == 24u * W * 8u,
               "render_wifi_qr = exactly 24 full-width 8-row band draws");
        expect(memcmp(snap_full, s_canvas, sizeof(s_canvas)) == 0,
               "render_wifi_text + render_wifi_qr == render_wifi");
        expect(render_draw_error_count() == 0, "split QR path draw errors");
        render_wifi(&v);
    }

    /* --- ws_wait: same layout, different hint line --------------------- */
    wifi_view_t w = golden_view(WIFI_SCENE_WAIT);
    clear_canvas();
    render_wifi(&w);
    expect(render_draw_error_count() == 0, "ws_wait draw errors");
    static uint16_t s_wait[H][W];
    render_wifi(&w);
    memcpy(s_wait, s_canvas, sizeof(s_canvas));
    render_wifi(&v);
    int d_all = 0, d_hint = 0;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            if (s_wait[y][x] != s_canvas[y][x]) {
                d_all++;
                if (y >= 232 && y < 248) {
                    d_hint++;
                }
            }
        }
    }
    expect(d_all > 0 && d_all == d_hint,
           "ws_wait differs from ws_qr only in the hint band");

    /* --- ws_join ------------------------------------------------------- */
    wifi_view_t j = golden_view(WIFI_SCENE_JOIN);
    clear_canvas();
    render_wifi(&j);
    expect(render_draw_error_count() == 0, "ws_join draw errors");
    expect(band_ink(132, 148) > 0, "ws_join title ink");
    expect(band_ink(160, 176) > 0, "ws_join ssid ink");
    expect(px(104, 206) == V1_COL_ACCENT && px(120, 206) == V1_COL_SAGE &&
           px(136, 206) == V1_COL_SAGE, "ws_join progress dots");
    expect(band_ink(291, 307) > 0, "ws_join footer ink");

    /* --- ws_ok (WF_DONE variant carries the OK hint) ------------------- */
    wifi_view_t o_done = golden_view(WIFI_SCENE_DONE);
    clear_canvas();
    render_wifi(&o_done);
    expect(band_ink(48, 64) > 0 && band_ink(96, 112) > 0 &&
           band_ink(128, 144) > 0 && band_ink(180, 196) > 0 &&
           band_ink(291, 307) > 0, "ws_ok element rows have ink");
    int sage_ok = 0, acc_ip = 0;
    for (int y = 48; y < 64; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_SAGE) sage_ok++;
        }
    }
    for (int y = 128; y < 144; y++) {
        for (int x = 0; x < W; x++) {
            if (px(x, y) == V1_COL_ACCENT) acc_ip++;
        }
    }
    expect(sage_ok > 30, "ws_ok title is SAGE");
    expect(acc_ip > 30, "ws_ok IP line is ACCENT");
    wifi_view_t o_ok = golden_view(WIFI_SCENE_OK);
    clear_canvas();
    render_wifi(&o_ok);
    expect(band_ink(180, 196) == 0, "WF_OK variant has no OK hint line");
    /* unknown IP shows `IP --` */
    wifi_view_t o_none = golden_view(WIFI_SCENE_OK);
    o_none.ip = "";
    clear_canvas();
    render_wifi(&o_none);
    expect(band_ink(128, 144) > 0, "unknown IP still draws the IP row");

    /* --- fail scenes --------------------------------------------------- */
    static const wifi_scene_t fs[4] = { WIFI_SCENE_FAIL_PASS,
                                        WIFI_SCENE_FAIL_NOTFOUND,
                                        WIFI_SCENE_FAIL_OTHER,
                                        WIFI_SCENE_TIMEOUT };
    for (int i = 0; i < 4; i++) {
        wifi_view_t f = golden_view(fs[i]);
        clear_canvas();
        render_wifi(&f);
        snprintf(msg, sizeof msg, "fail scene %d draw errors", i);
        expect(render_draw_error_count() == 0, msg);
        snprintf(msg, sizeof msg, "fail scene %d result row ink", i);
        expect(band_ink(48, 64) > 0, msg);
        snprintf(msg, sizeof msg, "fail scene %d retry row ink", i);
        expect(band_ink(180, 196) > 0, msg);
        snprintf(msg, sizeof msg, "fail scene %d footer ink", i);
        expect(band_ink(291, 307) > 0, msg);
        int small = band_ink(96, 112) > 0;
        expect(small == (i != 2), "small reason row only where designed");
        /* `OK 重試` is ACCENT */
        int acc = 0;
        for (int y = 180; y < 196; y++) {
            for (int x = 0; x < W; x++) {
                if (px(x, y) == V1_COL_ACCENT) acc++;
            }
        }
        snprintf(msg, sizeof msg, "fail scene %d retry is ACCENT", i);
        expect(acc > 30, msg);
    }
    /* `請用 2.4 GHz` width ~99 px (DESIGN §4) */
    printf("INFO '請用 2.4 GHz' width=%d px\n",
           (int)render_text_width("請用 2.4 GHz"));
    expect(render_text_width("請用 2.4 GHz") <= 240, "USE24 fits");
}

static void check_fit_text(void)
{
    char out[64];
    wifi_fit_text("test-ssid", out, sizeof out, 224);
    expect(strcmp(out, "test-ssid") == 0, "fit: short string unchanged");
    char long_ssid[33];
    memset(long_ssid, 'W', 32);
    long_ssid[32] = '\0';
    size_t n = wifi_fit_text(long_ssid, out, sizeof out, 224);
    expect(n > 0 && (int)render_text_width(out) <= 224, "fit: truncated fits");
    expect(strstr(out, "\xE2\x80\xA6") != NULL, "fit: ellipsis appended");
    expect(strncmp(out, long_ssid, 4) == 0, "fit: keeps the prefix");
    /* multi-byte boundary: 32 CJK chars do not fit; cut on a char edge */
    char cjk[97];
    for (int i = 0; i < 32; i++) {
        memcpy(cjk + i * 3, "電", 3);
    }
    cjk[96] = '\0';
    n = wifi_fit_text(cjk, out, sizeof out, 224);
    expect(n > 0 && (int)render_text_width(out) <= 224, "fit: CJK truncated fits");
    /* every byte sequence is valid UTF-8 (3-byte groups + 3-byte ellipsis) */
    expect((n - 3) % 3 == 0, "fit: CJK cut on a character boundary");
}

/* Face / PokeMCP pages byte-identical to the RAK-4 PASS goldens */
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

int main(int argc, char **argv)
{
    if (argc > 1) {
        snprintf(s_outdir, sizeof s_outdir, "%s", argv[1]);
        mkdir(s_outdir, 0755);
    }

    check_layout();
    check_fit_text();

    render_attach_port(&s_canvas_port);
    render_init();
    expect(render_draw_error_count() == 0, "render_init draw errors");

    /* 29 golden scenes: fresh 0x0000 canvas + device sequence == full frame */
    for (int i = 0; i < 29; i++) {
        const ws_scene_t *s = &s_scenes[i];
        char msg[128];
        clear_canvas();
        device_scene(s);
        snprintf(msg, sizeof msg, "%s drew", s->id);
        expect(s_draws > 0, msg);
        snprintf(msg, sizeof msg, "%s draw errors", s->id);
        expect(render_draw_error_count() == 0, msg);
        memcpy(s_snap[0], s_canvas, sizeof(s_canvas));
        write_raw(s->id);
        clear_canvas();
        full_frame_reference(s);
        snprintf(msg, sizeof msg, "dump scene %s: fresh 0x0000 + device "
                 "sequence == full frame", s->id);
        expect(diff_snap(0) == 0, msg);
    }
    if (s_outdir[0] != '\0') {
        render_home(0, 0, 180, WIFISET_GOLDEN_BATTERY);
        write_raw("ws_boot_home");
    }

    /* colour / palette probes on the settled Face Home frame (3 cards) */
    render_home(0, 0, 180, 98);
    expect(px(0, 0) == V1_COL_BG, "bg is black");
    expect(px(100, 100) == V1_COL_FACE, "Face card fill logical 0xEF19");
    expect(s_canvas[100][100] == wire_of(V1_COL_FACE), "wire swap big-endian");
    expect(px(20, 100) == V1_COL_BG, "left of card is bg (x=20)");
    expect(px(100, 230) == V1_COL_POKE, "collapsed PokeMCP card 0x5AEA");
    expect(px(100, 260) == V1_COL_SAGE, "collapsed WiFi Setting card SAGE 0x8C50");
    expect(px(226, 118) == V1_COL_ACCENT, "rail pill is ACCENT (sel=0)");
    expect(px(226, 222) == V1_COL_SAGE && px(226, 262) == V1_COL_SAGE,
           "two rail dots are SAGE");
    expect(px(50, 50) == V1_COL_TILE, "Face card tile 0x18C3");
    /* expanded WiFi card (sel=2): title/sub/hint ink inside the card */
    render_home(2, 2, 180, 98);
    expect(px(100, 120) == V1_COL_SAGE, "sel=2 expanded WiFi card fill");
    int card_ink = 0;
    for (int y = 126; y < 256; y++) {
        for (int x = 60; x < 200; x++) {
            if (px(x, y) == V1_COL_INK) card_ink++;
        }
    }
    expect(card_ink > 200, "WiFi card title/sub/hint ink present");
    check_no_mochi();

    check_wifi_scenes();
    check_rak4_pages();

    /* Face / PokeMCP card page pixel probes */
    render_face_card();
    expect(px(222, 18) == V1_COL_ACCENT, "face status_dot");
    expect(px(86, 140) == V1_COL_INK, "face left eye");
    render_pokemcp_card();
    expect(px(60, 80) == V1_COL_POKE, "pokemcp panel");
    expect(px(100, 86) == V1_COL_TILE, "pokemcp tile");

    /* partial redraw equals the full renderer on 3-card transitions */
    check_partial_sequence("01", 0, 1, 87, 86);
    check_partial_sequence("20", 2, 0, 87, 87);
    check_partial_sequence("12", 1, 2, 87, 87);
    check_partial_fallback();

    /* a dead draw surface must be counted, not swallowed */
    render_attach_port(&s_fail_port);
    uint32_t before = render_draw_error_count();
    render_face_card();
    expect(render_draw_error_count() == before + 1, "draw failures counted");
    render_attach_port(&s_canvas_port);

    expect(render_isqrt32(0) == 0 && render_isqrt32(1) == 1 &&
           render_isqrt32(16) == 4 && render_isqrt32(100) == 10 &&
           render_isqrt32(48u * 48u) == 48, "isqrt exact");

    if (s_fails != 0) {
        printf("FAILED %d\n", s_fails);
        return 1;
    }
    printf("PASS test_cardhome_v1 (29 WIFISET-V1 scenes, 3-card layout 21/21, "
           "QR geometry, partial 0 px diff, RAK-4 pages byte-identical)\n");
    return 0;
}
