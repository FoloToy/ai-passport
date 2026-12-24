/* cardhome_sm.c - CARDHOME-V1 pure-logic UI state machine (SPEC v0.6).
 * See cardhome_sm.h for the contract summary. */
#include "cardhome_sm.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

const char *ch_state_name(ch_state_t st)
{
    switch (st) {
    case CH_ST_HOME_FACE:    return "HOME_FACE";
    case CH_ST_HOME_POKEMCP: return "HOME_POKEMCP";
    case CH_ST_HOME_ANIM:    return "HOME_ANIM";
    case CH_ST_CARD_FACE:    return "CARD_FACE";
    case CH_ST_CARD_POKEMCP: return "CARD_POKEMCP";
    default:                 return "?";
    }
}

const char *ch_event_name(ch_event_t ev)
{
    switch (ev) {
    case CH_EV_UP:      return "UP";
    case CH_EV_DOWN:    return "DOWN";
    case CH_EV_OK:      return "OK";
    case CH_EV_LONG_OK: return "LONG_OK";
    default:            return "?";
    }
}

static const char *restore_name(ch_restore_t r)
{
    switch (r) {
    case CH_RESTORE_OK:         return "ok";
    case CH_RESTORE_MISSING:    return "missing";
    case CH_RESTORE_GARBAGE:    return "garbage";
    case CH_RESTORE_READ_ERROR: return "read_error";
    default:                    return "read_error";
    }
}

static void ch_log(ch_ctx_t *c, const char *fmt, ...)
{
    if (c->io.log == NULL) {
        return;
    }
    char line[80];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    c->io.log(c->io.log_user, line);
}

static void key_line(ch_ctx_t *c, ch_event_t ev)
{
    ch_log(c, "ui: key=%s state=%s sel=%u entered=%u", ch_event_name(ev),
           ch_state_name(c->state), (unsigned)c->sel, (unsigned)c->entered);
}

static void render_home_req(ch_out_t *out, int from, int to, int e,
                            bool measure, bool partial)
{
    out->render.kind = CH_RENDER_HOME;
    out->render.from = from;
    out->render.to = to;
    out->render.e = e;
    out->render.measure = measure;     /* AC-19 gate, SPEC v0.6.3 §7.4 Q2 */
    out->render.partial = partial;     /* SPEC v1.1 §7.8 ④                */
    out->render.t_ms = 0;
}

/* `measure` is true only for the boot first frame and the commit terminal
 * frame (plus the animation frames in ch_tick); wake / back pass false.
 * `partial` is true only for the commit terminal frame here (the animation
 * frames set it in ch_tick); boot / back / wake stay full-frame. */
