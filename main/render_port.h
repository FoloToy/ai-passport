// render_port.h - injectable draw surface for the direct renderer.
//
// app_render.c composes scenes through this port only, so host tests can
// drive the renderer against a mock surface (DEF-20261222-LCD-01
// TC-RENDER-001..006) while the device port wraps esp_lcd below.
// Pure C header: no IDF/LVGL includes, host tests compile it directly.
//
// draw: queue one band of RGB565 (already panel byte order, big-endian on
//   the wire). End coordinates are EXCLUSIVE (same convention as
//   esp_lcd_panel_draw_bitmap). pixels is w*h contiguous uint16 - the
//   caller does not touch it again until flush_wait returns true.
// flush_wait: block until every previously queued draw has finished
//   (timeout_ms bounded) and its pixels may be reused. Returns false on
//   timeout (caller must not silently pretend the transfer is done).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct render_port {
    bool (*draw)(void *ctx, int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                 const uint16_t *pixels);
    bool (*flush_wait)(void *ctx, uint32_t timeout_ms);
    void *ctx;
} render_port_t;

// Device wiring: esp_lcd_panel_draw_bitmap + SPI color-trans-done callback
// (registered post-creation via esp_lcd_panel_io_register_event_callbacks)
// + counting semaphore. Implemented in render_port.c (device only).
const render_port_t *render_port_esp_lcd(void);
