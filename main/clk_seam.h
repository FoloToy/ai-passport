/* clk_seam.h - RAK-15 FACECLOCK-V1 debug-only test seam (SPEC §5.3, AC-14).
 *
 * Compiled ONLY with CONFIG_MOCHI_CLK_TEST (which depends on
 * CONFIG_MOCHI_DEBUG_DUMP). Reads `clk# <cmd>` lines from the USB
 * Serial/JTAG console and drives the clock state machine:
 *
 *   clk# epoch <utc_s>              (state matrix, S11/S12/S13)
 *   clk# batt <0-100|none|auto>     (latched display override / release)
 *   clk# shift <sec>                (epoch += sec, age += sec)
 *   clk# flipcap <0|1>              (one-minute band capture window)
 *   clk# shot                       (full-frame MODP dump)
 *
 * Every accepted or rejected command prints exactly one ack line
 *   clk-seam: <cmd> rc=0
 *   clk-seam: <cmd> rc=1 why=<badarg|notclock|dim|off|nosrc|giveup>
 * (never with the argument echoed back). This file owns the "clk#"
 * literals and the clk_seam_* symbols: the release build must contain
 * neither (AC-14 nm/strings check).
 */
#ifndef CLK_SEAM_H
#define CLK_SEAM_H

#include <stdbool.h>
#include <stdint.h>

#include "clk_sm.h"

typedef struct {
    clk_ctx_t *clk;
    void *user;
    /* command gate: 0 allowed (Face inner page + screen on),
     * 1 notclock, 2 dim, 3 off */
    int (*gate)(void *user);
    uint32_t (*now_ms)(void *user);
    void (*log)(void *user, const char *line);       /* mochi: body line */
    void (*apply)(void *user, const clk_out_t *out); /* radio/draw/shot  */
} clk_seam_io_t;

void clk_seam_bind(const clk_seam_io_t *io);

/* Drain the USB Serial/JTAG console and dispatch every complete line. */
void clk_seam_pump(void);

/* One console line (exposed for host tests; no serial involved). */
void clk_seam_handle_line(const char *line);

#endif /* CLK_SEAM_H */
