/* test_clk_seam.c - L0 host test for the RAK-15 debug seam parser and its
 * integration with the clock state machine (SPEC v0.14 §5.3, AC-14).
 *
 * Feeds console lines through clk_seam_handle_line() with fake gate / clock
 * / log / apply hooks and checks:
 *   - ack format: `clk-seam: <cmd> rc=0` / `clk-seam: <cmd> rc=1 why=<r>`,
 *     exactly one line per command, argument never echoed
 *   - badarg for every malformed argument (overflow, extra tokens, ranges)
 *   - common gate: notclock / dim / off (zero effect on the clock)
 *   - clk# epoch matrix integration:
 *       nosrc/giveup -> rc=1 why=...; VALID >= -> sync ok (no start);
 *       SYNCING in-flight: ack -> abort (RADIO_STOP apply) -> then the
 *       ending/start lines in that exact order; VALID + < -> S12 single
 *       injection with tries untouched
 *   - clk# batt <v|none|auto>, shift, flipcap 0/1, shot -> rc=0 + effect
 *   - non-clk# lines and unknown commands are ignored silently
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "clk_seam.h"
#include "clk_sm.h"

static int s_fails;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        s_fails++;
    }
}

#define MAX_LINES 48
static char s_lines[MAX_LINES][160];
static int s_nlines;
static char s_events[MAX_LINES][64];
static int s_nevents;
static int s_gate = 0;
static uint32_t s_now = 1000;
static clk_ctx_t C;

static void cap_log(void *user, const char *line)
{
    (void)user;
    if (s_nlines < MAX_LINES) {
        snprintf(s_lines[s_nlines], sizeof(s_lines[0]), "%s", line);
        s_nlines++;
    }
}

static void cap_apply(void *user, const clk_out_t *out)
{
    (void)user;
    char buf[64];
    snprintf(buf, sizeof(buf), "act=%u ren=%u%s%s", (unsigned)out->act,
             (unsigned)out->ren, out->shot ? " shot" : "",
             out->radio_off_reason != NULL ? " off" : "");
    if (s_nevents < MAX_LINES) {
        snprintf(s_events[s_nevents], sizeof(s_events[0]), "%s", buf);
        s_nevents++;
    }
}

static int gate_cb(void *user)
{
    (void)user;
    return s_gate;
}

static uint32_t now_cb(void *user)
{
    (void)user;
    return s_now;
}

static void reset(void)
{
    s_nlines = 0;
    s_nevents = 0;
    s_gate = 0;
    s_now = 1000;
    clk_sm_init(&C, cap_log, NULL);
    clk_seam_io_t io = {
        .clk = &C,
        .user = NULL,
        .gate = gate_cb,
        .now_ms = now_cb,
        .log = cap_log,
        .apply = cap_apply,
    };
    clk_seam_bind(&io);
}

static void enter_valid(uint32_t epoch, uint32_t at)
{
    clk_out_t o;
    memset(&o, 0, sizeof(o));
    s_now = at;
    clk_sm_enter(&C, at, true);
    clk_sm_batt_enter(&C, at, 70);
    clk_sm_painted_enter(&C, at, 5, &o);
    clk_events_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.got_time = true;
    ev.tv_sec = epoch;
    ev.tv_usec = 0;
    ev.mono_at_us = (int64_t)at * 1000;
    s_nlines = 0;
    s_nevents = 0;
    clk_sm_tick(&C, at, &ev, &o);
    clk_sm_painted_sync(&C, 5, &o);
    clk_sm_radio_off_done(&C, 0);
    s_nlines = 0;
    s_nevents = 0;
}

static void enter_syncing(uint32_t at)
{
    clk_out_t o;
    memset(&o, 0, sizeof(o));
    s_now = at;
    clk_sm_enter(&C, at, true);
    clk_sm_batt_enter(&C, at, 70);
    clk_sm_painted_enter(&C, at, 5, &o);
    s_nlines = 0;
    s_nevents = 0;
}

static void test_badarg(void)
{
    static const char *const bad[] = {
        "clk# epoch",            "clk# epoch abc",
        "clk# epoch -5",         "clk# epoch 123 456",
        "clk# epoch 99999999999",/* > 2^32-1 */
        "clk# batt",             "clk# batt 101",
        "clk# batt -1",          "clk# batt x",       "clk# batt 5 6",
        "clk# batt 1.5",
        "clk# shift",            "clk# shift 0",
        "clk# shift -3",         "clk# shift 99999999999",
        "clk# shift 2147483648",
        "clk# flipcap",          "clk# flipcap 2",
        "clk# flipcap x",        "clk# flipcap 1 1",
        "clk# shot now",         "clk# shot 1",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        reset();
        enter_valid(1798441440u, 1000);
        clk_seam_handle_line(bad[i]);
        if (s_nlines != 1 || strstr(s_lines[0], " rc=1 why=badarg") == NULL) {
            printf("  line=[%s] -> n=%d [%s]\n", bad[i], s_nlines,
                   s_nlines ? s_lines[0] : "");
            expect(0, "badarg ack");
        }
        /* never echoes the argument */
        if (s_nlines > 0 && strstr(s_lines[0], "abc") != NULL) {
            expect(0, "ack must not echo the argument");
        }
        expect(s_nevents == 0, "badarg has zero effect");
    }
}

