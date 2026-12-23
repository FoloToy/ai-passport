/* face_anim.c - companion face expression scheduler (explicit states) */
#include "face_anim.h"

static uint32_t lcg_next(uint32_t *s)
{
    /* Numerical Recipes LCG - deterministic, fine for blink jitter */
    *s = 1664525u * *s + 1013904223u;
    return *s;
}

static void schedule_next_blink(face_ctx_t *f)
{
    uint32_t span = FACE_BLINK_MAX_MS - FACE_BLINK_MIN_MS;
    f->next_blink = FACE_BLINK_MIN_MS + (lcg_next(&f->lcg) % (span + 1u));
}

void face_init(face_ctx_t *f)
{
    f->expr = FACE_NORMAL;
    f->t_ms = 0;
    f->lcg = 0x20261221u; /* fixed seed: reproducible blink schedule */
    schedule_next_blink(f);
}

void face_tick(face_ctx_t *f, uint32_t dt_ms)
{
    f->t_ms += dt_ms;

    switch (f->expr) {
    case FACE_BLINK:
        if (f->t_ms >= FACE_BLINK_MS) {
            f->expr = FACE_NORMAL;
            f->t_ms = 0;
            schedule_next_blink(f);
        }
        break;
    case FACE_HAPPY:
        if (f->t_ms >= FACE_HAPPY_MS) {
            f->expr = FACE_NORMAL;
            f->t_ms = 0;
        }
        break;
    case FACE_NORMAL:
        if (f->t_ms >= f->next_blink) {
            f->expr = FACE_BLINK;
            f->t_ms = 0;
        }
        break;
    }
}

void face_button(face_ctx_t *f)
{
    f->expr = FACE_HAPPY;
    f->t_ms = 0;
}

face_expr_t face_expr(const face_ctx_t *f)
{
    return f->expr;
}

face_frame_t face_frame(const face_ctx_t *f)
{
    face_frame_t fr;
    fr.expr = f->expr;
    switch (f->expr) {
    case FACE_BLINK: fr.eyes_open = false; fr.mouth = 1; break;
    case FACE_HAPPY: fr.eyes_open = true;  fr.mouth = 2; break;
    default:         fr.eyes_open = true;  fr.mouth = 1; break;
    }
    return fr;
}
