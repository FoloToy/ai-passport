/* cardhome_sm.c - CARDHOME-V0.6 pure-logic UI state machine
 * (SPEC CARDHOME-V0.6 v0.6 rev4).  See cardhome_sm.h for the contract. */
#include "cardhome_sm.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

const char *ch_state_name(ch_state_t st)
{
    switch (st) {
    case CH_ST_HOME_GRID:     return "HOME_GRID";
    case CH_ST_CARD_FACE:     return "CARD_FACE";
    case CH_ST_CARD_CLOCK:    return "CARD_CLOCK";
    case CH_ST_CARD_POKEMCP:  return "CARD_POKEMCP";
    case CH_ST_CARD_WIFISET:  return "CARD_WIFI";
    }
    return "?";
}

const char *ch_event_name(ch_event_t ev)
{
    switch (ev) {
    case CH_EV_UP:      return "UP";
    case CH_EV_DOWN:    return "DOWN";
    case CH_EV_OK:      return "OK";
    case CH_EV_LONG_OK: return "LONG_OK";
    }
    return "?";
}

static const char *restore_name(ch_restore_t r)
{
    switch (r) {
    case CH_RESTORE_OK:        return "ok";
    case CH_RESTORE_MISSING:   return "missing";
    case CH_RESTORE_GARBAGE:   return "garbage";
    case CH_RESTORE_READ_ERROR:
    default:                   return "read_error";
    }
}

static void ch_log(ch_ctx_t *c, const char *fmt, ...)
{
    if (c->io.log == NULL) {
        return;
    }
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    c->io.log(c->io.log_user, buf);
}

static void key_line(ch_ctx_t *c, ch_event_t ev)
{
    ch_log(c, "ui: key=%s state=%s sel=%u entered=%u", ch_event_name(ev),
           ch_state_name(c->state), (unsigned)c->sel, (unsigned)c->entered);
}

static const char *card_name(uint8_t sel)
{
    switch (sel) {
    case 0u:  return "face";
    case 1u:  return "clock";
    case 2u:  return "pokemcp";
    default:  return "wifi";
    }
}

static bool is_available(const ch_ctx_t *c, uint8_t sel)
{
    return (c->avail & (uint8_t)(1u << sel)) != 0u;
}

static void grid_render_req(ch_out_t *out, uint8_t sel, uint8_t avail,
                            bool measure, bool partial, bool select)
{
    out->render.kind = CH_RENDER_HOME_GRID;
    out->render.sel = sel;
    out->render.avail = avail;
    out->render.measure = measure;
    out->render.partial = partial;
    out->render.select = select;
}

static void power_req(ch_out_t *out, ch_power_t p)
{
    out->power_set = true;
    out->power = p;
}

ch_restore_t ch_classify_last_card(ch_nvs_res_t res, size_t len, uint8_t value,
                                   uint8_t *out_sel)
{
    if (out_sel != NULL) {
        *out_sel = 0;
    }
    switch (res) {
    case CH_NVS_NOT_FOUND:
        return CH_RESTORE_MISSING;
    case CH_NVS_OK:
        if (len != 1u || value > CH_SEL_MAX) {
            return CH_RESTORE_GARBAGE;
        }
        if (out_sel != NULL) {
            *out_sel = value;
        }
        return CH_RESTORE_OK;
    case CH_NVS_TYPE_MISMATCH:
    case CH_NVS_LEN_MISMATCH:
        return CH_RESTORE_GARBAGE;
    case CH_NVS_READ_ERROR:
    default:
        return CH_RESTORE_READ_ERROR;
    }
}

void ch_init(ch_ctx_t *c, const ch_io_t *io)
{
    memset(c, 0, sizeof(*c));
    if (io != NULL) {
        c->io = *io;
    }
    c->state = CH_ST_HOME_GRID;
    c->power = CH_PWR_ON;
    c->avail = CH_AVAIL_ALL;
}

