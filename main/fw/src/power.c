/* power.c - backlight/panel policy implementation */
#include "power.h"

static power_io_t io;
static power_mode_t cur = PWR_ON;

void power_init(const power_io_t *io_)
{
    io = *io_;
    cur = PWR_ON;
    io.backlight_set(POWER_ON_PCT);
}

void power_set(power_mode_t m)
{
    if (m == cur) {
        return; /* idempotent: no redundant panel/backlight chatter */
    }
    switch (m) {
    case PWR_ON:
        if (cur == PWR_OFF) {
            /* wake order: panel first, then backlight (avoids 1 bad frame) */
            io.panel_on();
        }
        io.backlight_set(POWER_ON_PCT);
        break;
    case PWR_DIM:
        if (cur == PWR_OFF) {
            io.panel_on(); /* defensive; SM never does OFF->DIM directly */
        }
        io.backlight_set(POWER_DIM_PCT);
        break;
    case PWR_OFF:
        io.backlight_set(0);
        io.panel_off(); /* DISPOFF stops GRAM scanning = the real power save */
        break;
    }
    cur = m;
}

power_mode_t power_mode(void) { return cur; }
