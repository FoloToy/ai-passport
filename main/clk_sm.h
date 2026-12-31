/* clk_sm.h - RAK-15 FACECLOCK-V1 pure-logic Face clock state machine
 * (SPEC v0.14 §4, §5.1, §5.3, §5.5, §9).
 *
 * Platform-neutral: no ESP-IDF, no rendering. The device loop (main.c +
 * clk_port.c) feeds the monotonic millisecond clock, the radio events and
 * the battery reads; this file emits every `clk:` log line of the §5.1
 * contract, the draw requests and the radio actions.
 *
 * State model (SPEC §5.3 "clk# epoch x clk 狀態矩陣"):
 *   CLK_ST_NONE     no valid time (nosrc: no creds; giveup: 3 tries spent)
 *   CLK_ST_SYNCING  phase INFLIGHT (attempt running) or RETRY (60 s wait)
 *   CLK_ST_VALID    epoch/mono_ms valid, minute ticks running
 *
 * Log lines produced here (bodies after "mochi: ", ESP-LOG tag mochi):
 *   clk: nosrc / sync start / sync ok epoch= mono_ms= / sync fail reason= ms=
 *   clk: sync skip why=fresh / sync giveup tries=3 / paint reason=enter|sync
 *   clk: radio off reason= ms= / tick local= due_ms= done_ms=
 * (clk: heap is device-side; the clk-seam: ack lines live in clk_seam.c.)
 *
 * Symbol names deliberately avoid the release-ELF forbidden substrings
 * (no "clk_seam_" prefix, no "clk#" literal here).
 */
#ifndef CLK_SM_H
#define CLK_SM_H

#include <stdbool.h>
#include <stdint.h>

#define CLK_MIN_EPOCH     1577836800u  /* AC-10 badtime threshold (2020-01-01Z) */
#define CLK_FRESH_S       86400u       /* AC-11: age < 24 h is fresh            */
#define CLK_MAX_TRIES     3u           /* AC-10: 1 attempt + 2 retries          */
#define CLK_RETRY_MS      60000u       /* fail line -> next start line (60 s)   */
#define CLK_GUARD_MS      15000u       /* per-attempt guard (start line + 15 s) */
#define CLK_UTC_OFF_S     (8u * 3600u) /* fixed UTC+8, no DST (AC-13)           */
#define CLK_BATT_EVERY_MS 1000u        /* AC-17 battery read cadence            */

typedef enum {
    CLK_ST_NONE = 0,       /* no valid time, not syncing                    */
    CLK_ST_SYNCING = 1,    /* in-flight attempt or retry-wait               */
    CLK_ST_VALID = 2       /* valid epoch, running clock                    */
} clk_state_t;

typedef enum {
    CLK_NONE_NONE = 0,
    CLK_NONE_NOSRC = 1,    /* no Wi-Fi creds in NVS (AC-8)                  */
    CLK_NONE_GIVEUP = 2    /* 3 attempts failed (AC-10)                     */
} clk_none_t;

typedef enum {
    CLK_PH_IDLE = 0,
    CLK_PH_INFLIGHT = 1,
    CLK_PH_RETRY = 2
} clk_phase_t;

/* draw requests (bit flags; SYNC and TICK can both be set on a tick that
 * lands on a minute boundary - the device applies SYNC first, then TICK) */
#define CLK_REN_SYNC 0x01u   /* clock band redraw; then log paint reason=sync */
#define CLK_REN_TICK 0x02u   /* minute flip band redraw; then log clk: tick   */
#define CLK_REN_FLIP 0x04u   /* band redraw, no log (seam shift in VALID)     */
#define CLK_REN_BATT 0x08u   /* battery mask redraw (3 x-clipped strips)      */

/* radio requests */
#define CLK_ACT_RADIO_ON      0x01u  /* bring up STA (+SNTP after got-IP)      */
#define CLK_ACT_RADIO_STOP    0x02u  /* silent teardown: after fail / abort    */
#define CLK_ACT_RADIO_OFF_LOG 0x04u  /* teardown if still up, then log
                                        `clk: radio off reason=<r> ms=<n>`     */

typedef struct {
    uint32_t ren;               /* CLK_REN_* flags (this iteration)         */
    uint32_t act;               /* CLK_ACT_* flags                          */
    const char *radio_off_reason; /* "synced" | "home" | "giveup"           */
    bool shot;                  /* seam clk# shot: device full-frame dump   */
    bool flipcap_capture;       /* the pending tick redraw opens the
                                   flipcap capture window this time         */
} clk_out_t;

/* radio events drained from the device port for this tick */
typedef struct {
    bool got_time;         /* SNTP answer captured                         */
    uint32_t tv_sec;       /* UTC seconds reported by SNTP                 */
    uint32_t tv_usec;      /* microsecond remainder of that time           */
    int64_t  mono_at_us;   /* esp_timer_get_time() at capture              */
    bool disc;             /* STA disconnected                             */
    int disc_reason;       /* WIFI_EVENT_STA_DISCONNECTED reason code      */
} clk_events_t;

typedef void (*clk_log_fn)(void *user, const char *line);

typedef enum {
    CLK_FOLLOW_NONE = 0,
    CLK_FOLLOW_FRESH,
    CLK_FOLLOW_NOSRC,
    CLK_FOLLOW_START
} clk_follow_t;