static void test_unknown_ignored(void)
{
    reset();
    enter_valid(1798441440u, 1000);
    clk_seam_handle_line("hello world");
    clk_seam_handle_line("");
    clk_seam_handle_line("clk#");
    clk_seam_handle_line("clk# bogus 1");
    clk_seam_handle_line("mochi: clk# shot");
    expect(s_nlines == 0 && s_nevents == 0, "non-seam lines ignored");
}

static void test_gate(void)
{
    static const struct { int gate; const char *why; } g[] = {
        { 1, "notclock" }, { 2, "dim" }, { 3, "off" },
    };
    for (size_t i = 0; i < 3; i++) {
        reset();
        enter_valid(1798441440u, 1000);
        s_gate = g[i].gate;
        static const char *const cmds[] = {
            "clk# epoch 1798441440", "clk# batt 50", "clk# shift 5",
            "clk# flipcap 1", "clk# shot",
        };
        static const char *const names[] = {
            "epoch", "batt", "shift", "flipcap", "shot",
        };
        for (int k = 0; k < 5; k++) {
            s_nlines = 0;
            s_nevents = 0;
            clk_seam_handle_line(cmds[k]);
            char want[96];
            snprintf(want, sizeof(want), "clk-seam: %s rc=1 why=%s", names[k],
                     g[i].why);
            if (s_nlines != 1 || strcmp(s_lines[0], want) != 0) {
                printf("  cmd=[%s] gate=%d -> [%s]\n", cmds[k], g[i].gate,
                       s_nlines ? s_lines[0] : "");
                expect(0, "gate ack");
            }
            expect(s_nevents == 0, "rejected command has zero effect");
        }
        /* nothing in the clock state changed: no clk: lines at all */
        int clk_lines = 0;
        for (int k = 0; k < s_nlines; k++) {
            if (strncmp(s_lines[k], "clk: ", 5) == 0) {
                clk_lines++;
            }
        }
        expect(clk_lines == 0, "gate rejects emit no clk: line");
    }
}

static void test_epoch_acks(void)
{
    /* nosrc */
    reset();
    s_now = 1000;
    clk_sm_enter(&C, 1000, false);
    clk_sm_batt_enter(&C, 1000, 70);
    clk_out_t o0;
    memset(&o0, 0, sizeof(o0));
    clk_sm_painted_enter(&C, 1000, 5, &o0);
    s_nlines = 0;
    clk_seam_handle_line("clk# epoch 1798441440");
    expect(s_nlines == 1 &&
           strcmp(s_lines[0], "clk-seam: epoch rc=1 why=nosrc") == 0,
           "epoch nosrc ack");
    expect(s_nevents == 0 && C.state == CLK_ST_NONE, "nosrc: no effect");

    /* giveup */
    reset();
    enter_syncing(1000);
    C.tries = 2;
    clk_out_t o;
    memset(&o, 0, sizeof(o));
    clk_sm_seam_epoch_apply(&C, 2000, 1000u, &o);    /* S13b -> giveup */
    clk_sm_radio_off_done(&C, 0);
    s_nlines = 0;
    s_nevents = 0;
    clk_seam_handle_line("clk# epoch 1798441440");
    expect(s_nlines == 1 &&
           strcmp(s_lines[0], "clk-seam: epoch rc=1 why=giveup") == 0,
           "epoch giveup ack");
    expect(s_nevents == 0, "giveup: no effect");
}

