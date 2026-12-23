/* state_machine.h - device UI state machine (spec section 3, frozen 2026-12-11)
 *
 * States: C_BRIGHT (face, lit) -> C_DIM (face, dim) -> B_SHELL (cards) -> A_OUT
 *
 * Timings (from LAST keypress, spec #4 / state table):
 *   C_BRIGHT   60s no key  -> C_DIM    (backlight dim)
 *   C (either)180s no key  -> A_OUT    (backlight 0 + DISPOFF)
 *   B_SHELL    30s no key  -> C_BRIGHT (face)
 *   any key in C           -> B_SHELL  (backlight restore)
 *   any key in A           -> B_SHELL, postcard card focused
 *                            (wake: panel first, then backlight - power.c)
 *   B_SHELL "back" (long-press OK) -> C_BRIGHT
 *
 * Deep sleep (~7 min) is Sprint 2 scope; NOT implemented here.
 */
#ifndef STATE_MACHINE_H
#define STATE_MACHINE_H

#include "fw_types.h"
#include "bsp.h"

#define SM_T_DIM_MS    60000u  /* C bright -> C dim            */
#define SM_T_AWAY_MS   180000u /* C -> A (out, screen off)     */
#define SM_T_CARD_MS   30000u  /* B shell -> C face            */

typedef enum {
    ST_C_BRIGHT = 0,
    ST_C_DIM,
    ST_B_SHELL,
    ST_A_OUT
} fw_state_t;

typedef struct {
    fw_state_t state;
    uint32_t   idle_ms;   /* ms since last button (drives all timeouts) */
    bool       from_a;    /* B entered from A: focus postcard card      */
} sm_ctx_t;

void        sm_reset(sm_ctx_t *sm);          /* boot -> C_BRIGHT          */
fw_state_t  sm_state(const sm_ctx_t *sm);
void        sm_tick(sm_ctx_t *sm, uint32_t dt_ms);
void        sm_button(sm_ctx_t *sm, bsp_btn_t btn);

const char *sm_state_name(const sm_ctx_t *sm); /* for logs */

#endif
