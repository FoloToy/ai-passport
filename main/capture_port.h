// capture_port.h - debug-only framebuffer serial dump port (visual loop L1).
//
// Wraps the real esp_lcd render port: every band drawn by app_render.c is
// ALSO streamed to the USB Serial/JTAG console as a MODP v1 frame
// (main/modp_framing.h) after it is queued for the panel. Zero extra RAM
// beyond one pack buffer; compiled only when CONFIG_MOCHI_DEBUG_DUMP=y.
#ifndef CAPTURE_PORT_H
#define CAPTURE_PORT_H

#include <stdbool.h>

#include "render_port.h"

/* Device port: esp_lcd draw + MODP streaming. Capture starts ARMED. */
const render_port_t *render_port_capture(void);

/* Emit the END-of-scene marker (closes the current canvas snapshot). */
void capture_end_scene(void);

/* Stop streaming (frames keep going to the panel, nothing hits the
 * console). The boot dump disarms itself after the boot scenes. */
void capture_disarm(void);

/* Diagnostics for the boot log: frames streamed / skipped. */
uint32_t capture_frames_sent(void);
uint32_t capture_frames_skipped(void);

/* v0.6 debug seam (clk# shot / clk# flipcap): re-arm the stream for one
 * window. capture_arm() resets the MODP sequence to 0 so the window runs
 * from its first BAND frame to the END marker; capture_disarm_quiet()
 * closes it without the boot `capture: boot dump done` log line. */
void capture_arm(void);
void capture_disarm_quiet(void);

#endif