static void test_epoch_valid_and_matrix(void)
{
    /* VALID + >= threshold: ack then sync ok (no start, no radio off) */
    reset();
    enter_valid(1798441440u, 1000);
    s_now = 5000;
    clk_seam_handle_line("clk# epoch 1798445040");
    expect(s_nlines >= 2 &&
           strcmp(s_lines[0], "clk-seam: epoch rc=0") == 0,
           "epoch rc=0 ack first");
    expect(strcmp(s_lines[1],
                  "clk: sync ok epoch=1798445040 mono_ms=5000") == 0,
           "epoch VALID >=: sync ok line");
    int starts = 0;
    for (int i = 0; i < s_nlines; i++) {
        if (strcmp(s_lines[i], "clk: sync start") == 0) {
            starts++;
        }
    }
    expect(starts == 0, "epoch VALID >=: no sync start");
    expect(s_nevents == 1 && strstr(s_events[0], "ren=1") != NULL,
           "epoch VALID >=: band repaint only");

    /* VALID + < threshold: S12 start + fail badtime, monostate */
    reset();
    enter_valid(1798441440u, 1000);
    C.tries = 1;
    s_now = 6000;
    clk_seam_handle_line("clk# epoch 1000");
    expect(s_nlines == 3, "S12: ack + start + fail");
    expect(strcmp(s_lines[0], "clk-seam: epoch rc=0") == 0, "S12 ack");
    expect(strcmp(s_lines[1], "clk: sync start") == 0, "S12 start");
    expect(strcmp(s_lines[2], "clk: sync fail reason=badtime ms=0") == 0,
           "S12 fail badtime ms=0");
    expect(C.state == CLK_ST_VALID && C.tries == 1, "S12: state/tries kept");
    expect(s_nevents == 1 && strcmp(s_events[0], "act=0 ren=0") == 0,
           "S12: no actions");

    /* SYNCING in-flight + >= : ack -> abort apply -> sync ok line */
    reset();
    enter_syncing(1000);
    s_now = 4000;
    clk_seam_handle_line("clk# epoch 1798441440");
    expect(s_nlines == 2, "S11 in-flight: ack + sync ok");
    expect(strcmp(s_lines[0], "clk-seam: epoch rc=0") == 0, "S11 ack");
    expect(strcmp(s_lines[1],
                  "clk: sync ok epoch=1798441440 mono_ms=4000") == 0,
           "S11 in-flight: sync ok");
    expect(s_nevents == 2 && strcmp(s_events[0], "act=2 ren=0") == 0,
           "S11 in-flight: abort applied first (RADIO_STOP)");
    expect(strstr(s_events[1], "ren=1") != NULL, "S11: band repaint second");
    expect(C.state == CLK_ST_VALID, "S11 in-flight: VALID");

    /* SYNCING in-flight + < : ack -> abort -> start -> fail */
    reset();
    enter_syncing(1000);
    s_now = 4000;
    clk_seam_handle_line("clk# epoch 1000");
    expect(s_nlines == 3, "S13 in-flight: ack + start + fail");
    expect(strcmp(s_lines[0], "clk-seam: epoch rc=0") == 0, "S13 ack");
    expect(strcmp(s_lines[1], "clk: sync start") == 0, "S13 start after abort");
    expect(strcmp(s_lines[2], "clk: sync fail reason=badtime ms=0") == 0,
           "S13 fail badtime");
    expect(s_nevents == 2 && strcmp(s_events[0], "act=2 ren=0") == 0 &&
           strcmp(s_events[1], "act=0 ren=0") == 0,
           "S13: abort applied between ack and start");
    expect(C.phase == CLK_PH_RETRY && C.tries == 1, "S13a: retry wait");
}