void ch_set_available(ch_ctx_t *c, uint8_t avail_mask)
{
    c->avail = (uint8_t)(avail_mask & CH_AVAIL_ALL);
}

void ch_boot(ch_ctx_t *c, ch_restore_t reason, uint8_t value, uint32_t now_ms,
             ch_out_t *out)
{
    memset(out, 0, sizeof(*out));
    uint8_t sel = 0;
    if (reason == CH_RESTORE_OK && value <= CH_SEL_MAX) {
        sel = value;
    }
    c->sel = sel;
    c->entered = 0;
    c->state = CH_ST_HOME_GRID;
    c->wf_was_suppressed = false;
    c->power = CH_PWR_ON;
    c->idle_ms = 0;
    c->happy = false;
    c->happy_left_ms = 0;
    c->last_tick_ms = now_ms;
    c->ticked = true;

    ch_log(c, "ui: restored sel=%u (reason=%s)", (unsigned)sel,
           restore_name(reason));
    grid_render_req(out, sel, c->avail, true, false, false);  /* boot: measured */
    power_req(out, CH_PWR_ON);
}

/* OFF wake (any state, AC-11): any key only wakes to HOME_GRID, sel is kept
 * (no NVS re-read) and the wake key is consumed. */
static void wake_from_off(ch_ctx_t *c, ch_event_t ev, ch_out_t *out)
{
    key_line(c, ev);
    c->power = CH_PWR_ON;
    power_req(out, CH_PWR_ON);
    if (c->state == CH_ST_CARD_WIFISET && c->wf != NULL) {
        /* WIFISET-V1 §6: OFF wake tears the card down like the leave path */
        wf_leave(c->wf);
    }
    c->state = CH_ST_HOME_GRID;
    c->entered = 0;
    c->happy = false;
    c->happy_left_ms = 0;
    c->idle_ms = 0;
    ch_log(c, "ui: wake sel=%u", (unsigned)c->sel);
    grid_render_req(out, c->sel, c->avail, false, false, false); /* not measured */
}

static void handle_home_key(ch_ctx_t *c, ch_event_t ev, ch_out_t *out,
                            uint32_t now_ms)
{
    key_line(c, ev);
    if (ev == CH_EV_UP || ev == CH_EV_DOWN) {
        /* AC-03: linear wrap 0->1->2->0 (DOWN) / reverse (UP); the blank
         * fourth cell is never a sel value.  Instant (D3=A), no NVS write,
         * no radio, no card logic (AC-08/AC-15). */
        uint8_t from = c->sel;
        uint8_t to = (ev == CH_EV_DOWN)
                         ? (uint8_t)((from + 1u) % CH_CARD_N)
                         : (uint8_t)((from + CH_CARD_N - 1u) % CH_CARD_N);
        ch_log(c, "ui: select from=%u to=%u", (unsigned)from, (unsigned)to);
        c->sel = to;
        grid_render_req(out, to, c->avail, true, true, true);
        return;
    }
    if (ev == CH_EV_OK) {
        if (!is_available(c, c->sel)) {
            /* AC-05: preparing card - stay in HOME_GRID, no NVS write */
            ch_log(c, "ui: home blocked sel=%u", (unsigned)c->sel);
            return;
        }
        /* AC-04 / AC-08 (D2=B): entering is the only last_card write */
        ch_log(c, "ui: open card=%s sel=%u", card_name(c->sel),
               (unsigned)c->sel);
        c->entered = 1;
        if (c->io.save_last_card != NULL) {
            (void)c->io.save_last_card(c->io.nvs_user, c->sel);
        }
        if (c->sel == 3u) {
            /* WIFISET-V1: OK on WiFi Setting opens CARD_WIFISET (WF_AP when
             * NVS wifi has no creds, WF_DONE otherwise). */
            c->state = CH_ST_CARD_WIFISET;
            out->wifi_enter = true;
            if (c->wf != NULL) {
                wf_enter(c->wf, now_ms);
            }
            return;
        }
        if (c->sel == 2u) {
            c->state = CH_ST_CARD_POKEMCP;
            out->render.kind = CH_RENDER_POKEMCP_CARD;
        } else if (c->sel == 1u) {
            c->state = CH_ST_CARD_CLOCK;
            out->render.kind = CH_RENDER_CLOCK_CARD;
        } else {
            c->state = CH_ST_CARD_FACE;
            out->render.kind = CH_RENDER_FACE_CARD;
        }
        return;
    }
    ch_log(c, "ui: long_ok in home noop");     /* AC-06 */
}

