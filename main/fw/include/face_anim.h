/* face_anim.h - C stage Mochi-style companion face (minimal Sprint 1 set)
 *
 * Sprint 1 face set (final expression list waits for Design, spec section 6):
 *   NORMAL  - eyes open, small smile, occasional auto-blink
 *   BLINK   - 140 ms eyes-closed overlay during auto-blink
 *   HAPPY   - pressed any key while in C: bigger smile ~900 ms
 * Rendering is vector primitives (lines/rounded rects) - no bitmaps,
 * no big buffers; works with a partial LVGL/esp_lcd line buffer.
 * Deterministic pseudo-random blink schedule (LCG, fixed seed) so
 * host tests are reproducible.
 */
#ifndef FACE_ANIM_H
#define FACE_ANIM_H

#include "fw_types.h"
#include "bsp.h"

#define FACE_BLINK_MS     140u
#define FACE_HAPPY_MS     900u
#define FACE_BLINK_MIN_MS 2400u
#define FACE_BLINK_MAX_MS 5000u

typedef enum { FACE_NORMAL = 0, FACE_BLINK, FACE_HAPPY } face_expr_t;

typedef struct {
    face_expr_t expr;     /* current expression                    */
    uint32_t    t_ms;     /* time in current expression            */
    uint32_t    next_blink; /* countdown to next auto-blink (ms)   */
    uint32_t    lcg;      /* deterministic PRNG state              */
} face_ctx_t;

typedef struct {
    face_expr_t expr;
    bool  eyes_open;    /* renderer: draw open eyes or closed lines */
    uint8_t mouth;      /* 0 flat, 1 small smile, 2 big smile        */
} face_frame_t;

void face_init(face_ctx_t *f);
void face_tick(face_ctx_t *f, uint32_t dt_ms);
void face_button(face_ctx_t *f);       /* any key in C -> HAPPY burst */
face_frame_t face_frame(const face_ctx_t *f);
face_expr_t  face_expr(const face_ctx_t *f);

#endif
