/* state_machine.c - implements the frozen state diagram.
 * Hardware effects are issued ONLY through power_set(); rendering hint
 * (which screen to draw) is read by the app loop from sm_state().
 */
#include "state_machine.h"
#include "power.h"

static void enter_c_bright(sm_ctx_t *sm)
{
    sm->state = ST_C_BRIGHT;
    power_set(PWR_ON);
}

static void enter_c_dim(sm_ctx_t *sm)
{
    sm->state = ST_C_DIM;
    power_set(PWR_DIM);
}

static void enter_b(sm_ctx_t *sm, bool from_a)
{
    sm->state = ST_B_SHELL;
    sm->from_a = from_a;
    power_set(PWR_ON); /* if woken from A: power.c does panel-then-backlight */
}

static void enter_a(sm_ctx_t *sm)
{
    sm->state = ST_A_OUT;
    power_set(PWR_OFF); /* backlight 0 + DISPOFF */
}

void sm_reset(sm_ctx_t *sm)
{
    sm->idle_ms = 0;
    sm->from_a = false;
    enter_c_bright(sm);
}

fw_state_t sm_state(const sm_ctx_t *sm) { return sm->state; }

void sm_tick(sm_ctx_t *sm, uint32_t dt_ms)
{
    sm->idle_ms += dt_ms;

    switch (sm->state) {
    case ST_C_BRIGHT:
        if (sm->idle_ms >= SM_T_AWAY_MS) {
            enter_a(sm);
        } else if (sm->idle_ms >= SM_T_DIM_MS) {
            enter_c_dim(sm);
        }
        break;
    case ST_C_DIM:
        if (sm->idle_ms >= SM_T_AWAY_MS) {
            enter_a(sm);
        }
        break;
    case ST_B_SHELL:
        if (sm->idle_ms >= SM_T_CARD_MS) {
            enter_c_bright(sm); /* back to face, stays lit */
            sm->idle_ms = 0;    /* FIX 2026-12-22 (S1.5 review): restart the C
                                    clocks, else last-key->A totals 180s instead
                                    of the spec's 210s and C dims after 30s. */
        }
        break;
    case ST_A_OUT:
        /* cloud bot runs on its own schedule; device waits for a key */
        break;
    }
}

void sm_button(sm_ctx_t *sm, bsp_btn_t btn)
{
    if (btn == BSP_BTN_NONE) {
        return;
    }
    switch (sm->state) {
    case ST_C_BRIGHT:
    case ST_C_DIM:
        enter_b(sm, false);
        break;
    case ST_B_SHELL:
        if (btn == BSP_BTN_BACK) {
            enter_c_bright(sm);
        }
        /* L/R/OK are consumed by card_shell; still reset the 30s timer: */
        sm->idle_ms = 0;
        break;
    case ST_A_OUT:
        enter_b(sm, true); /* wake: postcard card first */
        break;
    }
    sm->idle_ms = 0; /* every timing counts from the last keypress */
}

const char *sm_state_name(const sm_ctx_t *sm)
{
    switch (sm->state) {
    case ST_C_BRIGHT: return "C_BRIGHT";
    case ST_C_DIM:    return "C_DIM";
    case ST_B_SHELL:  return "B_SHELL";
    case ST_A_OUT:    return "A_OUT";
    }
    return "?";
}