/* AC-06: LONG_OK in any CARD_* returns to HOME_GRID with sel unchanged and
 * repaints the full home frame (measured: `perf: frame kind=home`). */
static void back_to_home(ch_ctx_t *c, const char *from, ch_out_t *out)
{
    c->state = CH_ST_HOME_GRID;
    c->entered = 0;
    c->happy = false;
    c->happy_left_ms = 0;
    ch_log(c, "ui: back from=%s sel=%u", from, (unsigned)c->sel);
    grid_render_req(out, c->sel, c->avail, true, false, false);
}

static void handle_card_face_key(ch_ctx_t *c, ch_event_t ev, ch_out_t *out)
{
    key_line(c, ev);
    if (ev == CH_EV_LONG_OK) {
        back_to_home(c, "face", out);
        return;
    }
    c->happy = true;
    c->happy_left_ms = CH_T_HAPPY_MS;
    ch_log(c, "face: happy");
    out->render.kind = CH_RENDER_FACE_CARD;
}

/* AC-16(g): CARD_CLOCK UP/DOWN/OK short presses are no-ops that print no
 * ui:/clk: line at all (no `ui: card disabled key=` line either); LONG_OK
 * returns to HOME_GRID with sel unchanged (AC-08). */
static void handle_card_clock_key(ch_ctx_t *c, ch_event_t ev, ch_out_t *out)
{
    if (ev == CH_EV_LONG_OK) {
        key_line(c, ev);
        back_to_home(c, "clock", out);
    }
}

static void handle_card_pokemcp_key(ch_ctx_t *c, ch_event_t ev, ch_out_t *out)
{
    key_line(c, ev);
    if (ev == CH_EV_LONG_OK) {
        back_to_home(c, "pokemcp", out);
        return;
    }
    ch_log(c, "ui: card disabled key=%s", ch_event_name(ev));
}

/* WiFi Setting card keys (WIFISET-V1 §4.6): only OK / LONG_OK act; UP and
 * DOWN are `wf: key ignored` no-ops (no card switching while provisioning). */
static void handle_card_wifi_key(ch_ctx_t *c, ch_event_t ev, ch_out_t *out,
                                 uint32_t now_ms)
{
    key_line(c, ev);
    if (ev == CH_EV_LONG_OK) {
        if (c->wf != NULL) {
            wf_leave(c->wf);
        }
        back_to_home(c, "wifi", out);
        return;
    }
    if (c->wf == NULL) {
        return;
    }
    wf_key_t k = (ev == CH_EV_OK) ? WF_KEY_OK
               : (ev == CH_EV_UP) ? WF_KEY_UP : WF_KEY_DOWN;
    (void)wf_key(c->wf, k, now_ms);
    /* the scene change is painted from the wf dirty flag in main.c */
}

