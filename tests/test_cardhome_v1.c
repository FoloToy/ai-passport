/* test_cardhome_v1.c - L0 host test for the CARDHOME-V1.1 renderer (SPEC v1.1).
 *
 * Drives the real app_render.c through a canvas render_port (no stubs of
 * drawing logic) and checks:
 *   - AC-01/AC-02 layout numbers (geometry C, 5 animation sample points
 *     e=33/66/99/132/165, both directions)
 *   - AC-01: no `MOCHI` label (bbox (16,14,53,16) is all screen background)
 *   - the render_port contract kept from DEF-20261222-LCD-01: exclusive end
 *     coordinates, contiguous w*rows spans, big-endian wire order, no
 *     buffer reuse before flush_wait, draw errors counted
 *   - AC-17 partial redraw (band-compose blit, SPEC §7.8): pixel-identical
 *     to the full renderer on 12 frames (fwd 5 + rev 5 + both commit
 *     terminal frames, one with a battery change), every partial draw is a
 *     full 240x8 band, draw count stays inside the feasible domain
 *   - all 14 acceptance scenes render with zero draw errors; the 10
 *     animation scenes go through the partial path (same sequence as the
 *     device debug dump, AC-17 ②)
 *   - AC-17 ② / RAK4-M2-01: every acceptance scene is run on a FRESH
 *     0x0000 canvas (what tools/dump_decode.py gives each MODP scene) with
 *     the device debug-dump sequence, and must equal the full-frame
 *     reference frame pixel for pixel (0 px).  An animation scene that is
 *     not self-contained (e.g. only its 26 dirty bands) fails here: the
 *     footer hint and status rows would stay 0x0000.
 * With an output directory argument it also writes the 14 host-golden
 * candidate `.raw` files (240x320 big-endian RGB565, <scene_id>.raw) in
 * manifest scene_order plus `v11_boot_home.raw` (sibling), for the freeze
 * bundle (SPEC §7.7 D5/D7).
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

/* device wiring must not be pulled in on host */
const render_port_t *render_port_esp_lcd(void) { return NULL; }

#define W 240
#define H 320

static uint16_t s_canvas[H][W];      /* wire (byte-swapped) values as drawn */
static uint32_t s_draws;
static uint32_t s_draw_px;
static bool s_in_flight;
static int s_fails;
/* AC-17 ①: snapshots of the 5 intermediate frames + the terminal frame */
static uint16_t s_snap[6][H][W];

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

/* logical colour at (x, y) */
static uint16_t px(int x, int y)
{
    assert(x >= 0 && x < W && y >= 0 && y < H);
    return wire_of(s_canvas[y][x]);
}

static void write_raw(const char *dir, const char *scene_id)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.raw", dir, scene_id);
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

static int rect_eq(const home_rect_t *r, int x, int y, int w, int h)
{
    return r->x == x && r->y == y && r->w == w && r->h == h;
}

/* SPEC §5 sample table: e, d, fwd h_face, rev h_face (h_poke = 208 - h_face) */
static const int s_table_e[5]   = { 33, 66, 99, 132, 165 };
static const int s_table_d[5]   = { 23, 47, 70, 94, 117 };
static const int s_table_fwd[5] = { 145, 121, 98, 74, 51 };
static const int s_table_rev[5] = { 63, 87, 110, 134, 157 };

