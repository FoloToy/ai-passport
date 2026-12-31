/* cardhome_sm.h - CARDHOME-V0.6 pure-logic UI state machine
 * (SPEC CARDHOME-V0.6 v0.6 rev4 §7.1-§7.3, AC-05..AC-17).
 *
 * Platform-neutral: no ESP-IDF, no LVGL, no rendering. The device loop
 * (main.c) feeds key events + a millisecond clock and applies the returned
 * render / power requests; the host test (tests/test_cardhome_sm.c) drives
 * the same code with a fake clock, a fake NVS writer and a fake log sink.
 *
 * Contracts implemented here (SPEC v1.2 §4 / §7.1-§7.3):
 *   - HOME_GRID(sel, available[4]): the two-level home (2x2 filled icon
 *     grid + preview panel).  UP/DOWN wrap 0->1->2->3->0 / reverse
 *     instantly (no animation window, no NVS write, no radio, no card
 *     logic); OK enters CARD_* only when available[sel] and writes
 *     last_card exactly once; OK on a preparing card (available[sel]=false)
 *     is blocked with `ui: home blocked sel=<n>`; LONG_OK in HOME_GRID is a
 *     no-op.
 *   - CARD_FACE / CARD_CLOCK / CARD_POKEMCP / CARD_WIFISET: LONG_OK returns
 *     to HOME_GRID with sel unchanged (`ui: back from=... sel=<n>`); card
 *     semantics otherwise unchanged (Face HAPPY 900 ms; CARD_CLOCK short
 *     presses are silent no-ops, AC-16(g); PokeMCP placeholder keys; WiFi
 *     Setting WF_* keys).
 *   - idle power layer (AC-17, RAK-40): 30 s DIM, 60 s OFF.  In HOME_GRID a
 *     key at DIM only restores the light (consumed, `ui: wake sel=<n>`); in
 *     CARD_* the key is applied normally and no wake line is printed.  At
 *     OFF any key wakes to HOME_GRID with sel unchanged (no NVS re-read) and
 *     is consumed.
 *   - NVS last_card: boot classification (ok/missing/garbage/read_error),
 *     value range 0..3.
 *   - log lines exactly as SPEC v0.6 §7.3 (no TAG prefix here; the device
 *     log callback adds it).
 *
 * Symbol names deliberately avoid the release-ELF forbidden substrings
 * (v1_ / capture / modp_ / fault).
 */
#ifndef CARDHOME_SM_H
#define CARDHOME_SM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wifi_sm.h"      /* WF_* sub-state machine of the WiFi Setting card */

#define CH_T_DIM_MS     30000u   /* idle -> DIM (AC-17, RAK-40)          */
#define CH_T_OFF_MS     60000u   /* idle -> OFF (AC-17, RAK-40)          */
#define CH_T_HAPPY_MS   900u     /* Face page HAPPY burst                */
#define CH_TICK_MS      50u      /* loop tick                            */
#define CH_CARD_N       4u       /* Face / Clock / PokeMCP / WiFi Setting */
#define CH_SEL_MAX      3u       /* last_card value range 0..3           */
#define CH_AVAIL_ALL    0x0Fu    /* available[4] = all four cards        */

typedef enum {
    CH_EV_UP = 0,
    CH_EV_DOWN,
    CH_EV_OK,
    CH_EV_LONG_OK
} ch_event_t;

typedef enum {
    CH_ST_HOME_GRID = 0,
    CH_ST_CARD_FACE,
    CH_ST_CARD_CLOCK,
    CH_ST_CARD_POKEMCP,
    CH_ST_CARD_WIFISET
} ch_state_t;

typedef enum {
    CH_PWR_ON = 0,
    CH_PWR_DIM,
    CH_PWR_OFF
} ch_power_t;

typedef enum {
    CH_RESTORE_OK = 0,
    CH_RESTORE_MISSING,
    CH_RESTORE_GARBAGE,
    CH_RESTORE_READ_ERROR
} ch_restore_t;

/* platform-neutral NVS read result (main.c maps esp_err_t onto this) */
typedef enum {
    CH_NVS_OK = 0,
    CH_NVS_NOT_FOUND,
    CH_NVS_TYPE_MISMATCH,
    CH_NVS_LEN_MISMATCH,
    CH_NVS_READ_ERROR
} ch_nvs_res_t;