static void render_settled(ch_out_t *out, uint8_t sel, bool measure,
                           bool partial)
{
    render_home_req(out, sel, sel, (int)CH_T_ANIM_MS, measure, partial);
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
        if (len != 1u || value > 1u) {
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
    c->state = CH_ST_HOME_FACE;
    c->power = CH_PWR_ON;
    c->saved_sel = -1;
}

void ch_boot(ch_ctx_t *c, ch_restore_t reason, uint8_t value, uint32_t now_ms,
             ch_out_t *out)
{
    memset(out, 0, sizeof(*out));
    uint8_t sel = 0;
    if (reason == CH_RESTORE_OK && value <= 1u) {
        sel = value;
        c->saved_sel = (int8_t)value;
    } else {
        sel = 0;
        c->saved_sel = -1;          /* unknown -> first commit may write */
    }
    c->sel = sel;
    c->entered = 0;
    c->state = sel ? CH_ST_HOME_POKEMCP : CH_ST_HOME_FACE;
    c->power = CH_PWR_ON;
    c->idle_ms = 0;
    c->happy = false;
    c->happy_left_ms = 0;
    c->anim_from = 0;
    c->anim_to = 0;
    c->anim_elapsed_ms = 0;
    c->anim_start_ms = now_ms;
    c->anim_frames = 0;
    c->anim_q_n = 0;
    c->last_tick_ms = now_ms;
    c->ticked = true;

    ch_log(c, "ui: restored sel=%u (reason=%s)", (unsigned)sel,
           restore_name(reason));
    render_settled(out, sel, true, false);   /* boot first frame: measured */
    power_req(out, CH_PWR_ON);
}

/* OFF wake: any key only wakes to HOME_<sel>; the wake key is consumed. */
static void wake_from_off(ch_ctx_t *c, ch_event_t ev, ch_out_t *out)
{
    key_line(c, ev);
    c->power = CH_PWR_ON;
    power_req(out, CH_PWR_ON);
    c->state = c->sel ? CH_ST_HOME_POKEMCP : CH_ST_HOME_FACE;
    c->entered = 0;
    c->happy = false;
    c->happy_left_ms = 0;
    c->anim_frames = 0;
    c->anim_q_n = 0;
    c->anim_elapsed_ms = 0;
    c->idle_ms = 0;
    ch_log(c, "ui: wake sel=%u", (unsigned)c->sel);
    render_settled(out, c->sel, false, false);  /* wake repaint: not measured */
}

static void handle_home_key(ch_ctx_t *c, ch_event_t ev, ch_out_t *out,
                            uint32_t now_ms)
{
    key_line(c, ev);
    if (ev == CH_EV_UP || ev == CH_EV_DOWN) {
        uint8_t from = c->sel;
        uint8_t to = (uint8_t)(1u - c->sel);
        ch_log(c, "ui: select from=%u to=%u", (unsigned)from, (unsigned)to);
        c->state = CH_ST_HOME_ANIM;
        c->anim_from = from;
        c->anim_to = to;
        c->anim_elapsed_ms = 0;
        c->anim_start_ms = now_ms;       /* t= origin (AC-04) */
        c->anim_frames = 0;
        c->anim_q_n = 0;
    } else if (ev == CH_EV_OK) {
        c->state = c->sel ? CH_ST_CARD_POKEMCP : CH_ST_CARD_FACE;
        c->entered = 1;
        ch_log(c, "ui: open card=%s sel=%u", c->sel ? "pokemcp" : "face",
               (unsigned)c->sel);
        out->render.kind = c->sel ? CH_RENDER_POKEMCP_CARD : CH_RENDER_FACE_CARD;
    } else {
        ch_log(c, "ui: long_ok in home noop");
    }
}

static void handle_card_face_key(ch_ctx_t *c, ch_event_t ev, ch_out_t *out)
{
    key_line(c, ev);
    if (ev == CH_EV_LONG_OK) {
        c->state = CH_ST_HOME_FACE;
        c->entered = 0;
        c->happy = false;
        c->happy_left_ms = 0;
        ch_log(c, "ui: back from=face sel=0");
        render_settled(out, 0, false, false);   /* back repaint: not measured */
    } else {
        c->happy = true;
        c->happy_left_ms = CH_T_HAPPY_MS;
        ch_log(c, "face: happy");
        out->render.kind = CH_RENDER_FACE_CARD;
    }
}

static void handle_card_pokemcp_key(ch_ctx_t *c, ch_event_t ev, ch_out_t *out)
{
    key_line(c, ev);
    if (ev == CH_EV_LONG_OK) {
        c->state = CH_ST_HOME_POKEMCP;
        c->entered = 0;
        ch_log(c, "ui: back from=pokemcp sel=1");
        render_settled(out, 1, false, false);   /* back repaint: not measured */
    } else {
        ch_log(c, "ui: card disabled key=%s", ch_event_name(ev));
    }
}

/* Commit tick (AC-09): drain queued keys (FIFO, key + dropped pairs), then
 * flip sel, write NVS only when the value differs, log commit, paint the
 * settled target frame. */
static void anim_commit(ch_ctx_t *c, ch_out_t *out)
{
    for (uint8_t i = 0; i < c->anim_q_n; i++) {
        ch_log(c, "ui: key=%s state=HOME_ANIM sel=%u entered=0",
               ch_event_name(c->anim_q[i]), (unsigned)c->anim_from);
        ch_log(c, "ui: dropped key=%s (anim)", ch_event_name(c->anim_q[i]));
    }
    c->anim_q_n = 0;

    uint8_t to = c->anim_to;
    c->sel = to;
    c->state = to ? CH_ST_HOME_POKEMCP : CH_ST_HOME_FACE;
    c->entered = 0;

    const char *save = "same";
    if (c->saved_sel != (int8_t)to) {
        bool ok = (c->io.save_last_card != NULL) &&
                  c->io.save_last_card(c->io.nvs_user, to);
        if (ok) {
            c->saved_sel = (int8_t)to;
            save = "ok";
        } else {
            save = "failed";        /* saved_sel stays: next commit retries */
        }
    }
    ch_log(c, "ui: commit sel=%u save=%s dur_ms=%u", (unsigned)to, save,
           (unsigned)c->anim_elapsed_ms);
    render_settled(out, to, true, true);     /* commit terminal: measured + partial */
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
    if (c->state == CH_ST_HOME_ANIM) {
        c->anim_elapsed_ms += dt;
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
            /* DIM key: restore light first, then apply the key normally */
            c->power = CH_PWR_ON;
            power_req(out, CH_PWR_ON);
        }
        c->idle_ms = 0;

        switch (c->state) {
        case CH_ST_HOME_FACE:
        case CH_ST_HOME_POKEMCP:
            handle_home_key(c, ev, out, now_ms);
            break;
        case CH_ST_HOME_ANIM:
            /* window: queue silently; drained on the commit tick */
            if (c->anim_q_n < CH_ANIM_Q_MAX) {
                c->anim_q[c->anim_q_n++] = ev;
            } else {
                ch_log(c, "ui: dropped key=%s (queue)", ch_event_name(ev));
            }
            break;
        case CH_ST_CARD_FACE:
            handle_card_face_key(c, ev, out);
            break;
        case CH_ST_CARD_POKEMCP:
            handle_card_pokemcp_key(c, ev, out);
            break;
        }
    }

    if (c->state == CH_ST_HOME_ANIM) {
        if (c->anim_elapsed_ms >= CH_T_ANIM_MS &&
            c->anim_frames >= CH_ANIM_FRAMES) {
            anim_commit(c, out);
        } else if (c->anim_frames < CH_ANIM_FRAMES) {
            c->anim_frames++;
            render_home_req(out, c->anim_from, c->anim_to,
                            CH_ANIM_E_STEP * (int)c->anim_frames, true, true);
            out->render.t_ms = now_ms - c->anim_start_ms;
        }
        return;                     /* no power timeouts inside the window */
    }

    /* HAPPY expiry -> back to the idle first frame (no log, AC-11) */
    if (c->happy && c->happy_left_ms == 0u) {
        c->happy = false;
        if (c->state == CH_ST_CARD_FACE) {
            out->render.kind = CH_RENDER_FACE_CARD;
        }
    }

    /* idle power layer (AC-17) */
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
