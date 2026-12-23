/* card_shell.c - card stack model with edge-reveal + micro displacement.
 * No rotation anywhere: only integer x-translations, ease-out curve.
 */
#include "card_shell.h"
#include <string.h>

static uint8_t ease_out_cubic(uint16_t prog /* 0..255 */)
{
    /* 1-(1-t)^3 approximated with integer math; t = prog/255 */
    uint32_t t = prog, one_minus = 255u - t;
    uint32_t c = one_minus * one_minus * one_minus; /* max 255^3 ~ 16.5M, fits u32 */
    uint32_t r = 16581375u - c;                     /* 255^3 */
    return (uint8_t)(r / 65025u + (((r % 65025u) > 32512u) ? 1u : 0u)); /* /255^2 */
}

void cs_init(card_shell_t *cs, card_id_t focus)
{
    memset(cs, 0, sizeof(*cs));
    cs->cur = (int8_t)focus;
    cs->pending = -1;
}

bool cs_switching(const card_shell_t *cs) { return cs->pending >= 0; }

card_id_t cs_current(const card_shell_t *cs)
{
    return cs_switching(cs) ? (card_id_t)cs->pending : (card_id_t)cs->cur;
}

void cs_tick(card_shell_t *cs, uint32_t dt_ms)
{
    if (!cs_switching(cs)) {
        return;
    }
    if (cs->anim_ms >= CS_ANIM_MS || dt_ms > CS_ANIM_MS) {
        cs->anim_ms = 0;
        cs->cur = cs->pending;
        cs->pending = -1;
        return;
    }
    cs->anim_ms += (uint16_t)dt_ms;
    if (cs->anim_ms >= CS_ANIM_MS) {
        cs->anim_ms = 0;
        cs->cur = cs->pending;
        cs->pending = -1;
    }
}

void cs_button(card_shell_t *cs, bsp_btn_t btn)
{
    switch (btn) {
    case BSP_BTN_LEFT:
    case BSP_BTN_RIGHT:
        if (cs->entered) {
            break; /* inside detail view, L/R inert */
        }
        if (cs_switching(cs)) {
            break; /* already animating: ignore (no queuing, keeps it simple) */
        }
        cs->dir = (btn == BSP_BTN_RIGHT) ? 1 : -1;
        cs->pending = (int8_t)((cs->cur + cs->dir + CARD_COUNT) % CARD_COUNT);
        cs->anim_ms = 0;
        break;
    case BSP_BTN_OK:
        cs->entered = !cs->entered; /* enter detail / leave detail */
        break;
    case BSP_BTN_BACK:
        cs->entered = false;
        break;
    default:
        break;
    }
}

void cs_layout(const card_shell_t *cs, cs_rect_t *cur, cs_rect_t *next)
{
    const int16_t base_x = CS_CARD_X0;
    const int16_t base_y = CS_CARD_Y0;

    cur->x = base_x;
    cur->y = base_y;
    cur->w = CS_CARD_W;
    cur->h = CS_CARD_H;

    if (next == NULL) {
        return;
    }
    next->y = base_y;
    next->w = CS_CARD_W;
    next->h = CS_CARD_H;

    if (!cs_switching(cs)) {
        /* idle: layout only reports the RIGHT-switch target peeking at the
         * RIGHT screen edge (CS_EDGE_PX visible). The left-switch start
         * frame (24px at the LEFT edge) is produced by the switch entry,
         * not by this idle layout. Micro displacement only during anim.  */
        next->x = FW_SCREEN_W - CS_EDGE_PX; /* strip 216..240 visible */
        return;
    }

    /* switching: ease-out progress 0..255 */
    uint8_t prog = (uint8_t)((uint32_t)cs->anim_ms * 255u / CS_ANIM_MS);
    uint8_t e = ease_out_cubic(prog); /* 0..255 eased */

    /* current card: micro shift up to CS_SHIFT_PX toward dir, then settles */
    cur->x = base_x + (int16_t)((int32_t)cs->dir * CS_SHIFT_PX * (255 - e) / 255);
    /* incoming card: slides in from the dir side, edge-peek -> home */
    int16_t travel = (int16_t)((FW_SCREEN_W - CS_EDGE_PX) - CS_CARD_X0);
    int16_t off = (int16_t)((int32_t)travel * (255 - e) / 255);
    next->x = base_x + (int16_t)cs->dir * off;
}