static void check_layout(void)
{
    home_layout_t L;

    /* contract d(e) = round_half_up(128 * e / 180) */
    expect(home_anim_d(0) == 0, "d(0)=0");
    expect(home_anim_d(33) == 23, "d(33)=23");
    expect(home_anim_d(66) == 47, "d(66)=47");
    expect(home_anim_d(99) == 70, "d(99)=70");
    expect(home_anim_d(132) == 94, "d(132)=94");
    expect(home_anim_d(165) == 117, "d(165)=117");
    expect(home_anim_d(180) == 128, "d(180)=128");
    /* the retired V1.0 sample points are not part of the v1.1 contract */
    expect(V1_ANIM_FRAMES == 5 && V1_ANIM_E_STEP == 33 && V1_ANIM_TICK_MS == 33 &&
           V1_ANIM_T_MS == 180 && V1_ANIM_E_STEP * V1_ANIM_FRAMES == 165,
           "v1.1 animation constants");

    /* AC-06 static Face current */
    home_layout(0, 0, 180, &L);
    expect(rect_eq(&L.card[0], 28, 64, 184, 168), "home_face card[0]");
    expect(rect_eq(&L.card[1], 28, 232, 184, 40), "home_face card[1]");
    expect(rect_eq(&L.pill, 222, 126, 8, 44), "home_face pill");
    expect(rect_eq(&L.dot, 222, 248, 8, 8), "home_face dot");
    expect(L.target == 0, "home_face target");

    /* AC-06 static PokeMCP current */
    home_layout(1, 1, 180, &L);
    expect(rect_eq(&L.card[0], 28, 64, 184, 40), "home_pokemcp card[0]");
    expect(rect_eq(&L.card[1], 28, 104, 184, 168), "home_pokemcp card[1]");
    expect(rect_eq(&L.pill, 222, 166, 8, 44), "home_pokemcp pill");
    expect(rect_eq(&L.dot, 222, 80, 8, 8), "home_pokemcp dot");
    expect(L.target == 1, "home_pokemcp target");

    /* AC-02: 5 sample points x 2 directions (10 layouts) */
    for (int i = 0; i < 5; i++) {
        int e = s_table_e[i];
        int hf = s_table_fwd[i], hp = V1_STACK_H - s_table_fwd[i];
        home_layout(0, 1, e, &L);
        expect(L.card[0].h == hf && L.card[1].h == hp, "anim fwd height table");
        expect(L.card[0].y == V1_STACK_Y && L.card[1].y == V1_STACK_Y + hf,
               "anim fwd stack");
        expect(L.target == 1, "anim fwd target");
        expect(L.pill.y + V1_PILL_H / 2 == L.card[1].y + L.card[1].h / 2,
               "anim fwd pill centre");
        expect(L.dot.y + V1_DOT / 2 == L.card[0].y + L.card[0].h / 2,
               "anim fwd dot centre");

        int hr = s_table_rev[i], hpr = V1_STACK_H - s_table_rev[i];
        home_layout(1, 0, e, &L);
        expect(L.card[0].h == hr && L.card[1].h == hpr, "anim rev height table");
        expect(L.card[1].y == V1_STACK_Y + hr, "anim rev stack");
        expect(L.target == 0, "anim rev target");
        expect(L.pill.y + V1_PILL_H / 2 == L.card[0].y + L.card[0].h / 2,
               "anim rev pill centre");
        expect(L.dot.y + V1_DOT / 2 == L.card[1].y + L.card[1].h / 2,
               "anim rev dot centre");
        expect(s_table_d[i] == home_anim_d(e), "sample table d(e)");
    }
    /* settled at e=180 in both directions, heights always sum to 208 */
    home_layout(0, 1, 180, &L);
    expect(L.card[0].h == 40 && L.card[1].h == 168, "anim fwd settled");
    home_layout(1, 0, 180, &L);
    expect(L.card[0].h == 168 && L.card[1].h == 40, "anim rev settled");

    /* visibility thresholds: h=87 no sub, h=88 sub; h=121 no hint, h=122 hint */
    home_layout(0, 1, 66, &L);       /* fwd e=66: Face 121 (<122), PokeMCP 87 (<88) */
    expect(L.card[0].h == 121 && L.card[0].h < V1_HINT_DY + 16, "e=66 Face: no hint");
    expect(L.card[1].h == 87 && L.card[1].h < V1_SUB_DY + 16, "e=66 PokeMCP: no sub");
    home_layout(0, 1, 99, &L);       /* fwd e=99: Face 98 (>=88 sub), Poke 110 (<122) */
    expect(L.card[0].h == 98 && L.card[0].h >= V1_SUB_DY + 16, "e=99 Face: sub only");
    expect(L.card[1].h == 110 && L.card[1].h < V1_HINT_DY + 16, "e=99 PokeMCP: no hint");
    home_layout(1, 0, 33, &L);       /* rev e=33: Face 63, PokeMCP 145 (>=122 hint) */
    expect(L.card[1].h == 145 && L.card[1].h >= V1_HINT_DY + 16, "rev e=33 PokeMCP: hint");
    expect(L.card[0].h + L.card[1].h == V1_STACK_H, "stack height 208");
}

