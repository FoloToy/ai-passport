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
//    corrupting a canvas.
//  * If nothing is reading the port the write times out; after a few
//    consecutive stalls capture disarms so an unattended debug boot is not
//    held hostage by the dump (the panel keeps working normally).
//  * Compiled only when CONFIG_MOCHI_DEBUG_DUMP=y (Kconfig default n);
//    release builds never see this file.
//
// VISLOOP round 1 (2026-12-23) fixed two sink defects:
//  1. The console runs on the no-driver VFS path (nothing installs the
//     USB Serial/JTAG driver at startup), so the first
//     usb_serial_jtag_write_bytes() failed with "driver is not initialized
//     yet" and the old code treated that as "nobody is reading" and
//     disarmed the dump permanently after 0 frames. The driver is now
//     installed here (TX ring big enough for whole frames) and a missing
//     driver is a distinct, retried state - never a permanent disarm.
//  2. Console log lines written through the no-driver VFS path go straight
//     into the hardware FIFO and could land INSIDE a frame that the driver
//     ISR is draining, which would CRC-fail that band. The console VFS is
//     therefore switched to the driver for the rest of the boot, so log
//     output and frames are serialised on the same TX ring and mutex.
#include "capture_port.h"

#include <string.h>

#include "modp_framing.h"

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "capture";

/* One whole frame must fit in the driver TX ring, otherwise
 * xRingbufferSend() inside usb_serial_jtag_write_bytes() would block for
 * the whole timeout and then drop the frame. Two frames of headroom lets
 * one frame drain while the next is queued. */
#define SINK_TX_RING_BYTES    (2u * MODP_FRAME_MAX + 512u)   /* 8232 B */
#define SINK_RX_RING_BYTES    256u   /* driver requires > 64 B    */
#define SINK_WRITE_TIMEOUT_MS 200u   /* per frame, all-or-nothing */
#define SINK_STALL_LIMIT      3u     /* consecutive stalled frames */
#define SINK_NOTREADY_LIMIT   8u     /* frames to keep retrying    */

typedef enum {
    SINK_OK = 0,          /* frame queued for the host                 */
    SINK_NOT_READY,       /* driver missing / could not be installed   */
    SINK_STALLED,         /* driver ready, nobody drained the ring     */
} sink_result_t;

static const render_port_t *s_inner;      /* real esp_lcd port           */
static bool s_armed = true;               /* stream while true           */
static bool s_sink_ready;                 /* driver installed + VFS ok   */
static uint8_t s_stalls;                  /* consecutive stalled frames  */
static uint8_t s_notready;                /* consecutive not-ready frames*/
static uint16_t s_seq;
static uint32_t s_sent;
static uint32_t s_skipped;
static uint8_t s_frame[MODP_FRAME_MAX];   /* one frame per driver write  */

/* Install the USB Serial/JTAG driver once and route console output through
 * it. Returns false while the sink is unusable; the caller retries on the
 * next frame instead of disarming (a driver that cannot be installed is a
 * build/environment problem, not "nobody is reading"). */
static bool sink_open(void)
{
    if (s_sink_ready) {
        return true;
    }
    if (usb_serial_jtag_is_driver_installed()) {
        ESP_LOGI(TAG, "usb_serial_jtag driver already installed");
    } else {
        usb_serial_jtag_driver_config_t cfg = {
            .tx_buffer_size = SINK_TX_RING_BYTES,
            .rx_buffer_size = SINK_RX_RING_BYTES,
        };
        esp_err_t err = usb_serial_jtag_driver_install(&cfg);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "usb_serial_jtag_driver_install failed: %s",
                     esp_err_to_name(err));
            return false;
        }
        ESP_LOGI(TAG, "usb_serial_jtag driver installed (tx ring %u B)",
                 (unsigned)SINK_TX_RING_BYTES);
    }
    /* From here on console logs share the driver TX ring with the frames:
     * a log line can only land between frames, never inside one. The
     * driver-mode VFS write is fail-fast (one 50 ms attempt, then it drops
     * characters) so an unread console cannot stall the boot. */
    usb_serial_jtag_vfs_use_driver();
    s_sink_ready = true;
    return true;
}

/* One atomic console write per frame: usb_serial_jtag_write_bytes() either
 * queues ALL bytes in the TX ring or returns 0, so a frame is never torn
 * by a short write. */
static sink_result_t sink_write(const uint8_t *buf, size_t len)
{
    if (!sink_open()) {
        return SINK_NOT_READY;
    }
    int wrote = usb_serial_jtag_write_bytes(buf, len,
                                            pdMS_TO_TICKS(SINK_WRITE_TIMEOUT_MS));
    return (wrote > 0 && (size_t)wrote == len) ? SINK_OK : SINK_STALLED;
}

/* Bookkeeping shared by band frames and the END marker. Returns true while
 * the dump stays armed. */
static bool sink_account(sink_result_t r)
{
    if (r == SINK_OK) {
        s_sent++;
        s_stalls = 0;
        s_notready = 0;
        return true;
    }
    s_skipped++;
    if (r == SINK_NOT_READY) {
        s_notready++;
        if (s_notready >= SINK_NOTREADY_LIMIT) {
            s_armed = false;
            ESP_LOGE(TAG, "console sink never became ready (%u frames, "
                     "%lu sent); dump disarmed",
                     (unsigned)s_notready, (unsigned long)s_sent);
            return false;
        }
        return true;                     /* retry on the next frame      */
    }
    s_stalls++;
    if (s_stalls >= SINK_STALL_LIMIT) {
        s_armed = false;
        ESP_LOGW(TAG, "console sink stalled (%u consecutive frames, "
                 "%lu sent); dump disarmed",
                 (unsigned)s_stalls, (unsigned long)s_sent);
        return false;
    }
    ESP_LOGW(TAG, "console sink stalled (frame %lu, %u/%u before disarm)",
             (unsigned long)s_sent, (unsigned)s_stalls,
             (unsigned)SINK_STALL_LIMIT);
    return true;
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
    sink_account(sink_write(s_frame, n));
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
    s_stalls = 0;
    s_notready = 0;
    /* Try once now so the boot log shows the sink state before the first
     * band; a failure here is retried per frame, not fatal. */
    if (!sink_open()) {
        ESP_LOGW(TAG, "console sink not ready yet; will retry per frame");
    }
    return &port;
}

void capture_end_scene(void)
{
    if (!s_armed) {
        return;
    }
    size_t n = modp_pack_end(s_frame, sizeof(s_frame), s_seq++);
    if (n == 0) {
        s_skipped++;
        return;
    }
    sink_account(sink_write(s_frame, n));
}

void capture_disarm(void)
{
    s_armed = false;
    ESP_LOGI(TAG, "boot dump done: %lu frames sent, %lu skipped "
             "(usb_serial_jtag driver stays installed, console stays on it)",
             (unsigned long)s_sent, (unsigned long)s_skipped);
}

/* v0.6 debug seam (clk# shot / clk# flipcap): re-arm the stream for one
 * window.  capture_arm() resets the MODP sequence to 0 so the window runs
 * from its first BAND frame to the END marker; capture_disarm_quiet()
 * closes it without the boot `capture: boot dump done` log line. */
void capture_arm(void)
{
    s_armed = true;
    s_seq = 0;
    s_sent = 0;
    s_skipped = 0;
    s_stalls = 0;
    s_notready = 0;
    (void)sink_open();
}

void capture_disarm_quiet(void)
{
    s_armed = false;
}

uint32_t capture_frames_sent(void)     { return s_sent; }
uint32_t capture_frames_skipped(void)  { return s_skipped; }
