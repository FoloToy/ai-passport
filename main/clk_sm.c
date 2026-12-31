/* clk_sm.c - RAK-15 FACECLOCK-V1 pure-logic clock state machine.
 * See clk_sm.h for the contract summary; every log line and threshold
 * mirrors SPEC v0.14 §4 / §5.1 / §5.3 / §5.5. */
#include "clk_sm.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "app_render.h"   /* face_batt_disp (AC-17 mapping, pure) */
#include "wifi_sm.h"      /* wf_reason_str: WIFI-SETTING §4.7 table */

/* ------------------------------------------------------------------ log -- */

static void clk_log(clk_ctx_t *c, const char *fmt, ...)
{
    if (c->log == NULL) {
        return;
    }
    char line[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    c->log(c->log_user, line);
}

/* ------------------------------------------------------------- time math -- */

static void hhmm_of(uint32_t epoch_s, int *hh, int *mm)
{
    uint32_t s = (uint32_t)((epoch_s + CLK_UTC_OFF_S) % 86400u);
    *hh = (int)(s / 3600u);
    *mm = (int)((s / 60u) % 60u);
}

static uint32_t cur_epoch(const clk_ctx_t *c, uint32_t now_ms)
{
    int64_t d = ((int64_t)now_ms - (int64_t)c->mono_ms) / 1000;
    return (uint32_t)((int64_t)c->epoch_s + d);
}

/* Next minute boundary strictly after `now` for a time base (epoch @ mono). */
static uint32_t next_due_ms(uint32_t epoch_s, uint32_t mono_ms, uint32_t now)
{
    int64_t due = (int64_t)mono_ms +
                  (int64_t)(60u - (epoch_s % 60u)) * 1000;
    while (due <= (int64_t)now) {
        due += 60000;
    }
    return (uint32_t)due;
}

/* Install a new time base (sync ok / seam epoch >= threshold). A boundary
 * that already fell in the same second is kept as a pending tick (AC-4
 * same-second rule: apply the new epoch first, never drop the tick). */
static void set_time_base(clk_ctx_t *c, uint32_t now_ms, uint32_t epoch_s,
                          uint32_t mono_ms)
{
    c->have_epoch = true;
    c->epoch_s = epoch_s;
    c->mono_ms = mono_ms;
    c->last_ok_mono_ms = (int64_t)now_ms;
    int64_t raw = (int64_t)mono_ms + (int64_t)(60u - (epoch_s % 60u)) * 1000;
    if (raw <= (int64_t)now_ms) {
        c->tick_pending = true;
        c->tick_due_ms = (uint32_t)raw;
        c->due_ms = (uint32_t)raw + 60000u;
        while ((int32_t)(c->due_ms - now_ms) <= 0) {
            c->due_ms += 60000u;
        }
    } else {
        c->due_ms = (uint32_t)raw;
    }
}

/* ------------------------------------------------------------- attempts -- */

static void request_radio_off_log(clk_ctx_t *c, const char *reason,
                                  clk_out_t *out)
{
    c->off_log_pending = true;
    c->off_reason = reason;
    out->act |= CLK_ACT_RADIO_OFF_LOG;
    out->radio_off_reason = reason;
}

static void start_attempt(clk_ctx_t *c, uint32_t now_ms, clk_out_t *out)
{
    c->state = CLK_ST_SYNCING;
    c->phase = CLK_PH_INFLIGHT;
    c->start_mono = now_ms;
    clk_log(c, "clk: sync start");
    out->act |= CLK_ACT_RADIO_ON;
}

static void fail_attempt(clk_ctx_t *c, uint32_t now_ms, const char *reason,
                         clk_out_t *out)
{
    uint32_t ms = (uint32_t)(now_ms - c->start_mono);
    clk_log(c, "clk: sync fail reason=%s ms=%u", reason, (unsigned)ms);
    if (c->tries < 255u) {
        c->tries++;
    }
    /* SPEC v0.9 n-5: every fail tears the radio down right away and prints
     * no `radio off` line; the ms= above stops at the fail decision. */
    out->act |= CLK_ACT_RADIO_STOP;
    if (c->tries >= CLK_MAX_TRIES) {
        c->state = CLK_ST_NONE;
        c->none_why = CLK_NONE_GIVEUP;
        c->phase = CLK_PH_IDLE;
        clk_log(c, "clk: sync giveup tries=3");
        request_radio_off_log(c, "giveup", out);
    } else {
        c->phase = CLK_PH_RETRY;
        c->fail_mono = now_ms;
    }
}

/* Successful time acquisition (real SNTP or seam epoch >= threshold). */
static void sync_ok(clk_ctx_t *c, uint32_t now_ms, uint32_t epoch_s,
                    uint32_t mono_ms, clk_out_t *out, bool via_radio)
{
    c->tries = 0u;
    c->state = CLK_ST_VALID;
    c->phase = CLK_PH_IDLE;
    c->none_why = CLK_NONE_NONE;
    c->sync_via_radio = via_radio;
    set_time_base(c, now_ms, epoch_s, mono_ms);
    clk_log(c, "clk: sync ok epoch=%u mono_ms=%u", (unsigned)epoch_s,
            (unsigned)mono_ms);
    out->ren |= CLK_REN_SYNC;
}

/* ------------------------------------------------------------------ API -- */

void clk_sm_init(clk_ctx_t *c, clk_log_fn log, void *user)
{
    memset(c, 0, sizeof(*c));
    c->log = log;
    c->log_user = user;
    c->state = CLK_ST_NONE;
    c->phase = CLK_PH_IDLE;
    c->batt_disp = -1;
    c->batt_last = -1;
    c->batt_latch_val = -1;
}

void clk_sm_enter(clk_ctx_t *c, uint32_t now_ms, bool has_creds)
{
    c->in_page = true;
    c->tries = 0u;
    c->tick_pending = false;
    c->shot_used = false;
    c->flipcap_armed = false;
    c->flipcap_capture = false;
    c->batt_latch = false;
    c->batt_latch_val = -1;

    bool fresh = false;
    if (c->have_epoch && c->state == CLK_ST_VALID) {
        int64_t age = ((int64_t)now_ms - c->last_ok_mono_ms) / 1000;
        fresh = (age >= 0 && (uint64_t)age < (uint64_t)CLK_FRESH_S);
    }
    if (fresh) {
        c->enter_follow = CLK_FOLLOW_FRESH;     /* first frame HH:MM */
        return;
    }
    /* AC-11: every non-fresh enter starts as --:--; a >=24 h old value must
     * never reach the panel (validity is dropped before the first paint). */
    c->state = CLK_ST_NONE;
    c->none_why = CLK_NONE_NONE;
    c->phase = CLK_PH_IDLE;
    if (has_creds) {
        c->state = CLK_ST_SYNCING;              /* display stays --:-- */
        c->enter_follow = CLK_FOLLOW_START;
    } else {
        c->none_why = CLK_NONE_NOSRC;
        c->enter_follow = CLK_FOLLOW_NOSRC;
    }
}

void clk_sm_batt_enter(clk_ctx_t *c, uint32_t now_ms, int soc)
{
    int v = face_batt_disp(soc);
    c->batt_disp = v;
    c->batt_last = v;
    c->batt_latch = false;
    c->batt_latch_val = -1;
    c->batt_next_ms = now_ms + CLK_BATT_EVERY_MS;
}

void clk_sm_painted_enter(clk_ctx_t *c, uint32_t now_ms, uint32_t ms,
                          clk_out_t *out)
{
    clk_log(c, "clk: paint reason=enter zone=frame ms=%u", (unsigned)ms);
    switch (c->enter_follow) {
    case CLK_FOLLOW_FRESH:
        clk_log(c, "clk: sync skip why=fresh");
        break;
    case CLK_FOLLOW_NOSRC:
        clk_log(c, "clk: nosrc");
        break;
    case CLK_FOLLOW_START:
        start_attempt(c, now_ms, out);
        break;
    default:
        break;
    }
    c->enter_follow = CLK_FOLLOW_NONE;
}

void clk_sm_tick(clk_ctx_t *c, uint32_t now_ms, const clk_events_t *ev,
                 clk_out_t *out)
{
    if (!c->in_page) {
        return;
    }
    /* a minute boundary that fell due before this tick's events */
    bool tick_now = (c->state == CLK_ST_VALID &&
                     (int32_t)(now_ms - c->due_ms) >= 0);
    uint32_t due_now = c->due_ms;

    if (c->state == CLK_ST_SYNCING && c->phase == CLK_PH_INFLIGHT) {
        if (ev != NULL && ev->got_time) {
            if (ev->tv_sec < CLK_MIN_EPOCH) {
                fail_attempt(c, now_ms, "badtime", out);
            } else {
                /* mono_ms = (mono_at_tv_us - tv_usec) / 1000 (SPEC §5.1) */
                int64_t m = (ev->mono_at_us - (int64_t)ev->tv_usec) / 1000;
                if (m < 0) {
                    m = 0;
                }
                sync_ok(c, now_ms, ev->tv_sec, (uint32_t)m, out, true);
                if (c->due_ms <= now_ms) {
                    /* sync ok and the minute boundary in the same second:
                     * keep the tick (same-second rule), new time base applied */
                    c->tick_pending = true;
                    c->tick_due_ms = c->due_ms;
                    c->due_ms = next_due_ms(c->epoch_s, c->mono_ms,
                                            now_ms + 1u);
                }
            }
        } else if (ev != NULL && ev->disc) {
            const char *rs = wf_reason_str(ev->disc_reason, NULL);
            fail_attempt(c, now_ms, rs, out);
        } else if ((int32_t)(now_ms - c->start_mono) >= (int32_t)CLK_GUARD_MS) {
            /* signed: a caller-side stale now (now_ms < start_mono, e.g. a
             * tick in the same loop iteration that just painted) must not
             * wrap the guard into an instant timeout. */
            fail_attempt(c, now_ms, "timeout", out);
        }
    }

    if (c->state == CLK_ST_SYNCING && c->phase == CLK_PH_RETRY &&
        (int32_t)(now_ms - c->fail_mono) >= (int32_t)CLK_RETRY_MS) {
        start_attempt(c, now_ms, out);
    }

    if (tick_now && c->state == CLK_ST_VALID && !c->tick_pending) {
        c->tick_pending = true;
        c->tick_due_ms = due_now;
        c->due_ms = due_now + 60000u;
        while ((int32_t)(c->due_ms - now_ms) <= 0) {
            c->due_ms += 60000u;
        }
    }

    if (c->tick_pending && c->state == CLK_ST_VALID) {
        out->ren |= CLK_REN_TICK;
        /* flipcap captures this tick's own band redraw; a sync repaint in
         * the same iteration voids it and the next minute is measured. */
        if (c->flipcap_armed && (out->ren & CLK_REN_SYNC) == 0u) {
            c->flipcap_capture = true;
            out->flipcap_capture = true;
        }
    }
}

void clk_sm_painted_sync(clk_ctx_t *c, uint32_t ms, clk_out_t *out)
{
    clk_log(c, "clk: paint reason=sync zone=band ms=%u", (unsigned)ms);
    if (c->sync_via_radio) {
        c->sync_via_radio = false;
        request_radio_off_log(c, "synced", out);
    }
}

void clk_sm_tick_painted(clk_ctx_t *c, uint32_t now_ms, uint32_t done_ms)
{
    int hh = 0, mm = 0;
    hhmm_of(cur_epoch(c, now_ms), &hh, &mm);
    clk_log(c, "clk: tick local=%02d:%02d due_ms=%u done_ms=%u", hh, mm,
            (unsigned)c->tick_due_ms, (unsigned)done_ms);
    c->tick_pending = false;
    if (c->flipcap_capture) {
        c->flipcap_capture = false;
        c->flipcap_armed = false;      /* captured once -> auto disarm */
    }
}

void clk_sm_radio_off_done(clk_ctx_t *c, uint32_t ms)
{
    const char *reason = (c->off_reason != NULL) ? c->off_reason : "home";
    c->off_log_pending = false;
    clk_log(c, "clk: radio off reason=%s ms=%u", reason, (unsigned)ms);
    c->off_reason = NULL;
}

bool clk_sm_leave(clk_ctx_t *c, uint32_t now_ms, clk_out_t *out)
{
    return clk_sm_leave_reason(c, now_ms, "home", out);
}

/* v0.6 AC-17: leaving CARD_CLOCK because the screen went OFF closes an
 * open sync period with `clk: radio off reason=off ms=<n>` (the caller
 * prints the radio_off heap line and no exit line).  Leaving while no
 * radio is open (fresh skip / nosrc / synced / giveup) logs nothing. */
bool clk_sm_leave_reason(clk_ctx_t *c, uint32_t now_ms, const char *reason,
                         clk_out_t *out)
{
    (void)now_ms;
    if (!c->in_page) {
        return false;
    }
    c->in_page = false;
    c->tries = 0u;
    c->tick_pending = false;
    c->flipcap_armed = false;
    c->flipcap_capture = false;
    c->batt_latch = false;
    c->batt_latch_val = -1;
    c->shot_used = false;
    if (c->state == CLK_ST_SYNCING ||
        (c->state == CLK_ST_NONE && c->none_why == CLK_NONE_NONE)) {
        /* leaving while syncing (in-flight or retry-wait): close the sync
         * period with `radio off reason=home` (AC-9; retry-wait logs a
         * short ms because the radio is already down) */
        bool syncing = (c->state == CLK_ST_SYNCING);
        c->state = CLK_ST_NONE;
        c->none_why = CLK_NONE_NONE;
        c->phase = CLK_PH_IDLE;
        if (syncing) {
            request_radio_off_log(c, (reason != NULL) ? reason : "home", out);
            return true;
        }
    }
    return false;
}

void clk_sm_display(const clk_ctx_t *c, uint32_t now_ms, int *hh, int *mm,
                    bool *valid, int *batt)
{
    bool v = (c->state == CLK_ST_VALID);
    if (valid != NULL) {
        *valid = v;
    }
    if (v) {
        int h = 0, m = 0;
        hhmm_of(cur_epoch(c, now_ms), &h, &m);
        if (hh != NULL) {
            *hh = h;
        }
        if (mm != NULL) {
            *mm = m;
        }
    } else {
        if (hh != NULL) {
            *hh = 0;
        }
        if (mm != NULL) {
            *mm = 0;
        }
    }
    if (batt != NULL) {
        *batt = c->batt_disp;
    }
}

/* --------------------------------------------------------------- battery -- */

bool clk_sm_batt_due(const clk_ctx_t *c, uint32_t now_ms)
{
    return c->in_page && (int32_t)(now_ms - c->batt_next_ms) >= 0;
}

void clk_sm_batt_feed(clk_ctx_t *c, uint32_t now_ms, int soc, clk_out_t *out)
{
    int v = face_batt_disp(soc);
    c->batt_last = v;
    c->batt_next_ms = now_ms + CLK_BATT_EVERY_MS;
    if (!c->batt_latch && v != c->batt_disp) {
        /* AC-17: redraw only when the displayed value changed, and never
         * override a latched seam value */
        c->batt_disp = v;
        out->ren |= CLK_REN_BATT;
    }
}

/* ------------------------------------------------------------ seam ops --- */

int clk_sm_seam_epoch_check(const clk_ctx_t *c)
{
    if (c->state != CLK_ST_NONE) {
        return 0;
    }
    return (c->none_why == CLK_NONE_NOSRC) ? 1 : 2;
}

bool clk_sm_seam_epoch_aborts(const clk_ctx_t *c)
{
    return c->state == CLK_ST_SYNCING && c->phase == CLK_PH_INFLIGHT;
}

void clk_sm_seam_epoch_apply(clk_ctx_t *c, uint32_t now_ms, uint32_t utc_s,
                             clk_out_t *out)
{
    if (utc_s >= CLK_MIN_EPOCH) {
        /* S11 in every accepted state: equivalent success, no `start`, no
         * `radio off`; an aborted in-flight attempt already had its teardown
         * run by the caller. mono_ms = now (SPEC §5.1). */
        sync_ok(c, now_ms, utc_s, now_ms, out, false);
        return;
    }
    if (c->state == CLK_ST_VALID) {
        /* S12: single badtime injection, zero side effects */
        uint32_t s0 = now_ms;
        clk_log(c, "clk: sync start");
        clk_log(c, "clk: sync fail reason=badtime ms=%u",
                (unsigned)(now_ms - s0));
        return;
    }
    /* S13: CLK_SYNCING (in-flight already aborted by the caller, or
     * retry-wait): injected attempt counts as one try, no STA. */
    c->phase = CLK_PH_INFLIGHT;
    c->start_mono = now_ms;
    clk_log(c, "clk: sync start");
    clk_log(c, "clk: sync fail reason=badtime ms=%u",
            (unsigned)(now_ms - c->start_mono));
    if (c->tries < 255u) {
        c->tries++;
    }
    if (c->tries >= CLK_MAX_TRIES) {
        c->state = CLK_ST_NONE;
        c->none_why = CLK_NONE_GIVEUP;
        c->phase = CLK_PH_IDLE;
        clk_log(c, "clk: sync giveup tries=3");
        request_radio_off_log(c, "giveup", out);
    } else {
        c->phase = CLK_PH_RETRY;
        c->fail_mono = now_ms;
    }
}

void clk_sm_seam_shift(clk_ctx_t *c, uint32_t now_ms, uint32_t sec,
                       clk_out_t *out)
{
    if (c->state == CLK_ST_NONE) {
        return;                    /* no epoch / last_ok to move: no-op */
    }
    c->epoch_s += sec;
    c->last_ok_mono_ms -= (int64_t)sec * 1000;
    if (c->state == CLK_ST_VALID) {
        /* mono_ms unchanged; recompute the next minute boundary */
        c->due_ms = next_due_ms(c->epoch_s, c->mono_ms, now_ms);
        if (c->tick_pending) {
            /* pending flip keeps its due; the new due is the one after */
            c->due_ms = c->tick_due_ms + 60000u;
            while ((int32_t)(c->due_ms - now_ms) <= 0) {
                c->due_ms += 60000u;
            }
        }
        out->ren |= CLK_REN_FLIP;
    }
}

void clk_sm_seam_batt_set(clk_ctx_t *c, int v, clk_out_t *out)
{
    c->batt_latch = true;
    c->batt_latch_val = v;
    c->batt_disp = v;
    out->ren |= CLK_REN_BATT;
}

void clk_sm_seam_batt_auto(clk_ctx_t *c, clk_out_t *out)
{
    c->batt_latch = false;
    if (c->batt_last != c->batt_disp) {
        c->batt_disp = c->batt_last;
        out->ren |= CLK_REN_BATT;
    }
}

void clk_sm_seam_flipcap(clk_ctx_t *c, bool on)
{
    c->flipcap_armed = on;
    if (!on) {
        c->flipcap_capture = false;
    }
}
