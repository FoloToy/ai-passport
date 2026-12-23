// capture_port.c - MODP streaming wrapper over the esp_lcd render port.
//
// Visual regression loop Layer 1 (shared/qa/evidence/2026-12-23/
// visual-loop-spec.md): the renderer pushes 8-row RGB565 bands through
// render_port_t; this port forwards each band to the panel unchanged and,
// while armed, streams the same wire bytes to the USB Serial/JTAG console
// as MODP v1 frames for the host decoder (tools/dump_decode.py).
//
// Safety notes:
//  * The stream reads the band buffer only AFTER draw() has queued it and
//    never writes it, so it cannot race the SPI DMA (the renderer still
//    waits on flush_wait before reuse).
//  * Each frame leaves in ONE usb_serial_jtag_write_bytes call, so console
//    log lines can only land between frames; the decoder rescans for the
//    MODP magic and CRC-checks, so interleaved noise is dropped, never
//    corrupts a canvas.
//  * If nothing is reading the port the write times out fast; the first
//    short write disarms capture so an unattended debug boot is not held
//    hostage by the dump (the panel keeps working normally).
//  * Compiled only when CONFIG_MOCHI_DEBUG_DUMP=y (Kconfig default n);
//    release builds never see this file.
#include "capture_port.h"

#include <string.h>

#include "modp_framing.h"

#include "driver/usb_serial_jtag.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "capture";

static const render_port_t *s_inner;      /* real esp_lcd port           */
static bool s_armed = true;               /* stream while true           */
static uint16_t s_seq;
static uint32_t s_sent;
static uint32_t s_skipped;
static uint8_t s_frame[MODP_FRAME_MAX];   /* one frame per driver write  */

/* One atomic console write per frame: the USB Serial/JTAG driver write is
 * serialised, so concurrent log output lands between frames, not inside. */
static bool sink_write(const uint8_t *buf, size_t len)
{
    int wrote = usb_serial_jtag_write_bytes(buf, len, pdMS_TO_TICKS(50));
    return wrote >= 0 && (size_t)wrote == len;
}

static bool cap_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1,
                     int16_t y1, const uint16_t *pixels)
{
    (void)ctx;
    if (s_inner == NULL || !s_inner->draw(s_inner->ctx, x0, y0, x1, y1,
                                          pixels)) {
        return false;    /* panel error: nothing to capture either */
    }
    if (!s_armed) {
        return true;
    }
    uint16_t nbytes = (uint16_t)((int32_t)(x1 - x0) * (y1 - y0) * 2);
    size_t n = modp_pack_band(s_frame, sizeof(s_frame), s_seq++,
                              x0, y0, x1, y1, pixels, nbytes);
    if (n == 0) {
        s_skipped++;
        return true;     /* geometry above the band cap: panel is fine */
    }
    if (!sink_write(s_frame, n)) {
        /* nobody is reading (or the port vanished): stop streaming */
        s_armed = false;
        s_skipped++;
        ESP_LOGW(TAG, "console sink stalled after %lu frames; dump disarmed",
                 (unsigned long)s_sent);
        return true;
    }
    s_sent++;
    return true;
}

static bool cap_flush_wait(void *ctx, uint32_t timeout_ms)
{
    return s_inner != NULL && s_inner->flush_wait(s_inner->ctx, timeout_ms);
}

const render_port_t *render_port_capture(void)
{
    static render_port_t port = {
        .draw = cap_draw,
        .flush_wait = cap_flush_wait,
        .ctx = NULL,
    };
    if (s_inner == NULL) {
        s_inner = render_port_esp_lcd();
        if (s_inner == NULL) {
            ESP_LOGE(TAG, "no esp_lcd port to wrap; capture inactive");
            return NULL;
        }
    }
    s_armed = true;
    s_seq = 0;
    s_sent = 0;
    s_skipped = 0;
    return &port;
}

void capture_end_scene(void)
{
    if (!s_armed) {
        return;
    }
    size_t n = modp_pack_end(s_frame, sizeof(s_frame), s_seq++);
    if (n != 0 && sink_write(s_frame, n)) {
        s_sent++;
    } else {
        s_skipped++;
    }
}

void capture_disarm(void)
{
    s_armed = false;
    ESP_LOGI(TAG, "boot dump done: %lu frames sent, %lu skipped",
             (unsigned long)s_sent, (unsigned long)s_skipped);
}

uint32_t capture_frames_sent(void)     { return s_sent; }
uint32_t capture_frames_skipped(void)  { return s_skipped; }