void ch_tick(ch_ctx_t *c, const ch_event_t *evs, uint8_t n, uint32_t now_ms,
             ch_out_t *out)
{
    memset(out, 0, sizeof(*out));

    uint32_t dt = c->ticked ? (now_ms - c->last_tick_ms) : 0u;
    c->ticked = true;
    c->last_tick_ms = now_ms;

    if (c->power != CH_PWR_OFF) {
        c->idle_ms += dt;
    }
    if (c->happy) {
        c->happy_left_ms = (c->happy_left_ms > dt) ? (c->happy_left_ms - dt) : 0u;
    }

    for (uint8_t i = 0; i < n; i++) {
        ch_event_t ev = evs[i];

        if (c->power == CH_PWR_OFF) {
            wake_from_off(c, ev, out);
            continue;
        }
        if (c->power == CH_PWR_DIM) {
            /* DIM key: restore the light first */
            c->power = CH_PWR_ON;
            power_req(out, CH_PWR_ON);
            if (c->state == CH_ST_HOME_GRID) {
                /* AC-11: HOME_GRID dim wake only restores the light; the
                 * key is consumed (no select / open / back replay) and the
                 * frame stays the same pixels (no repaint). */
                key_line(c, ev);
                c->idle_ms = 0;
                ch_log(c, "ui: wake sel=%u", (unsigned)c->sel);
                continue;
            }
            /* CARD_*: RAK-1 AC-17 - the key is applied normally below */
        }
        c->idle_ms = 0;

        switch (c->state) {
        case CH_ST_HOME_GRID:
            handle_home_key(c, ev, out, now_ms);
            break;
        case CH_ST_CARD_FACE:
            handle_card_face_key(c, ev, out);
            break;
        case CH_ST_CARD_CLOCK:
            handle_card_clock_key(c, ev, out);
            break;
        case CH_ST_CARD_POKEMCP:
            handle_card_pokemcp_key(c, ev, out);
            break;
        case CH_ST_CARD_WIFISET:
            handle_card_wifi_key(c, ev, out, now_ms);
            break;
        }
    }

    /* WIFISET-V1: WF_* timers (300 s AP window, 20 s STA guard, 10 s OK
     * countdown) run on the same 50 ms grid. */
    if (c->state == CH_ST_CARD_WIFISET && c->wf != NULL &&
        c->power != CH_PWR_OFF) {
        (void)wf_tick(c->wf, now_ms);
    }

    /* HAPPY expiry -> back to the idle first frame (no log, AC-11) */
    if (c->happy && c->happy_left_ms == 0u) {
        c->happy = false;
        if (c->state == CH_ST_CARD_FACE) {
            out->render.kind = CH_RENDER_FACE_CARD;
        }
    }

    /* WIFISET-V1 §6 / AC-17: no DIM and no OFF while the AP is open
     * (WF_AP / WF_WAIT / WF_JOIN).  When the suppression ends (AP closed)
     * the idle timer restarts, so DIM comes 30 s after the AP is off. */
    bool wf_suppressed = (c->state == CH_ST_CARD_WIFISET) &&
                         wf_power_suppressed(c->wf);
    if (wf_suppressed) {
        c->wf_was_suppressed = true;
        return;                         /* skip the idle power layer */
    }
    if (c->wf_was_suppressed) {
        c->wf_was_suppressed = false;
        c->idle_ms = 0;
    }

    /* idle power layer (AC-17: 30 s DIM / 60 s OFF, global) */
    if (c->power == CH_PWR_ON && c->idle_ms >= CH_T_OFF_MS) {
        c->power = CH_PWR_OFF;
        ch_log(c, "ui: power=off (idle_ms=%u)", (unsigned)c->idle_ms);
        power_req(out, CH_PWR_OFF);
    } else if (c->power == CH_PWR_ON && c->idle_ms >= CH_T_DIM_MS) {
        c->power = CH_PWR_DIM;
        ch_log(c, "ui: power=dim (idle_ms=%u)", (unsigned)c->idle_ms);
        power_req(out, CH_PWR_DIM);
    } else if (c->power == CH_PWR_DIM && c->idle_ms >= CH_T_OFF_MS) {
        c->power = CH_PWR_OFF;
        ch_log(c, "ui: power=off (idle_ms=%u)", (unsigned)c->idle_ms);
        power_req(out, CH_PWR_OFF);
    }
}