/* count pixels that differ between the live canvas and a snapshot */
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

/* AC-17 ①: partial sequence from a full settled frame through e=33..165 to
 * the commit terminal frame; snapshot each partial frame, then render the
 * full-frame reference and require 0 px diff.  Prints the per-frame draw
 * count (SPEC §7.8: report information, not a gate beyond the budget). */
static void check_partial_sequence(const char *name, int from, int to,
                                   uint8_t bat0, uint8_t bat_term)
{
    char msg[128];
    /* the sequence must start on a full settled frame */
    render_home(from, from, 180, bat0);
    expect(render_draw_error_count() == 0, "partial base frame draw errors");
    for (int k = 0; k < 5; k++) {
        s_draws = 0;
        s_draw_px = 0;
        render_home_partial(from, to, s_table_e[k], bat0);
        memcpy(s_snap[k], s_canvas, sizeof(s_canvas));
        snprintf(msg, sizeof(msg), "partial %s e=%d draws=%lu px=%lu",
                 name, s_table_e[k], (unsigned long)s_draws,
                 (unsigned long)s_draw_px);
        printf("INFO %s\n", msg);
        expect(render_draw_error_count() == 0, "partial frame draw errors");
        expect(s_draws > 0 && s_draws <= 40,
               "partial frame draw count inside the 33 ms feasible domain");
        expect(s_draw_px == s_draws * W * 8,
               "every partial draw is one full 240x8 band");
    }
    s_draws = 0;
    s_draw_px = 0;
    render_home_partial(to, to, 180, bat_term);
    memcpy(s_snap[5], s_canvas, sizeof(s_canvas));
    printf("INFO partial %s terminal e=180 bat=%u draws=%lu px=%lu\n", name,
           (unsigned)bat_term, (unsigned long)s_draws, (unsigned long)s_draw_px);
    expect(render_draw_error_count() == 0, "partial terminal frame draw errors");
    expect(s_draws > 0 && s_draws <= 40, "partial terminal draw count <= 40");
    expect(s_draw_px == s_draws * W * 8, "terminal draws are full bands");
    if (bat_term != bat0) {
        /* R9: the battery rect must be in the dirty set -> more bands */
        expect(s_draws > 26, "battery change adds dirty bands (R9)");
    }

    /* full-frame reference for each of the 6 frames: 0 px diff */
    for (int k = 0; k < 5; k++) {
        render_home(from, to, s_table_e[k], bat0);
        snprintf(msg, sizeof(msg), "AC-17 0 px diff %s e=%d", name, s_table_e[k]);
        expect(diff_snap(k) == 0, msg);
    }
    render_home(to, to, 180, bat_term);
    snprintf(msg, sizeof(msg), "AC-17 0 px diff %s terminal bat=%u", name,
             (unsigned)bat_term);
    expect(diff_snap(5) == 0, msg);
}

static void check_partial_fallback(void)
{
    /* no previous HOME frame (card page on the panel) -> full frame */
    render_face_card();
    s_draws = 0;
    s_draw_px = 0;
    render_home_partial(0, 1, 33, 87);
    expect(s_draws > 40, "partial without a base frame falls back to full");
    expect(render_draw_error_count() == 0, "fallback draw errors");

    /* after a full settled frame the tracking is live again */
    render_home(0, 0, 180, 87);
    s_draws = 0;
    render_home_partial(0, 1, 33, 87);
    expect(s_draws > 0 && s_draws <= 40, "partial after full base is banded");
}