typedef struct {
    clk_log_fn log;
    void *log_user;

    clk_state_t state;
    clk_none_t none_why;
    clk_phase_t phase;

    /* time base: epoch_s (UTC s) is the time at monotonic mono_ms */
    bool have_epoch;
    uint32_t epoch_s;
    uint32_t mono_ms;
    int64_t last_ok_mono_ms;   /* monotonic ms of the last successful sync   */
    uint32_t due_ms;           /* next minute boundary (monotonic ms)        */

    /* scene (enter .. leave) */
    bool in_page;
    uint8_t tries;
    uint32_t start_mono;       /* t0 of the in-flight attempt (start line)   */
    uint32_t fail_mono;        /* t0 of the retry wait (last fail line)      */
    clk_follow_t enter_follow;
    bool sync_via_radio;       /* sync ok came from the real STA/SNTP path   */
    bool off_log_pending;      /* a radio-off line awaits its teardown       */
    const char *off_reason;    /* "synced" | "home" | "giveup"               */

    /* minute tick */
    bool tick_pending;         /* the current minute flip awaits its paint   */
    uint32_t tick_due_ms;      /* due_ms of that boundary                    */

    /* battery row (AC-17) */
    int batt_disp;             /* displayed: -1 none, 0..100                 */
    int batt_last;             /* last periodic read (already mapped)        */
    bool batt_latch;           /* seam latch override active                 */
    int batt_latch_val;
    uint32_t batt_next_ms;

    /* test seam (CONFIG_MOCHI_CLK_TEST drives these; harmless otherwise) */
    bool flipcap_armed;
    bool flipcap_capture;      /* this tick's redraw is the captured window  */
    bool shot_used;            /* scene ran clk# shot (harness hint)         */
} clk_ctx_t;

void clk_sm_init(clk_ctx_t *c, clk_log_fn log, void *user);

/* Page enter: call BEFORE the enter frame is drawn (it decides whether the
 * first frame is HH:MM or --:--). Emits nothing; the log lines follow the
 * paint through clk_sm_painted_enter(). */
void clk_sm_enter(clk_ctx_t *c, uint32_t now_ms, bool has_creds);

/* Initial battery read of the scene (AC-17): sets the displayed value and
 * arms the 1,000 ms cadence. */
void clk_sm_batt_enter(clk_ctx_t *c, uint32_t now_ms, int soc);

/* After the enter full-frame paint: logs `clk: paint reason=enter ...` and
 * the follow-up (sync skip why=fresh / clk: nosrc / clk: sync start). */
void clk_sm_painted_enter(clk_ctx_t *c, uint32_t now_ms, uint32_t ms,
                          clk_out_t *out);

/* Per-tick: events + guard + retry timer + minute flip (in page only). */
void clk_sm_tick(clk_ctx_t *c, uint32_t now_ms, const clk_events_t *ev,
                 clk_out_t *out);

/* After the `paint reason=sync` band redraw: logs the paint line and asks
 * for `radio off reason=synced` when the sync came from the real radio. */
void clk_sm_painted_sync(clk_ctx_t *c, uint32_t ms, clk_out_t *out);

/* After the minute-flip band redraw finished (incl. flush): logs
 * `clk: tick local= due_ms= done_ms=` and disarms a completed flipcap. */
void clk_sm_tick_painted(clk_ctx_t *c, uint32_t now_ms, uint32_t done_ms);

/* After the teardown for a CLK_ACT_RADIO_OFF_LOG request: logs the line. */
void clk_sm_radio_off_done(clk_ctx_t *c, uint32_t ms);

/* Page leave (ui: back, power=off): resets the scene (tries, battery latch,
 * flipcap). Returns true when a `radio off reason=home` is requested. */
bool clk_sm_leave(clk_ctx_t *c, uint32_t now_ms, clk_out_t *out);
/* v0.6 AC-17: same as clk_sm_leave() with an explicit radio-off reason
 * ("home" for ui: back, "off" for entering OFF). */
bool clk_sm_leave_reason(clk_ctx_t *c, uint32_t now_ms, const char *reason,
                         clk_out_t *out);

/* Current display state. valid=false -> the frame is "--:--". */
void clk_sm_display(const clk_ctx_t *c, uint32_t now_ms, int *hh, int *mm,
                    bool *valid, int *batt);

/* Battery periodic read scheduling (AC-17, 1,000 ms). */
bool clk_sm_batt_due(const clk_ctx_t *c, uint32_t now_ms);
void clk_sm_batt_feed(clk_ctx_t *c, uint32_t now_ms, int soc, clk_out_t *out);

/* ---- test seam operations (driven by clk_seam.c in debug builds) ------- */
/* clk# epoch <utc_s>: returns 0 accepted, 1 rejected why=nosrc,
 * 2 rejected why=giveup. `clk_sm_seam_epoch_aborts` tells the caller that
 * an in-flight attempt must be torn down between the ack line and
 * clk_sm_seam_epoch_apply(). */
int  clk_sm_seam_epoch_check(const clk_ctx_t *c);
bool clk_sm_seam_epoch_aborts(const clk_ctx_t *c);
void clk_sm_seam_epoch_apply(clk_ctx_t *c, uint32_t now_ms, uint32_t utc_s,
                             clk_out_t *out);

/* clk# shift <sec>: no-op in CLK_NONE (ack rc=0). */
void clk_sm_seam_shift(clk_ctx_t *c, uint32_t now_ms, uint32_t sec,
                       clk_out_t *out);

/* clk# batt <v> (v = -1 for none, 0..100) / clk# batt auto */
void clk_sm_seam_batt_set(clk_ctx_t *c, int v, clk_out_t *out);
void clk_sm_seam_batt_auto(clk_ctx_t *c, clk_out_t *out);

/* clk# flipcap <0|1> */
void clk_sm_seam_flipcap(clk_ctx_t *c, bool on);

#endif /* CLK_SM_H */