typedef enum {
    CH_RENDER_NONE = 0,
    CH_RENDER_HOME_GRID,     /* render_home_grid(sel, avail, battery_pct)  */
    CH_RENDER_FACE_CARD,     /* render_face_card()                         */
    CH_RENDER_CLOCK_CARD,    /* render_clock_card(hh, mm, valid, batt)     */
    CH_RENDER_POKEMCP_CARD   /* render_pokemcp_card()                      */
} ch_render_kind_t;

typedef struct {
    ch_render_kind_t kind;
    uint8_t sel;         /* HOME_GRID: selected card 0..3                  */
    uint8_t avail;       /* HOME_GRID: available[4] bit mask               */
    /* AC-14 measurement gate: true only for the HOME_GRID frames that may
     * emit a `perf: frame kind=home ms=` line -- boot first frame, every
     * selection frame and the back-to-home frame.  Wake repaints and
     * battery redraws render with measure=false (no perf line). */
    bool measure;
    /* true only on selection frames: render_home_grid_partial() repaints
     * the preview panel + the two cells whose border changed (SPEC §7.1). */
    bool partial;
    /* true only on selection frames (answer to `ui: select`): AC-14 samples
     * the free heap before the render and keeps the minimum. */
    bool select;
} ch_render_t;

/* ports: log sink + last_card writer (host tests inject fakes) */
typedef struct {
    void (*log)(void *user, const char *line);
    void *log_user;
    bool (*save_last_card)(void *user, uint8_t value);
    void *nvs_user;
} ch_io_t;

typedef struct {
    ch_io_t io;
    ch_state_t state;
    uint8_t sel;             /* 0 Face, 1 Clock, 2 PokeMCP, 3 WiFi Setting */
    uint8_t avail;           /* available[4] bit mask (SPEC §11 R2)        */
    /* WIFISET-V1: WiFi Setting card sub-state machine (owned by main.c /
     * the host test; NULL in tests that never open the card). */
    wf_ctx_t *wf;
    bool wf_was_suppressed;  /* idle reset when AP/WAIT/JOIN suppression ends */
    uint8_t entered;         /* 0 home, 1 card page                        */
    ch_power_t power;
    uint32_t idle_ms;
    /* HAPPY sub-state (CARD_FACE) */
    bool happy;
    uint32_t happy_left_ms;
    /* tick clock */
    uint32_t last_tick_ms;
    bool ticked;
} ch_ctx_t;

/* requests for the caller after one tick (last render request wins) */
typedef struct {
    ch_render_t render;
    bool power_set;
    ch_power_t power;
    /* WIFISET-V1: set on the tick that opens the WiFi Setting card (OK on
     * HOME_GRID sel=3) so the runtime does ble_stop + the heap pre sample. */
    bool wifi_enter;
} ch_out_t;

const char *ch_state_name(ch_state_t st);
const char *ch_event_name(ch_event_t ev);

/* AC-07: classify a last_card read into sel + restore reason. */
ch_restore_t ch_classify_last_card(ch_nvs_res_t res, size_t len, uint8_t value,
                                   uint8_t *out_sel);

void ch_init(ch_ctx_t *c, const ch_io_t *io);

/* SPEC §7.1 / §11 R2: available[4] bit mask (bit0 Face, bit1 Clock,
 * bit2 PokeMCP, bit3 WiFi Setting).  Default after ch_init() is CH_AVAIL_ALL. */
void ch_set_available(ch_ctx_t *c, uint8_t avail_mask);

/* Boot restore (AC-07): sets sel/state, logs `ui: restored ...`, requests
 * the HOME_GRID frame (measured) and power ON. */
void ch_boot(ch_ctx_t *c, ch_restore_t reason, uint8_t value, uint32_t now_ms,
             ch_out_t *out);

/* One tick: events drained from the key ring at tick start (FIFO), now_ms
 * = monotonic milliseconds; the device loop calls it on a deadline-paced
 * 50 ms grid (CH_TICK_MS). */
void ch_tick(ch_ctx_t *c, const ch_event_t *evs, uint8_t n, uint32_t now_ms,
             ch_out_t *out);

#endif
