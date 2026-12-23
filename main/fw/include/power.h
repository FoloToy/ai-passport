/* power.h - backlight/panel policy. Single owner of the ordering rules.
 *
 * Rules (AI Passport community notes, see spec section on power):
 *   - A (out)  : backlight 0 AND panel DISPOFF. Backlight 0 alone does NOT
 *                stop panel scan current; DISPOFF does.
 *   - wake     : panel DISPON first, then backlight. Never backlight first.
 *   - C dim    : backlight low only (panel keeps scanning, instant dim-in).
 */
#ifndef POWER_H
#define POWER_H

#include "fw_types.h"

#define POWER_DIM_PCT      20u   /* C dim backlight level (0-100) */
#define POWER_ON_PCT       100u  /* full brightness */

typedef enum {
    PWR_OFF = 0,  /* backlight 0 + DISPOFF   (state A) */
    PWR_DIM,      /* backlight POWER_DIM_PCT (C dim)   */
    PWR_ON        /* backlight POWER_ON_PCT  (C bright, B shell) */
} power_mode_t;

/* io vtable injected so host tests can record ordering */
typedef struct {
    void (*backlight_set)(uint8_t pct);
    void (*panel_on)(void);
    void (*panel_off)(void);
} power_io_t;

void power_init(const power_io_t *io);
void power_set(power_mode_t m);       /* idempotent; skips redundant calls   */
power_mode_t power_mode(void);

#endif
