// app_render.h - scene painter API for the Mochi card shell + face.
#ifndef APP_RENDER_H
#define APP_RENDER_H

#include "card_format.h"
#include "card_shell.h"
#include "face_anim.h"
#include <stdint.h>
#include <stdbool.h>

/* what the status/postcard cards need from the app state */
typedef struct {
    bool     has_postcard;   /* a validated card is stored in NVS      */
    card_t   post;           /* stored postcard (valid if has_post)   */
    uint8_t  battery;        /* 0..100 (bsp_battery_pct)              */
    bool     ble_connected;   /* central currently connected           */
    uint32_t seq;            /* stored postcard seq                    */
    bool     syncing;        /* inside the BLE advertising window     */
    bool     out;            /* device currently in A (away)           */
} shell_content_t;

void render_init(void);
void render_face(const face_ctx_t *f);
void render_shell(const card_shell_t *cs, const shell_content_t *c);

/* ---- host-test hooks (DEF-20261222-LCD-01 TC-RENDER-001..006) ----------
 * The renderer draws exclusively through a render_port_t surface. Device
 * builds wire the esp_lcd port inside render_init(); a host test calls
 * render_attach_port() with its mock FIRST so the device port is never
 * touched. Drawing logic itself is unchanged. */
struct render_port;
void render_attach_port(const struct render_port *port);

/* counts draw_bitmap failures + flush_wait timeouts: never silently
 * swallowed (root cause 6 of DEF-20261222-LCD-01) */
uint32_t render_draw_error_count(void);

/* exact integer sqrt used by fill_rr corners (TC-RENDER-005) */
int16_t render_isqrt32(uint32_t v);

/* five-band RGB565 self-test page (visual loop: swap judged from the dump,
 * panel polarity faults stay with the photo check) */
void render_colorpage(void);

#endif
