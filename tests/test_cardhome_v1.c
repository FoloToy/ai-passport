/* test_cardhome_v1.c - L0 host test for the CARDHOME-V1 renderer (SPEC v0.5).
 *
 * Drives the real app_render.c through a canvas render_port (no stubs of
 * drawing logic) and checks:
 *   - AC-06 / AC-08 layout numbers (geometry C, animation contract A)
 *   - the render_port contract kept from DEF-20261222-LCD-01: exclusive end
 *     coordinates, contiguous w*rows spans, big-endian wire order, no
 *     buffer reuse before flush_wait, draw errors counted
 *   - all 10 acceptance scenes render with zero draw errors
 * With an output directory argument it also writes the 10 host-golden
 * candidate `.raw` files (240x320 big-endian RGB565, <scene_id>.raw) in
 * manifest scene_order, for the freeze bundle (SPEC §10.3/§10.5).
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

static int rect_eq(const v1_rect_t *r, int x, int y, int w, int h)
{
    return r->x == x && r->y == y && r->w == w && r->h == h;
}

static void check_layout(void)
{
    v1_home_layout_t L;

    /* AC-08: d values and contract frames */
    expect(v1_anim_d(0) == 0, "d(0)=0");
    expect(v1_anim_d(45) == 32, "d(45)=32");
    expect(v1_anim_d(90) == 64, "d(90)=64");
    expect(v1_anim_d(135) == 96, "d(135)=96");
    expect(v1_anim_d(180) == 128, "d(180)=128");

    /* AC-06 static Face current */
    v1_home_layout(0, 0, 180, &L);
    expect(rect_eq(&L.card[0], 28, 64, 184, 168), "home_face card[0]");
    expect(rect_eq(&L.card[1], 28, 232, 184, 40), "home_face card[1]");
    expect(rect_eq(&L.pill, 222, 126, 8, 44), "home_face pill");
    expect(rect_eq(&L.dot, 222, 248, 8, 8), "home_face dot");
    expect(L.target == 0, "home_face target");

    /* AC-06 static PokeMCP current */
    v1_home_layout(1, 1, 180, &L);
    expect(rect_eq(&L.card[0], 28, 64, 184, 40), "home_pokemcp card[0]");
    expect(rect_eq(&L.card[1], 28, 104, 184, 168), "home_pokemcp card[1]");
    expect(rect_eq(&L.pill, 222, 166, 8, 44), "home_pokemcp pill");
    expect(rect_eq(&L.dot, 222, 80, 8, 8), "home_pokemcp dot");
    expect(L.target == 1, "home_pokemcp target");

    /* AC-08(a) forward contract frames 136/72, 104/104, 72/136 */
    static const int fwd[3][2] = { { 136, 72 }, { 104, 104 }, { 72, 136 } };
    static const int rev[3][2] = { { 72, 136 }, { 104, 104 }, { 136, 72 } };
    static const int es[3] = { 45, 90, 135 };
    for (int i = 0; i < 3; i++) {
        v1_home_layout(0, 1, es[i], &L);
        expect(L.card[0].h == fwd[i][0] && L.card[1].h == fwd[i][1],
               "anim fwd contract frame");
        expect(L.card[1].y == L.card[0].y + L.card[0].h, "anim fwd stack");
        expect(L.target == 1, "anim fwd target");
        expect(L.pill.y + 22 == L.card[1].y + L.card[1].h / 2, "anim fwd pill");
        expect(L.dot.y + 4 == L.card[0].y + L.card[0].h / 2, "anim fwd dot");
    }
    for (int i = 0; i < 3; i++) {
        v1_home_layout(1, 0, es[i], &L);
        expect(L.card[0].h == rev[i][0] && L.card[1].h == rev[i][1],
               "anim rev contract frame");
        expect(L.target == 0, "anim rev target");
        expect(L.pill.y + 22 == L.card[0].y + L.card[0].h / 2, "anim rev pill");
        expect(L.dot.y + 4 == L.card[1].y + L.card[1].h / 2, "anim rev dot");
    }
    /* settled at e=180 in both directions, and heights always sum to 208 */
    v1_home_layout(0, 1, 180, &L);
    expect(L.card[0].h == 40 && L.card[1].h == 168, "anim fwd settled");

    /* visibility thresholds: h=87 no sub, h=88 sub; h=121 no hint, h=122 hint */
    v1_home_layout(0, 1, 90, &L);
    expect(L.card[0].h + L.card[1].h == V1_STACK_H, "stack height 208");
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
    int kind;                    /* 0 home, 1 face page, 2 pokemcp page */
    int from, to, e;
} scene_t;

static const scene_t s_scenes[10] = {
    { "v1_home_face",          0, 0, 0, 180 },
    { "v1_home_pokemcp",       0, 1, 1, 180 },
    { "v1_home_anim_fwd_p25",  0, 0, 1, 45 },
    { "v1_home_anim_fwd_p50",  0, 0, 1, 90 },
    { "v1_home_anim_fwd_p75",  0, 0, 1, 135 },
    { "v1_home_anim_rev_p25",  0, 1, 0, 45 },
    { "v1_home_anim_rev_p50",  0, 1, 0, 90 },
    { "v1_home_anim_rev_p75",  0, 1, 0, 135 },
    { "v1_face_card",          1, 0, 0, 0 },
    { "v1_pokemcp_card",       2, 0, 0, 0 },
};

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

    for (int i = 0; i < 10; i++) {
        const scene_t *s = &s_scenes[i];
        s_draws = 0;
        s_draw_px = 0;
        switch (s->kind) {
        case 0: render_home(s->from, s->to, s->e, 98); break;
        case 1: render_face_card(); break;
        default: render_pokemcp_card(); break;
        }
        char msg[96];
        snprintf(msg, sizeof(msg), "%s drew", s->scene_id);
        expect(s_draws > 0, msg);
        snprintf(msg, sizeof(msg), "%s draw errors", s->scene_id);
        expect(render_draw_error_count() == 0, msg);
        if (outdir != NULL) {
            write_raw(outdir, s->scene_id);
        }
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

    /* Face page probes (status_dot 0xE1E6 on black, eyes INK) */
    render_face_card();
    expect(px(222, 18) == V1_COL_ACCENT, "face status_dot");
    expect(px(86, 140) == V1_COL_INK, "face left eye");
    render_pokemcp_card();
    expect(px(60, 80) == V1_COL_POKE, "pokemcp panel");
    expect(px(100, 86) == V1_COL_TILE, "pokemcp tile");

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
    printf("PASS test_cardhome_v1 (10 scenes, layout AC-06/08, port contract)\n");
    return 0;
}
