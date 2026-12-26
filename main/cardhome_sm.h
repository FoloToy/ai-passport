/* cardhome_sm.h - CARDHOME-V1.1 pure-logic UI state machine (SPEC v1.1).
 *
 * Platform-neutral: no ESP-IDF, no LVGL, no rendering. The device loop
 * (main.c) feeds key events + a millisecond clock and applies the returned
 * render / power requests; the host test (tests/test_cardhome_sm.c) drives
 * the same code with a fake clock and a fake NVS port.
 *
 * Contracts implemented here (SPEC §7.1 / §7.2 / §7.4, FLOW §4):
 *   - gesture x state matrix: HOME_FACE / HOME_POKEMCP / HOME_ANIM /
 *     CARD_FACE / CARD_POKEMCP (UP/DOWN wrap, OK open, LONG_OK noop/back)
 *   - animation window (AC-04 / AC-05): select -> 3 intermediate frames
 *     e=45/90/135 (tick P = 50 ms) -> commit on the first tick with
 *     elapsed >= 180 ms after all three frames were drawn; keys arriving
 *     inside the window are queued and drained (key + dropped pair, FIFO)
 *     on the commit tick before the commit line
 *   - HAPPY sub-state on CARD_FACE (900 ms, restart on key, abort on back)
 *   - idle power layer: 60 s DIM, 180 s OFF; DIM key restores light and is
 *     applied; OFF key only wakes to HOME_<sel> and is consumed
 *   - NVS last_card: boot classification (ok/missing/garbage/read_error),
 *     write only on commit when the value differs (ok/same/failed)
 *   - log lines exactly as SPEC §7.4 (no TAG prefix here; the device log
 *     callback adds it)
 *
 * Symbol names deliberately avoid the release-ELF forbidden substrings
 * (SPEC §7.5-4: v1_ / capture / modp_ / fault).
 */
#ifndef CARDHOME_SM_H
#define CARDHOME_SM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wifi_sm.h"      /* WF_* sub-state machine of the WiFi Setting card */

#define CH_T_DIM_MS     60000u   /* idle -> DIM (AC-17)                  */
#define CH_T_OFF_MS     180000u  /* idle -> OFF (AC-17)                  */
#define CH_T_HAPPY_MS   900u     /* Face page HAPPY burst (AC-11)        */
#define CH_TICK_MS      50u      /* loop / HOME_ANIM tick P (SPEC §7.3)  */
#define CH_T_ANIM_MS    180u     /* animation nominal T                  */
#define CH_ANIM_FRAMES  3u       /* intermediate frames e=45/90/135      */
#define CH_ANIM_E_STEP  45       /* contract sample points (AC-04)       */
#define CH_ANIM_Q_MAX   16u      /* same depth as the app_button ring    */

typedef enum {
    CH_EV_UP = 0,
    CH_EV_DOWN,
    CH_EV_OK,
    CH_EV_LONG_OK
} ch_event_t;

typedef enum {
    CH_ST_HOME_FACE = 0,
    CH_ST_HOME_POKEMCP,
    CH_ST_HOME_WIFISET,
    CH_ST_HOME_ANIM,
    CH_ST_CARD_FACE,
    CH_ST_CARD_POKEMCP,
    CH_ST_CARD_WIFI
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
    CH_RENDER_HOME,          /* render_home(from, to, e, battery_pct)   */
    CH_RENDER_FACE_CARD,     /* render_face_card()                      */
    CH_RENDER_POKEMCP_CARD   /* render_pokemcp_card()                   */
} ch_render_kind_t;

typedef struct {
    ch_render_kind_t kind;
    int from, to, e;
    /* AC-19 measurement gate (SPEC v0.6.3 §7.4 Q2, kept in v1.1 §7.4):
     * true only for the HOME frames that may emit `perf:`/`heap:` lines --
     * boot first frame, the three animation frames (e=45/90/135) and the
     * commit terminal frame.  `ui: wake`, `ui: back` and battery redraws
     * render with measure=false (no perf line). */
    bool measure;
    /* V1.1 §7.8 ④: animation frames and the commit terminal frame paint
     * through the band-compose partial path; boot, back, wake and battery
     * redraws stay full-frame. */
    bool partial;
    /* AC-04 `t=`: ms from `ui: select` to this frame's render start
     * (0 on the select tick itself); only meaningful with measure. */
    uint32_t t_ms;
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
    uint8_t sel;             /* 0 Face, 1 PokeMCP, 2 WiFi Setting       */
    /* WIFISET-V1: WiFi Setting card sub-state machine (owned by main.c /
     * the host test; NULL in tests that never open the card). */
    wf_ctx_t *wf;
    bool wf_was_suppressed;  /* idle reset when AP/WAIT/JOIN suppression ends */
    uint8_t entered;         /* 0 home, 1 card page                     */
    ch_power_t power;
    uint32_t idle_ms;
    /* animation window */
    uint8_t anim_from, anim_to;
    uint32_t anim_elapsed_ms;
    uint32_t anim_start_ms;  /* tick time of `ui: select` (t= origin)   */
    uint8_t anim_frames;     /* intermediate frames already drawn (0..3)*/
    ch_event_t anim_q[CH_ANIM_Q_MAX];
    uint8_t anim_q_n;
    /* HAPPY sub-state (CARD_FACE) */
    bool happy;
    uint32_t happy_left_ms;
    /* NVS: last value known to be stored (-1 = unknown) */
    int8_t saved_sel;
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
     * HOME sel=2) so the runtime does ble_stop + the heap pre sample. */
    bool wifi_enter;
} ch_out_t;

const char *ch_state_name(ch_state_t st);
const char *ch_event_name(ch_event_t ev);

/* AC-03: classify a last_card read into sel + restore reason. */
ch_restore_t ch_classify_last_card(ch_nvs_res_t res, size_t len, uint8_t value,
                                   uint8_t *out_sel);

void ch_init(ch_ctx_t *c, const ch_io_t *io);

/* Boot restore (AC-01/02/03): sets sel/state, logs `ui: restored ...`,
 * requests the settled HOME_<sel> frame (no animation) and power ON. */
void ch_boot(ch_ctx_t *c, ch_restore_t reason, uint8_t value, uint32_t now_ms,
             ch_out_t *out);

/* One tick: events drained from the key ring at tick start (FIFO), now_ms
 * = monotonic milliseconds; the device loop calls it on a deadline-paced
 * 50 ms grid (CH_TICK_MS, SPEC §7.8 ⑤). */
void ch_tick(ch_ctx_t *c, const ch_event_t *evs, uint8_t n, uint32_t now_ms,
             ch_out_t *out);

#endif