static void check_no_mochi(void)
{
    /* R1: the left status label is gone -- bbox (16,14,53,16) is all BG */
    for (int sel = 0; sel < 2; sel++) {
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
        /* the right-side battery readout is still drawn */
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

static bool s_failed_once;

static bool fail_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                      const uint16_t *pixels)
{
    (void)ctx; (void)x0; (void)y0; (void)x1; (void)y1; (void)pixels;
    if (!s_failed_once) {
        s_failed_once = true;
        return false;                /* exactly one rejected draw */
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

typedef struct {
    const char *scene_id;
    int kind;                    /* 0 home full, 1 face page, 2 pokemcp page,
                                    3 home partial (animation) */
    int from, to, e;
} scene_t;

/* SPEC v1.1 §5.1 manifest scene_order (14 scenes) */
static const scene_t s_scenes[14] = {
    { "v11_home_face",           0, 0, 0, 180 },
    { "v11_home_pokemcp",        0, 1, 1, 180 },
    { "v11_home_anim_fwd_e33",   3, 0, 1, 33  },
    { "v11_home_anim_fwd_e66",   3, 0, 1, 66  },
    { "v11_home_anim_fwd_e99",   3, 0, 1, 99  },
    { "v11_home_anim_fwd_e132",  3, 0, 1, 132 },
    { "v11_home_anim_fwd_e165",  3, 0, 1, 165 },
    { "v11_home_anim_rev_e33",   3, 1, 0, 33  },
    { "v11_home_anim_rev_e66",   3, 1, 0, 66  },
    { "v11_home_anim_rev_e99",   3, 1, 0, 99  },
    { "v11_home_anim_rev_e132",  3, 1, 0, 132 },
    { "v11_home_anim_rev_e165",  3, 1, 0, 165 },
    { "v11_face_card",           1, 0, 0, 0   },
    { "v11_pokemcp_card",        2, 0, 0, 0   },
};

/* decoder canvas: every scene starts at 0x0000 (tools/dump_decode.py) */
static void clear_canvas(void)
{
    memset(s_canvas, 0, sizeof(s_canvas));
    s_draws = 0;
    s_draw_px = 0;
}

/* the device debug-dump sequence for one scene (same calls as
 * main.c capture_v11_scenes, AC-17 ②); an animation scene is the full
 * settled `from` frame plus the band-compose partial frame in ONE scene */
static void device_scene(const scene_t *s)
{
    if (s->kind == 0) {
        render_home(s->from, s->to, s->e, 98);
    } else if (s->kind == 1) {
        render_face_card();
    } else if (s->kind == 2) {
        render_pokemcp_card();
    } else {
        render_home(s->from, s->from, V1_ANIM_T_MS, 98);
        s_draws = 0;
        s_draw_px = 0;
        render_home_partial(s->from, s->to, s->e, 98);
        printf("INFO dump scene %s partial draws=%lu px=%lu\n", s->scene_id,
               (unsigned long)s_draws, (unsigned long)s_draw_px);
        expect(s_draws > 0 && s_draws <= 40 && s_draw_px == s_draws * W * 8,
               "animation scene came from the banded partial path");
    }
}

/* the full-frame golden reference for a scene */
static void full_frame_reference(const scene_t *s)
{
    if (s->kind == 1) {
        render_face_card();
    } else if (s->kind == 2) {
        render_pokemcp_card();
    } else {
        render_home(s->from, s->to, s->e, 98);
    }
}

int main(int argc, char **argv)
{
    const char *outdir = (argc > 1) ? argv[1] : NULL;
    if (outdir != NULL) {
        mkdir(outdir, 0755);     /* ok if it already exists */
    }

    check_layout();

    render_attach_port(&s_canvas_port);
    render_init();
    expect(render_draw_error_count() == 0, "render_init draw errors");
    expect(s_draws > 0, "render_init drew");

    s_draws = 0;
    s_draw_px = 0;
    for (int i = 0; i < 14; i++) {
        const scene_t *s = &s_scenes[i];
        char msg[128];
        /* decoder semantics (AC-17 ② / RAK4-M2-01): each MODP scene starts
         * its canvas at 0x0000 and paints only the bands streamed inside
         * that scene, so the device sequence has to make every scene
         * self-contained. */
        clear_canvas();
        s_draws = 0;
        s_draw_px = 0;
        device_scene(s);
        snprintf(msg, sizeof(msg), "%s drew", s->scene_id);
        expect(s_draws > 0, msg);
        snprintf(msg, sizeof(msg), "%s draw errors", s->scene_id);
        expect(render_draw_error_count() == 0, msg);
        memcpy(s_snap[0], s_canvas, sizeof(s_canvas));
        if (outdir != NULL) {
            write_raw(outdir, s->scene_id);
        }
        clear_canvas();
        full_frame_reference(s);
        snprintf(msg, sizeof(msg),
                 "AC-17 2 dump scene %s: fresh 0x0000 canvas + device sequence"
                 " == full frame", s->scene_id);
        expect(diff_snap(0) == 0, msg);
    }
    if (outdir != NULL) {
        /* §7.7 D7: v11_boot_home is a sibling file, not a scene_order entry;
         * with NVS missing the boot render is the settled Face Home frame */
        render_home(0, 0, 180, 98);
        write_raw(outdir, "v11_boot_home");
    }

    /* byte order / palette probes on the settled Face Home frame */
    render_home(0, 0, 180, 98);
    expect(px(0, 0) == V1_COL_BG, "bg is black");
    expect(px(100, 100) == V1_COL_FACE, "Face card fill logical 0xEF19");
    expect(s_canvas[100][100] == wire_of(V1_COL_FACE), "wire swap big-endian");
    expect(px(20, 100) == V1_COL_BG, "left of card is bg (x=20)");
    expect(px(200, 70) == V1_COL_FACE, "right of card is Face fill (x=200,y=70)");
    expect(px(226, 130) == V1_COL_ACCENT, "rail pill is ACCENT");
    expect(px(226, 252) == V1_COL_SAGE, "rail dot is SAGE");
    expect(px(50, 70) == V1_COL_TILE, "Face card tile 0x18C3");
    expect(px(100, 236) == V1_COL_POKE, "collapsed PokeMCP card 0x5AEA");
    check_no_mochi();

    /* Face page probes (status_dot 0xE1E6 on black, eyes INK) */
    render_face_card();
    expect(px(222, 18) == V1_COL_ACCENT, "face status_dot");
    expect(px(86, 140) == V1_COL_INK, "face left eye");
    render_pokemcp_card();
    expect(px(60, 80) == V1_COL_POKE, "pokemcp panel");
    expect(px(100, 86) == V1_COL_TILE, "pokemcp tile");

    /* AC-17 ①: partial vs full, 12 frames (5 fwd + 5 rev + 2 terminals) */
    check_partial_sequence("fwd", 0, 1, 87, 86);     /* terminal battery change (R9) */
    check_partial_sequence("rev", 1, 0, 87, 87);     /* terminal battery unchanged   */
    check_partial_fallback();

    /* a dead draw surface must be counted, not swallowed */
    render_attach_port(&s_fail_port);
    uint32_t before = render_draw_error_count();
    render_face_card();
    expect(render_draw_error_count() == before + 1, "draw failures counted");
    render_attach_port(&s_canvas_port);

    /* isqrt (TC-RENDER-005) and error counting (never silently swallowed) */
    expect(render_isqrt32(0) == 0 && render_isqrt32(1) == 1 &&
           render_isqrt32(16) == 4 && render_isqrt32(100) == 10 &&
           render_isqrt32(48u * 48u) == 48, "isqrt exact");

    if (s_fails != 0) {
        printf("FAILED %d\n", s_fails);
        return 1;
    }
    printf("PASS test_cardhome_v1 (14 scenes, layout v1.1 AC-01/02, AC-17 partial 0 px diff, dump scenes on fresh 0x0000 canvas)\n");
    return 0;
}
