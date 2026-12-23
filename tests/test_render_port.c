/* test_render_port.c - host mock regression for the direct renderer.
 *
 * Implements the host half of DEF-20261222-LCD-01 (root causes A-D + 6):
 *   TC-RENDER-001  exclusive end coords, 1 px draws succeed, return checked
 *   TC-RENDER-002  contiguous w*rows pixels (no fixed 240 stride)
 *   TC-RENDER-003  big-endian RGB565 on the wire (byte swap)
 *   TC-RENDER-004  flush_wait before the band buffer is reused
 *   TC-RENDER-005  exact isqrt table
 * TC-RENDER-006 (fill_rr geometry sweep) and TC-RENDER-007 (on-device
 * visual) stay with SDET's suite; this file is the firmware-side guard so
 * the static gate fails if the renderer regresses again.
 */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "app_render.h"
#include "render_port.h"

/* device wiring must not be pulled in on host */
const render_port_t *render_port_esp_lcd(void) { return NULL; }

#define SCREEN_W 240
#define SCREEN_H 320

/* palette mirrors app_render.c (pre-swap RGB565) */
#define COL_BG      0x0862u
#define COL_CREAM   0xF718u
#define COL_WHITE   0xFFFFu
#define COL_GRAY    0x630Cu

static uint16_t wire_of(uint16_t col)
{
    return (uint16_t)((col << 8) | (col >> 8));
}

typedef struct {
    uint32_t draws;
    uint32_t waits;
    bool     in_flight;      /* set on draw, cleared by flush_wait */
    bool     fail_next;      /* inject a draw failure (root cause 6) */
    uint32_t failed_seen;    /* failed draws observed */
    bool     saw_face_band;  /* the 160-wide cream face body band */
    bool     saw_1px_row;    /* 1-row text draw (rejected pre-fix) */
    bool     saw_1px_col;    /* 1-col vertical draw (rejected pre-fix) */
} mock_t;

static mock_t s_mock;

/* geometry of render_face's body: fill_rr(40, 80, 160, 160, r=48) middle
 * span = fill_rect(40, 128, 160, 64) -> 8-row bands, w = 160 */
#define FACE_BODY_X0 40
#define FACE_BODY_X1 200

static bool mock_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1,
                      int16_t y1, const uint16_t *pixels)
{
    (void)ctx;
    mock_t *m = &s_mock;

    /* TC-RENDER-001: exclusive ends, in-screen, start < end. The pre-fix
     * inclusive ends hit start==end for every 1 px span and failed here. */
    assert(x0 >= 0 && y0 >= 0);
    assert(x1 > x0 && y1 > y0);
    assert(x1 <= SCREEN_W && y1 <= SCREEN_H);

    int w = x1 - x0;
    int h = y1 - y0;
    if (h == 1) { m->saw_1px_row = true; }
    if (w == 1) { m->saw_1px_col = true; }

    /* TC-RENDER-004: the band buffer may not be reused before the
     * previous DMA completed. Correct code waits after every draw, so a
     * second draw while in_flight is a regression. */
    assert(!m->in_flight);

    /* TC-RENDER-002 + 003: pixels are w*h CONTIGUOUS and already in panel
     * byte order. Check every pixel of the face body band (w = 160 < 240
     * catches the fixed-stride bug: stale background pixels leak into
     * the contiguous read) and of the first background band. */
    if (x0 == FACE_BODY_X0 && x1 == FACE_BODY_X1 && h == 8 &&
        y0 >= 128 && y0 < 192) {
        for (int i = 0; i < w * h; i++) {
            assert(pixels[i] == wire_of(COL_CREAM));
        }
        m->saw_face_band = true;
    }
    if (x0 == 0 && y0 == 0 && x1 == SCREEN_W && y1 == 8) {
        for (int i = 0; i < w * h; i++) {
            assert(pixels[i] == wire_of(COL_BG));
        }
    }

    if (m->fail_next) {
        m->fail_next = false;
        m->failed_seen++;
        return false;   /* renderer must count this, not swallow it */
    }
    m->in_flight = true;
    m->draws++;
    return true;
}

static bool mock_flush_wait(void *ctx, uint32_t timeout_ms)
{
    (void)ctx;
    (void)timeout_ms;
    s_mock.in_flight = false;
    s_mock.waits++;
    return true;
}

static const render_port_t s_mock_port = {
    .draw = mock_draw,
    .flush_wait = mock_flush_wait,
    .ctx = NULL,
};

int main(void)
{
    /* ---- TC-RENDER-005: exact integer sqrt table ----------------------- */
    static const struct { uint32_t in; int16_t out; } isqrt_tbl[] = {
        {0, 0}, {1, 1}, {2, 1}, {3, 1}, {4, 2}, {15, 3}, {16, 4},
        {17, 4}, {99, 9}, {100, 10}, {101, 10}, {2304, 48},
    };
    for (size_t i = 0; i < sizeof(isqrt_tbl) / sizeof(isqrt_tbl[0]); i++) {
        int16_t got = render_isqrt32(isqrt_tbl[i].in);
        if (got != isqrt_tbl[i].out) {
            fprintf(stderr, "isqrt(%u) = %d, want %d\n",
                    (unsigned)isqrt_tbl[i].in, (int)got, (int)isqrt_tbl[i].out);
            assert(false);
        }
    }

    /* ---- render_init: full-screen background through the mock ---------- */
    render_attach_port(&s_mock_port);
    render_init();
    assert(s_mock.draws == (uint32_t)(SCREEN_H / 8));   /* 40 bands */
    assert(s_mock.waits == s_mock.draws);               /* TC-RENDER-004 */
    assert(!s_mock.in_flight);

    /* ---- render_face: 160-wide body band must be contiguous + swapped -- */
    face_ctx_t f = { FACE_NORMAL, 0, 0, 0 };
    render_face(&f);
    assert(s_mock.saw_face_band);
    assert(s_mock.waits == s_mock.draws);
    assert(render_draw_error_count() == 0);

    /* blink: closed-eye 24x5 dark bars also exercise narrow multi-row
     * fills; a fixed-stride bug would smear them. */
    f.expr = FACE_BLINK;
    render_face(&f);
    assert(s_mock.saw_face_band);

    /* ---- render_shell: 1 px text rows and 1 px borders must succeed ----- */
    card_shell_t cs;
    cs_init(&cs, CARD_STATUS);
    shell_content_t c = {
        .has_postcard = false, .post = { 0 },
        .battery = 77, .ble_connected = false, .seq = 5,
        .syncing = false, .out = false,
    };
    render_shell(&cs, &c);
    assert(s_mock.saw_1px_row);   /* glyph rows: h == 1 draws accepted */
    assert(s_mock.saw_1px_col);   /* glyph verticals / progress border */

    /* ---- root cause 6: draw failures are counted, not swallowed -------- */
    uint32_t before = render_draw_error_count();
    s_mock.fail_next = true;
    render_face(&f);
    assert(s_mock.failed_seen == 1);
    assert(render_draw_error_count() > before);

    /* recovery: normal draw after a failure continues the scene */
    render_face(&f);
    assert(!s_mock.in_flight);
    assert(s_mock.waits == s_mock.draws);

    printf("test_render_port: PASS (%u draws, %u waits)\n",
           (unsigned)s_mock.draws, (unsigned)s_mock.waits);
    return 0;
}