static void test_other_commands(void)
{
    /* batt <v> / none / auto */
    reset();
    enter_valid(1798441440u, 1000);
    clk_seam_handle_line("clk# batt 55");
    expect(s_nlines == 1 && strcmp(s_lines[0], "clk-seam: batt rc=0") == 0,
           "batt 55 ack");
    expect(C.batt_disp == 55 && C.batt_latch, "batt 55 latched");
    expect(s_nevents == 1 && strstr(s_events[0], "ren=8") != NULL,
           "batt: batt redraw (REN_BATT)");
    s_nlines = 0;
    clk_seam_handle_line("clk# batt none");
    expect(C.batt_disp == -1 && C.batt_latch, "batt none latched");
    s_nlines = 0;
    s_nevents = 0;
    clk_seam_handle_line("clk# batt auto");
    expect(s_nlines == 1 && strcmp(s_lines[0], "clk-seam: batt rc=0") == 0,
           "batt auto ack");
    expect(!C.batt_latch && C.batt_disp == 70, "batt auto: back to read 70");
    expect(s_nevents == 1 && strstr(s_events[0], "ren=8") != NULL,
           "batt auto: redraw once");

    /* shift */
    reset();
    enter_valid(1798441440u, 1000);
    s_now = 2000;
    uint32_t ep = C.epoch_s;
    clk_seam_handle_line("clk# shift 3600");
    expect(s_nlines == 1 && strcmp(s_lines[0], "clk-seam: shift rc=0") == 0,
           "shift ack");
    expect(C.epoch_s == ep + 3600, "shift moved epoch");
    expect(s_nevents == 1 && strstr(s_events[0], "ren=4") != NULL,
           "shift: band flip redraw (REN_FLIP)");
    /* shift in NONE is a no-op ack rc=0 */
    reset();
    s_now = 1000;
    clk_sm_enter(&C, 1000, false);
    clk_out_t o1;
    memset(&o1, 0, sizeof(o1));
    clk_sm_painted_enter(&C, 1000, 5, &o1);
    s_nlines = 0;
    s_nevents = 0;
    clk_seam_handle_line("clk# shift 86401");
    expect(s_nlines == 1 && strcmp(s_lines[0], "clk-seam: shift rc=0") == 0,
           "shift NONE: rc=0");
    expect(s_nevents == 1 && strcmp(s_events[0], "act=0 ren=0") == 0,
           "shift NONE: no-op");

    /* flipcap 1/0 */
    reset();
    enter_valid(1798441440u, 1000);
    clk_seam_handle_line("clk# flipcap 1");
    expect(s_nlines == 1 &&
           strcmp(s_lines[0], "clk-seam: flipcap rc=0") == 0,
           "flipcap 1 ack");
    expect(C.flipcap_armed, "flipcap 1 armed");
    s_nlines = 0;
    clk_seam_handle_line("clk# flipcap 0");
    expect(s_nlines == 1 &&
           strcmp(s_lines[0], "clk-seam: flipcap rc=0") == 0,
           "flipcap 0 ack");
    expect(!C.flipcap_armed, "flipcap 0 disarmed");

    /* shot */
    reset();
    enter_valid(1798441440u, 1000);
    s_now = 3000;
    clk_seam_handle_line("clk# shot");
    expect(s_nlines == 1 && strcmp(s_lines[0], "clk-seam: shot rc=0") == 0,
           "shot ack");
    expect(C.shot_used, "shot: scene flagged");
    expect(s_nevents == 1 && strstr(s_events[0], "shot") != NULL,
           "shot: apply with shot request");
    expect(C.state == CLK_ST_VALID, "shot: state unchanged");
}

int main(void)
{
    test_badarg();
    test_unknown_ignored();
    test_gate();
    test_epoch_acks();
    test_epoch_valid_and_matrix();
    test_other_commands();
    if (s_fails != 0) {
        printf("test_clk_seam: FAIL (%d)\n", s_fails);
        return 1;
    }
    printf("test_clk_seam: PASS\n");
    return 0;
}
