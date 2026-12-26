/* test_cardhome_sm.c - L0 host test for the CARDHOME-V1 state machine
 * (SPEC v0.6 §7.1/§7.2/§7.4, AC-01..AC-17). Pure logic: fake clock, fake
 * log sink, fake last_card NVS port. No ESP-IDF, no renderer. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cardhome_sm.h"

#define T 50u                    /* loop tick P (SPEC v1.1 §7.3) */
#define MAX_LOGS 256
static char s_logs[MAX_LOGS][80];
static int s_nlogs;
static int s_saves;
static uint8_t s_save_val;
static bool s_save_ok = true;
static int s_fails;

static void t_log(void *user, const char *line)
{
    (void)user;
    if (s_nlogs < MAX_LOGS) {
        snprintf(s_logs[s_nlogs], sizeof(s_logs[0]), "%s", line);
        s_nlogs++;
    }
}

static bool t_save(void *user, uint8_t value)
{
    (void)user;
    s_saves++;
    s_save_val = value;
    return s_save_ok;
}

static void reset_io(void)
{
    s_nlogs = 0;
    s_saves = 0;
    s_save_val = 0;
    s_save_ok = true;
}

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        s_fails++;
    }
}

static void expect_log(int i, const char *want, const char *what)
{
    if (i >= s_nlogs || strcmp(s_logs[i], want) != 0) {
        printf("FAIL %s: log[%d]='%s' want '%s'\n", what, i,
               (i < s_nlogs) ? s_logs[i] : "<none>", want);
        s_fails++;
    }
}

static int find_log(const char *sub, int from)
{
    for (int i = from; i < s_nlogs; i++) {
        if (strstr(s_logs[i], sub) != NULL) {
            return i;
        }
    }
    return -1;
}

static int count_log(const char *sub)
{
    int n = 0;
    for (int i = 0; i < s_nlogs; i++) {
        if (strstr(s_logs[i], sub) != NULL) {
            n++;
        }
    }
    return n;
}

static ch_ctx_t s_ctx;
static ch_out_t s_out;

static void make_ctx(void)
{
    ch_io_t io = { t_log, NULL, t_save, NULL };
    reset_io();
    ch_init(&s_ctx, &io);
}

static void boot(ch_restore_t reason, uint8_t value, uint32_t now)
{
    ch_boot(&s_ctx, reason, value, now, &s_out);
}

static void tick(uint32_t now, const ch_event_t *evs, int n)
{
    ch_tick(&s_ctx, evs, (uint8_t)n, now, &s_out);
}

static void tick1(uint32_t now, ch_event_t ev)
{
    tick(now, &ev, 1);
}

/* run the animation from the current select tick to the commit tick
 * (3 intermediate frames then the commit tick: 4 ticks of 50 ms) */
static void run_anim(uint32_t *now)
{
    for (int i = 0; i < 10 && s_ctx.state == CH_ST_HOME_ANIM; i++) {
        *now += T;
        tick(*now, NULL, 0);
    }
}

static void test_classify(void)
{
    uint8_t sel = 9;
    expect(ch_classify_last_card(CH_NVS_OK, 1, 0, &sel) == CH_RESTORE_OK && sel == 0,
           "classify ok 0");
    expect(ch_classify_last_card(CH_NVS_OK, 1, 1, &sel) == CH_RESTORE_OK && sel == 1,
           "classify ok 1");
    expect(ch_classify_last_card(CH_NVS_NOT_FOUND, 0, 0, &sel) == CH_RESTORE_MISSING && sel == 0,
           "classify missing");
    expect(ch_classify_last_card(CH_NVS_OK, 1, 2, &sel) == CH_RESTORE_OK && sel == 2,
           "classify ok 2 (WiFi Setting)");
    expect(ch_classify_last_card(CH_NVS_OK, 1, 3, &sel) == CH_RESTORE_GARBAGE && sel == 0,
           "classify value 3 garbage");
    expect(ch_classify_last_card(CH_NVS_OK, 1, 0xFF, &sel) == CH_RESTORE_GARBAGE && sel == 0,
           "classify value 0xFF garbage");
    expect(ch_classify_last_card(CH_NVS_OK, 2, 0, &sel) == CH_RESTORE_GARBAGE,
           "classify len 2 garbage");
    expect(ch_classify_last_card(CH_NVS_OK, 0, 0, &sel) == CH_RESTORE_GARBAGE,
           "classify len 0 garbage");
    expect(ch_classify_last_card(CH_NVS_TYPE_MISMATCH, 1, 0, &sel) == CH_RESTORE_GARBAGE,
           "classify type mismatch garbage");
    expect(ch_classify_last_card(CH_NVS_LEN_MISMATCH, 1, 0, &sel) == CH_RESTORE_GARBAGE,
           "classify len mismatch garbage");
    expect(ch_classify_last_card(CH_NVS_READ_ERROR, 0, 0, &sel) == CH_RESTORE_READ_ERROR && sel == 0,
           "classify read error");
}

static void test_boot(void)
{
    /* AC-01: missing -> sel 0, HOME_FACE, settled render, no animation */
    make_ctx();
    boot(CH_RESTORE_MISSING, 0, 1000);
    expect_log(0, "ui: restored sel=0 (reason=missing)", "boot missing log");
    expect(s_ctx.state == CH_ST_HOME_FACE && s_ctx.sel == 0 && s_ctx.entered == 0,
           "boot missing state");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 0 &&
           s_out.render.to == 0 && s_out.render.e == 180, "boot missing render");
    expect(s_out.power_set && s_out.power == CH_PWR_ON, "boot power on");
    expect(s_ctx.saved_sel == -1, "boot missing saved unknown");

    /* AC-02: ok 1 -> HOME_POKEMCP */
    make_ctx();
    boot(CH_RESTORE_OK, 1, 1000);
    expect_log(0, "ui: restored sel=1 (reason=ok)", "boot ok log");
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.sel == 1, "boot ok state");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 1 &&
           s_out.render.to == 1 && s_out.render.e == 180, "boot ok render");
    expect(s_ctx.saved_sel == 1, "boot ok saved");

    /* AC-03: garbage / read_error -> sel 0, reason logged */
    make_ctx();
    boot(CH_RESTORE_GARBAGE, 0, 1000);
    expect_log(0, "ui: restored sel=0 (reason=garbage)", "boot garbage log");
    expect(s_ctx.state == CH_ST_HOME_FACE && s_ctx.saved_sel == -1, "boot garbage state");

    make_ctx();
    boot(CH_RESTORE_READ_ERROR, 0, 1000);
    expect_log(0, "ui: restored sel=0 (reason=read_error)", "boot read_error log");
    expect(s_ctx.state == CH_ST_HOME_FACE && s_ctx.saved_sel == -1, "boot read_error state");
}

static const char *home_name(int sel)
{
    return (sel == 0) ? "HOME_FACE" : (sel == 1) ? "HOME_POKEMCP" : "HOME_WIFISET";
}

static ch_state_t home_st(int sel)
{
    return (sel == 0) ? CH_ST_HOME_FACE
         : (sel == 1) ? CH_ST_HOME_POKEMCP : CH_ST_HOME_WIFISET;
}

static void test_select_matrix(void)
{
    /* WIFISET-V1 §4.1 / AC-1: 3 cards (0 Face, 1 PokeMCP, 2 WiFi Setting);
     * UP = previous (-1 mod 3), DOWN = next (+1 mod 3); both wrap. */
    const ch_event_t keys[2] = { CH_EV_UP, CH_EV_DOWN };
    for (int from = 0; from < 3; from++) {
        for (int k = 0; k < 2; k++) {
            int to = (keys[k] == CH_EV_DOWN) ? (from + 1) % 3 : (from + 2) % 3;
            make_ctx();
            boot(CH_RESTORE_OK, (uint8_t)from, 0);
            s_nlogs = 0;
            uint32_t now = T;
            tick1(now, keys[k]);
            char want_key[80], want_sel[80];
            snprintf(want_key, sizeof(want_key), "ui: key=%s state=%s sel=%d entered=0",
                     ch_event_name(keys[k]), home_name(from), from);
            snprintf(want_sel, sizeof(want_sel), "ui: select from=%d to=%d", from, to);
            expect_log(0, want_key, "select key line");
            expect_log(1, want_sel, "select line");
            expect(s_ctx.state == CH_ST_HOME_ANIM && s_ctx.sel == (uint8_t)from,
                   "select enters HOME_ANIM, sel unchanged until commit");
            expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == from &&
                   s_out.render.to == to && s_out.render.e == 45 &&
                   s_out.render.partial && s_out.render.t_ms == 0,
                   "select tick renders e=45 (partial, t=0)");
            run_anim(&now);
            expect(s_ctx.state == home_st(to), "commit lands on target state");
            expect(s_ctx.sel == (uint8_t)to, "commit flips sel");
            expect(count_log("ui: select") == 1, "exactly one select");
            expect(count_log("ui: commit") == 1, "exactly one commit");
            expect(s_saves == 1 && s_save_val == (uint8_t)to, "one NVS write");
            /* no further change without keys */
            for (int i = 0; i < 10; i++) {
                now += T;
                tick(now, NULL, 0);
            }
            expect(s_ctx.state == home_st(to) && s_ctx.sel == (uint8_t)to,
                   "stable without keys");
            expect(count_log("ui: commit") == 1, "no extra commit");
        }
    }
}

static void test_anim_frames(void)
{
    /* AC-04 / AC-05 (v0.6.1): three intermediate frames e=45/90/135 on the
     * 50 ms tick; commit on the first tick with elapsed >= 180 ms after all
     * three were drawn.  Tick count (SPEC v0.6.1 AC-05): select tick t=0
     * draws e=45, t=50 draws e=90, t=100 draws e=135, t=150 (elapsed
     * 150 < 180) does not commit, t=200 commits (nominal 200 ms).
     * Every animation frame and the commit terminal frame are `partial`
     * (band-compose, §7.8 ④); t= counts from the select tick. */
    static const int es[3] = { 45, 90, 135 };
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    s_nlogs = 0;
    uint32_t now = T;
    tick1(now, CH_EV_DOWN);
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.e == es[0] &&
           s_out.render.from == 0 && s_out.render.to == 1,
           "frame 1 e=45");
    expect(s_out.render.measure && s_out.render.partial && s_out.render.t_ms == 0,
           "frame 1 measured + partial + t=0");
    for (int i = 1; i < 3; i++) {
        now += T;
        tick(now, NULL, 0);
        expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.e == es[i],
               "frame e = 45 * n");
        expect(s_out.render.measure && s_out.render.partial &&
               s_out.render.t_ms == (uint32_t)(i * (int)T),
               "frame measured + partial + t = n * 50");
    }
    now += T;
    tick(now, NULL, 0);                      /* elapsed 150: no frame */
    expect(s_ctx.state == CH_ST_HOME_ANIM, "elapsed 150 still animating");
    expect(s_out.render.kind == CH_RENDER_NONE, "no fourth intermediate frame");
    now += T;
    tick(now, NULL, 0);                      /* elapsed 200: commit */
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.sel == 1, "commit at elapsed 200");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 1 &&
           s_out.render.to == 1 && s_out.render.e == 180, "commit renders settled frame");
    expect(s_out.render.measure && s_out.render.partial,
           "commit terminal frame measured + partial");
    expect(s_out.render.t_ms == 0, "settled frame carries no t");
    expect_log(0, "ui: key=DOWN state=HOME_FACE sel=0 entered=0", "anim key line");
    expect_log(1, "ui: select from=0 to=1", "anim select line");
    expect_log(2, "ui: commit sel=1 save=ok dur_ms=200", "anim commit line");
    expect(s_nlogs == 3, "no intermediate-frame logs");

    /* reverse direction: 1 -> 0, frames 45/90/135, commit sel=0 at 200 ms */
    make_ctx();
    boot(CH_RESTORE_OK, 1, 0);
    s_nlogs = 0;
    now = T;
    tick1(now, CH_EV_UP);
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 1 &&
           s_out.render.to == 0 && s_out.render.e == 45, "rev frame e=45");
    for (int i = 1; i < 3; i++) {
        now += T;
        tick(now, NULL, 0);
        expect(s_out.render.e == es[i] && s_out.render.from == 1 &&
               s_out.render.to == 0 && s_out.render.partial, "rev frame e=45*n");
    }
    now += T; tick(now, NULL, 0);            /* elapsed 150 */
    expect(s_out.render.kind == CH_RENDER_NONE, "rev elapsed 150 tick no frame");
    now += T; tick(now, NULL, 0);            /* elapsed 200: commit */
    expect(s_ctx.state == CH_ST_HOME_FACE && s_ctx.sel == 0, "rev commit");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 0 &&
           s_out.render.to == 0 && s_out.render.partial, "rev commit terminal partial");
    expect_log(1, "ui: select from=1 to=0", "rev select line");
    expect_log(2, "ui: commit sel=0 save=ok dur_ms=200", "rev commit line");
}

static void test_anim_dropped(void)
{
    /* AC-09: keys inside the window are queued and drained on the commit
     * tick (key + dropped pairs, FIFO) before the commit line. */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    s_nlogs = 0;
    uint32_t now = T;
    tick1(now, CH_EV_DOWN);                 /* select at t0 */
    expect_log(1, "ui: select from=0 to=1", "window select");
    now += T;                              /* t0+50: two keys in one tick */
    ch_event_t two[2] = { CH_EV_DOWN, CH_EV_UP };
    tick(now, two, 2);
    expect(s_nlogs == 2, "window key not logged on arrival");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.e == 90,
           "frame e=90 drawn while keys wait");
    now += T; tick1(now, CH_EV_OK);          /* t0+100 */
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.e == 135,
           "last frame e=135 drawn while keys wait");
    now += T; tick1(now, CH_EV_LONG_OK);     /* t0+150 */
    expect(s_nlogs == 2, "still silent before commit tick");
    expect(s_ctx.state == CH_ST_HOME_ANIM, "still animating at elapsed 150");
    expect(s_out.render.kind == CH_RENDER_NONE, "elapsed 150 tick no frame");
    now += T; tick(now, NULL, 0);            /* t0+200: commit tick */
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.sel == 1, "commit after drops");
    expect(s_nlogs == 2 + 4 * 2 + 1, "4 key+dropped pairs then commit");
    const char *evs[4] = { "DOWN", "UP", "OK", "LONG_OK" };
    for (int i = 0; i < 4; i++) {
        char want[80];
        snprintf(want, sizeof(want), "ui: key=%s state=HOME_ANIM sel=0 entered=0", evs[i]);
        expect_log(2 + i * 2, want, "drain key line");
        snprintf(want, sizeof(want), "ui: dropped key=%s (anim)", evs[i]);
        expect_log(3 + i * 2, want, "drain dropped line");
    }
    expect_log(10, "ui: commit sel=1 save=ok dur_ms=200", "commit after drain");
    expect(count_log("ui: open") == 0, "no open from dropped OK");
    expect(count_log("ui: select") == 1, "only one select");

    /* key arriving after the commit line is handled on the next tick */
    now += T;
    tick1(now, CH_EV_DOWN);
    expect_log(11, "ui: key=DOWN state=HOME_POKEMCP sel=1 entered=0", "post-commit key line");
    expect_log(12, "ui: select from=1 to=2", "post-commit select");
    expect(s_ctx.state == CH_ST_HOME_ANIM, "post-commit key starts new anim");

    /* queue overflow: 17 keys in one tick -> 16 pairs + one (queue) line */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    s_nlogs = 0;
    now = T;
    tick1(now, CH_EV_DOWN);
    ch_event_t many[17];
    for (int i = 0; i < 17; i++) { many[i] = CH_EV_UP; }
    tick(now, many, 17);
    expect(count_log("(queue)") == 1, "one queue drop line");
    run_anim(&now);
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.sel == 1, "overflow still commits");
    expect(count_log("(anim)") == 16, "16 drained pairs");
    expect(count_log("ui: commit") == 1, "one commit after overflow");
}

static void test_open_back(void)
{
    /* AC-10: OK opens the current card, no NVS write, sel unchanged */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    s_nlogs = 0;
    uint32_t now = T;
    tick1(now, CH_EV_OK);
    expect_log(0, "ui: key=OK state=HOME_FACE sel=0 entered=0", "open key line");
    expect_log(1, "ui: open card=face sel=0", "open face log");
    expect(s_ctx.state == CH_ST_CARD_FACE && s_ctx.entered == 1 && s_ctx.sel == 0,
           "open face state");
    expect(s_out.render.kind == CH_RENDER_FACE_CARD, "open face render");
    expect(s_saves == 0, "open does not write NVS");

    make_ctx();
    boot(CH_RESTORE_OK, 1, 0);
    s_nlogs = 0;
    tick1(T, CH_EV_OK);
    expect_log(1, "ui: open card=pokemcp sel=1", "open pokemcp log");
    expect(s_ctx.state == CH_ST_CARD_POKEMCP && s_ctx.entered == 1, "open pokemcp state");
    expect(s_out.render.kind == CH_RENDER_POKEMCP_CARD, "open pokemcp render");
    expect(s_saves == 0, "open pokemcp no NVS");

    /* AC-13: LONG_OK in a card page returns to HOME_<sel>, no animation */
    s_nlogs = 0;
    now = 2 * T;
    tick1(now, CH_EV_LONG_OK);
    expect_log(0, "ui: key=LONG_OK state=CARD_POKEMCP sel=1 entered=1", "back key line");
    expect_log(1, "ui: back from=pokemcp sel=1", "back pokemcp log");
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.entered == 0 && s_ctx.sel == 1,
           "back pokemcp state");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 1 &&
           s_out.render.to == 1 && s_out.render.e == 180, "back renders settled home");
    expect(s_saves == 0, "back does not write NVS");
    expect(count_log("face: happy") == 0, "no happy on pokemcp");

    /* AC-14: LONG_OK in home is a no-op */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    s_nlogs = 0;
    tick1(T, CH_EV_LONG_OK);
    expect_log(0, "ui: key=LONG_OK state=HOME_FACE sel=0 entered=0", "noop key line");
    expect_log(1, "ui: long_ok in home noop", "noop log");
    expect(s_ctx.state == CH_ST_HOME_FACE && s_ctx.sel == 0 && s_ctx.entered == 0,
           "noop state");
    expect(s_out.render.kind == CH_RENDER_NONE, "noop no render");
    expect(s_saves == 0, "noop no NVS");
}

static void test_happy(void)
{
    /* AC-11: any short key on CARD_FACE -> HAPPY 900 ms; restart on key;
     * expiry returns to the idle frame without a log; LONG_OK aborts. */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    uint32_t now = T;
    tick1(now, CH_EV_OK);                    /* open face */
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_DOWN);
    expect_log(0, "ui: key=DOWN state=CARD_FACE sel=0 entered=1", "happy key line");
    expect_log(1, "face: happy", "happy log");
    expect(s_ctx.happy && s_ctx.happy_left_ms == 900, "happy armed 900");
    expect(s_out.render.kind == CH_RENDER_FACE_CARD, "happy renders face frame");
    expect(s_ctx.state == CH_ST_CARD_FACE, "happy keeps CARD_FACE");

    /* 300 ms (6 ticks) later another short key restarts 900 ms */
    for (int i = 0; i < 6; i++) { now += T; tick(now, NULL, 0); }
    expect(s_ctx.happy && s_ctx.happy_left_ms == 900 - 6 * T, "happy countdown");
    tick1(now, CH_EV_OK);
    expect_log(2, "ui: key=OK state=CARD_FACE sel=0 entered=1", "happy restart key line");
    expect_log(3, "face: happy", "happy restart log");
    expect(s_ctx.happy && s_ctx.happy_left_ms == 900, "happy restarted to 900");

    /* 900 ms with no key -> idle frame, no log */
    int before = s_nlogs;
    for (int i = 0; i < 18; i++) { now += T; tick(now, NULL, 0); }
    expect(!s_ctx.happy && s_ctx.happy_left_ms == 0, "happy expired at 900 ms");
    expect(s_out.render.kind == CH_RENDER_FACE_CARD, "expiry renders idle frame");
    expect(s_nlogs == before, "expiry logs nothing");
    expect(s_ctx.state == CH_ST_CARD_FACE, "still CARD_FACE after expiry");

    /* happy in progress + LONG_OK -> back, happy aborted, no face: happy */
    tick1(now, CH_EV_UP);
    expect(s_ctx.happy, "happy again");
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_LONG_OK);
    expect_log(0, "ui: key=LONG_OK state=CARD_FACE sel=0 entered=1", "abort key line");
    expect_log(1, "ui: back from=face sel=0", "abort back line");
    expect(s_ctx.state == CH_ST_HOME_FACE && !s_ctx.happy && s_ctx.happy_left_ms == 0,
           "back aborts happy");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 0 &&
           s_out.render.to == 0, "back renders home");
    for (int i = 0; i < 30; i++) { now += T; tick(now, NULL, 0); }
    expect(count_log("face: happy") == 0, "no face: happy after back");
    expect(s_ctx.state == CH_ST_HOME_FACE, "stays home");
}

static void test_card_disabled(void)
{
    /* AC-12: PokeMCP page short keys are disabled, LONG_OK returns */
    make_ctx();
    boot(CH_RESTORE_OK, 1, 0);
    uint32_t now = T;
    tick1(now, CH_EV_OK);
    s_nlogs = 0;
    const ch_event_t keys[3] = { CH_EV_UP, CH_EV_DOWN, CH_EV_OK };
    for (int i = 0; i < 3; i++) {
        now += T;
        tick1(now, keys[i]);
        char want[80];
        snprintf(want, sizeof(want), "ui: card disabled key=%s", ch_event_name(keys[i]));
        expect_log(i * 2 + 1, want, "card disabled line");
        expect(s_ctx.state == CH_ST_CARD_POKEMCP && s_ctx.entered == 1, "disabled keeps state");
        expect(s_out.render.kind == CH_RENDER_NONE, "disabled no render");
    }
    expect(s_saves == 0, "disabled no NVS");
    now += T;
    tick1(now, CH_EV_LONG_OK);
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.entered == 0, "pokemcp back");
}

static void test_nvs(void)
{
    /* AC-16: write only on commit when the value differs */
    make_ctx();
    boot(CH_RESTORE_MISSING, 0, 0);          /* saved unknown */
    uint32_t now = T;
    tick1(now, CH_EV_DOWN);                  /* 0 -> 1 */
    run_anim(&now);
    expect(s_saves == 1 && s_save_val == 1, "first commit writes (unknown -> 1)");
    expect(find_log("ui: commit sel=1 save=ok dur_ms=200", 0) >= 0, "save=ok");

    /* back to 0: value differs -> write */
    now += T;
    tick1(now, CH_EV_UP);
    run_anim(&now);
    expect(s_saves == 2 && s_save_val == 0, "second commit writes 0");
    expect(find_log("ui: commit sel=0 save=ok", 0) >= 0, "save=ok 0");

    /* same value: missing -> sel 0, commit to 0 writes once, then same */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);               /* saved = 0 */
    now = T;
    tick1(now, CH_EV_DOWN);                  /* 0 -> 1 writes */
    run_anim(&now);
    expect(s_saves == 1, "0->1 writes");
    now += T;
    tick1(now, CH_EV_UP);                    /* 1 -> 0 writes (UP = previous) */
    run_anim(&now);
    expect(s_saves == 2, "1->0 writes");
    /* force same: saved=0, go 0->1 (write), then simulate failure path */
    make_ctx();
    boot(CH_RESTORE_OK, 1, 0);               /* saved = 1 */
    s_save_ok = false;
    now = T;
    tick1(now, CH_EV_UP);                    /* 1 -> 0, write fails */
    run_anim(&now);
    expect(s_saves == 1, "failed write attempted once");
    expect(find_log("ui: commit sel=0 save=failed dur_ms=200", 0) >= 0, "save=failed");
    expect(s_ctx.saved_sel == 1, "failed write keeps saved value");
    expect(s_ctx.state == CH_ST_HOME_FACE && s_ctx.sel == 0, "UI continues after failure");
    s_save_ok = true;
    now += T;
    tick1(now, CH_EV_DOWN);                  /* 0 -> 1: same as saved -> same */
    run_anim(&now);
    expect(s_saves == 1, "commit to saved value does not write");
    expect(find_log("ui: commit sel=1 save=same", 0) >= 0, "save=same");
    now += T;
    tick1(now, CH_EV_UP);                    /* 1 -> 0: differs -> retry write */
    run_anim(&now);
    expect(s_saves == 2 && s_save_val == 0, "next differing commit retries");
    expect(find_log("ui: commit sel=0 save=ok", 0) >= 0, "retry save=ok");

    /* open / back / noop / dropped / idle never write */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    now = T;
    tick1(now, CH_EV_OK);                    /* open */
    now += T;
    tick1(now, CH_EV_LONG_OK);               /* back */
    now += T;
    tick1(now, CH_EV_LONG_OK);               /* noop */
    now += T;
    tick1(now, CH_EV_DOWN);                  /* select */
    now += T;
    tick1(now, CH_EV_OK);                    /* dropped in window */
    run_anim(&now);
    expect(s_saves == 1, "only the commit wrote");
    for (int i = 0; i < 5600; i++) { now += T; tick(now, NULL, 0); }
    expect(s_saves == 1, "idle timeouts never write");
}

static void test_power(void)
{
    /* AC-17: idle 60 s -> DIM, 180 s -> OFF; DIM key applies; OFF key wakes */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    uint32_t now = 0;
    for (int i = 0; i < 1199; i++) { now += T; tick(now, NULL, 0); }  /* 59.950 s */
    expect(s_ctx.power == CH_PWR_ON, "59.950 s still on");
    now += T; tick(now, NULL, 0);           /* 60.000 s */
    expect(s_ctx.power == CH_PWR_DIM, "60 s dim");
    expect(s_out.power_set && s_out.power == CH_PWR_DIM, "dim power request");
    expect_log(s_nlogs - 1, "ui: power=dim (idle_ms=60000)", "dim log");
    expect(s_ctx.state == CH_ST_HOME_FACE && s_ctx.sel == 0, "dim keeps state/sel");

    /* DIM key: light restored, key applied (DOWN switches card) */
    now += T;
    tick1(now, CH_EV_DOWN);
    expect(s_ctx.power == CH_PWR_ON && s_out.power_set && s_out.power == CH_PWR_ON,
           "dim key restores power");
    expect(s_ctx.state == CH_ST_HOME_ANIM, "dim key applied (select)");
    expect(find_log("ui: key=DOWN state=HOME_FACE sel=0 entered=0", 0) >= 0, "dim key line");
    run_anim(&now);
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.sel == 1, "dim key switched card");

    /* idle to OFF: 180 s from the last key */
    uint32_t t_last = now;
    for (int i = 0; i < 3600; i++) { now += T; tick(now, NULL, 0); }
    expect(s_ctx.power == CH_PWR_OFF, "180 s off");
    expect(find_log("ui: power=off (idle_ms=180000)", 0) >= 0, "off log");
    expect(now - t_last == 3600 * T, "off inside the 180 s tick window");
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.sel == 1, "off keeps sel");

    /* OFF + OK: wake only, key consumed (no open, no happy) */
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_OK);
    expect_log(0, "ui: key=OK state=HOME_POKEMCP sel=1 entered=0", "off key line");
    expect_log(1, "ui: wake sel=1", "wake log");
    expect(s_ctx.power == CH_PWR_ON && s_out.power_set && s_out.power == CH_PWR_ON,
           "wake power on");
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.entered == 0 && s_ctx.sel == 1,
           "wake to HOME_<sel>, key consumed");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 1 &&
           s_out.render.to == 1, "wake renders settled home");
    expect(count_log("ui: open") == 0, "wake key does not open");
    expect(s_saves == 1, "wake does not write NVS");

    /* OFF + LONG_OK: wake only */
    for (int i = 0; i < 3600; i++) { now += T; tick(now, NULL, 0); }
    expect(s_ctx.power == CH_PWR_OFF, "off again");
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_LONG_OK);
    expect_log(1, "ui: wake sel=1", "long_ok wake log");
    expect(s_ctx.state == CH_ST_HOME_POKEMCP && s_ctx.entered == 0, "long_ok wake only");
    expect(count_log("ui: back") == 0, "long_ok wake does not back");

    /* OFF while in a card page: wake goes to HOME_<sel>, entered=0 */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    now = T;
    tick1(now, CH_EV_OK);                    /* CARD_FACE */
    for (int i = 0; i < 3600; i++) { now += T; tick(now, NULL, 0); }
    expect(s_ctx.power == CH_PWR_OFF && s_ctx.state == CH_ST_CARD_FACE, "off in card page");
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_OK);
    expect_log(0, "ui: key=OK state=CARD_FACE sel=0 entered=1", "off card key line");
    expect_log(1, "ui: wake sel=0", "off card wake log");
    expect(s_ctx.state == CH_ST_HOME_FACE && s_ctx.entered == 0, "wake from card -> home");
    expect(count_log("face: happy") == 0, "wake key does not trigger happy");
}

static void test_burst(void)
{
    /* AC-09: 20 keys in 100 ms -> invariants hold, <= 1 NVS write */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    uint32_t now = 0;
    int writes_before = s_saves;
    for (int t = 0; t < 100; t += 10) {
        ch_event_t ev = (t / 10) % 2 ? CH_EV_UP : CH_EV_DOWN;
        tick1(now + (uint32_t)t, ev);
    }
    now += 100;
    for (int i = 0; i < 30; i++) { now += T; tick(now, NULL, 0); }
    expect(s_ctx.sel <= 1, "sel in {0,1}");
    expect(s_ctx.state != CH_ST_HOME_ANIM, "settled after burst");
    expect(s_saves - writes_before <= 1, "at most one NVS write in burst");
    expect(s_ctx.entered == 0, "burst never opens a card");
}

static void test_measure_flags(void)
{
    /* SPEC v1.1 §7.4 / §7.8: `perf:` and `heap:` lines only for the boot
     * first frame, the five animation frames and the commit terminal frame.
     * The state machine flags exactly those frames `measure`; `partial`
     * (band-compose redraw) is set for the animation frames and the commit
     * terminal frame only -- boot / back / wake stay full-frame. */
    /* 1. boot first frame = measured, full frame */
    make_ctx();
    boot(CH_RESTORE_MISSING, 0, 0);
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 0 &&
           s_out.render.to == 0 && s_out.render.e == 180 && s_out.render.measure &&
           !s_out.render.partial && s_out.render.t_ms == 0,
           "measure: boot first frame flagged (full)");

    /* 2. animation frames + commit terminal frame = measured + partial */
    s_nlogs = 0;
    uint32_t now = T;
    tick1(now, CH_EV_DOWN);
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 0 &&
           s_out.render.to == 1 && s_out.render.e == 45 && s_out.render.measure &&
           s_out.render.partial && s_out.render.t_ms == 0,
           "measure: anim e=45 flagged partial, t=0");
    int frames = 1;
    while (frames < (int)CH_ANIM_FRAMES) {
        now += T; tick(now, NULL, 0);
        expect(s_out.render.kind == CH_RENDER_HOME &&
               s_out.render.e == (int)CH_ANIM_E_STEP * (frames + 1) &&
               s_out.render.measure && s_out.render.partial &&
               s_out.render.t_ms == (uint32_t)frames * T,
               "measure: anim frame flagged partial, t=n*50");
        frames++;
    }
    expect((int)CH_ANIM_FRAMES == 3 && CH_ANIM_E_STEP == 45 && CH_TICK_MS == 50 &&
           CH_T_ANIM_MS == 180, "v0.6.1 animation constants");
    now += T; tick(now, NULL, 0);            /* elapsed 150: no frame */
    expect(s_out.render.kind == CH_RENDER_NONE, "measure: elapsed 150 tick no frame");
    now += T; tick(now, NULL, 0);            /* elapsed 200: commit */
    expect(s_ctx.state == CH_ST_HOME_POKEMCP &&
           s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 1 &&
           s_out.render.to == 1 && s_out.render.e == 180 && s_out.render.measure &&
           s_out.render.partial,
           "measure: commit terminal frame flagged (partial)");

    /* 3. back (AC-13) = not measured, full frame, both card pages */
    now += T; tick1(now, CH_EV_OK);          /* open pokemcp */
    expect(s_out.render.kind == CH_RENDER_POKEMCP_CARD && !s_out.render.measure,
           "measure: card page not flagged");
    now += T; tick1(now, CH_EV_LONG_OK);     /* back to HOME_POKEMCP */
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 1 &&
           s_out.render.to == 1 && s_out.render.e == 180 && !s_out.render.measure &&
           !s_out.render.partial,
           "measure: back from pokemcp not flagged (full)");

    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    now = T;
    tick1(now, CH_EV_OK);                     /* open face */
    now += T;
    tick1(now, CH_EV_LONG_OK);                /* back to HOME_FACE */
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 0 &&
           s_out.render.to == 0 && !s_out.render.measure && !s_out.render.partial,
           "measure: back from face not flagged (full)");

    /* 4. wake from OFF = not measured; steady-state ticks request no HOME
     * frame at all (the battery redraw is a direct main.c render_home, so
     * it never produces a measured frame) */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    now = 0;
    for (int i = 0; i < 3600; i++) { now += T; tick(now, NULL, 0); }
    expect(s_ctx.power == CH_PWR_OFF, "measure: idle off reached");
    now += T;
    tick1(now, CH_EV_OK);
    expect(s_ctx.power == CH_PWR_ON && s_out.render.kind == CH_RENDER_HOME &&
           s_out.render.from == 0 && s_out.render.to == 0 &&
           !s_out.render.measure && !s_out.render.partial,
           "measure: wake frame not flagged (full)");
    int home_requests = 0;
    for (int i = 0; i < 40; i++) {
        now += T;
        tick(now, NULL, 0);
        if (s_out.render.kind == CH_RENDER_HOME) {
            home_requests++;
        }
    }
    expect(home_requests == 0,
           "measure: steady ticks request no measured HOME frame (battery redraw)");
}


/* ---------------- WIFISET-V1: WiFi Setting card integration ------------ */

static wf_ctx_t s_wf;
static uint32_t s_wf_rng = 0x5eed1234u;

static void t_wf_rng(void *user, uint8_t *out, size_t n)
{
    (void)user;
    for (size_t i = 0; i < n; i++) {
        s_wf_rng ^= s_wf_rng << 13;
        s_wf_rng ^= s_wf_rng >> 17;
        s_wf_rng ^= s_wf_rng << 5;
        out[i] = (uint8_t)(s_wf_rng >> 24);
    }
}

static void wf_setup(bool has_creds)
{
    wf_io_t wio = { t_log, NULL, t_wf_rng, NULL };
    wf_init(&s_wf, &wio);
    wf_set_ap_ssid(&s_wf, "AIPassport-1A2B");
    wf_boot_load(&s_wf, has_creds, has_creds ? "test-ssid" : NULL,
                 has_creds ? 9 : 0);
    s_ctx.wf = &s_wf;
}

static void test_wifi_card_entry(void)
{
    /* boot restores sel=2 -> HOME_WIFISET (no AP on boot, WIFISET-V1 §5.4) */
    make_ctx();
    wf_setup(false);
    s_nlogs = 0;
    boot(CH_RESTORE_OK, 2, 0);
    expect_log(0, "ui: restored sel=2 (reason=ok)", "boot sel=2 restore");
    expect(s_ctx.state == CH_ST_HOME_WIFISET && s_ctx.sel == 2, "boot sel=2 state");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 2 &&
           s_out.render.to == 2 && s_out.render.measure, "boot sel=2 frame");
    expect(s_wf.state == WF_ST_NONE, "boot does not open the WiFi AP");
    expect(s_saves == 0, "boot never writes NVS");

    /* OK on sel=2 opens CARD_WIFI: has=0 -> WF_AP + wf_enter (QR scene) */
    s_nlogs = 0;
    uint32_t now = T;
    tick1(now, CH_EV_OK);
    expect_log(0, "ui: key=OK state=HOME_WIFISET sel=2 entered=0", "open wifi key");
    expect_log(1, "ui: open card=wifi sel=2", "ui: open card=wifi sel=2");
    expect(s_out.wifi_enter, "out.wifi_enter set on the opening tick");
    expect(s_ctx.state == CH_ST_CARD_WIFI && s_ctx.entered == 1, "CARD_WIFI state");
    expect(s_wf.state == WF_ST_AP && s_wf.scene == WF_SCENE_QR, "wf enter -> WF_AP/ws_qr");
    expect((wf_take_acts(&s_wf) & WF_ACT_AP_START) != 0, "AP start act requested");
    expect(s_saves == 0, "opening the card never writes NVS");

    /* device starts the AP: wf: ap start logged by the SM */
    wf_ap_started(&s_wf, now + 40, 1);
    expect(find_log("wf: ap start ssid_len=15 pw_len=8 ch=1 pw_h=", 0) >= 0,
           "wf: ap start line");

    /* short keys in WF_AP are no-ops with the wf: key ignored line */
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_UP);
    expect_log(0, "ui: key=UP state=CARD_WIFI sel=2 entered=1", "wf key line");
    expect_log(1, "wf: key ignored state=WF_AP key=up", "wf key ignored up");
    expect(s_ctx.state == CH_ST_CARD_WIFI && s_wf.state == WF_ST_AP,
           "UP does not leave the card");
    now += T;
    tick1(now, CH_EV_OK);
    expect(find_log("wf: key ignored state=WF_AP key=ok", 0) >= 0,
           "OK ignored in WF_AP");
    expect(count_log("ui: select") == 0, "no card switching while provisioning");

    /* LONG_OK leaves the card: ui: back -> wf: ap stop -> wf: radio off */
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_LONG_OK);
    expect_log(0, "ui: key=LONG_OK state=CARD_WIFI sel=2 entered=1", "back key line");
    expect_log(1, "ui: back from=wifi sel=2", "ui: back from=wifi sel=2");
    expect_log(2, "wf: ap stop", "leave logs ap stop (AP was on)");
    expect_log(3, "wf: radio off", "leave logs radio off");
    expect(s_ctx.state == CH_ST_HOME_WIFISET && s_ctx.sel == 2 && s_ctx.entered == 0,
           "back lands on HOME_WIFISET");
    expect(s_out.render.kind == CH_RENDER_HOME && s_out.render.from == 2 &&
           s_out.render.to == 2 && !s_out.render.measure, "back repaint sel=2");
    expect((wf_take_acts(&s_wf) & WF_ACT_RADIO_OFF) != 0, "radio off act");
    expect(s_wf.state == WF_ST_NONE, "wf state none after leave");

    /* has=1: OK opens directly to WF_DONE, no AP start act, no ap start line */
    make_ctx();
    wf_setup(true);
    s_nlogs = 0;
    boot(CH_RESTORE_OK, 2, 0);
    s_nlogs = 0;
    now = T;
    tick1(now, CH_EV_OK);
    expect_log(0, "ui: key=OK state=HOME_WIFISET sel=2 entered=0", "open wifi key");
    expect_log(1, "ui: open card=wifi sel=2", "open card=wifi");
    expect(s_out.wifi_enter && s_ctx.state == CH_ST_CARD_WIFI, "CARD_WIFI has=1");
    expect(s_wf.state == WF_ST_DONE && s_wf.scene == WF_SCENE_DONE,
           "has=1 -> WF_DONE");
    expect(wf_take_acts(&s_wf) == 0, "no AP start when NVS has credentials");
    expect(count_log("wf: ap start") == 0, "no wf: ap start line (has=1)");
}

static void test_wifi_card_power(void)
{
    make_ctx();
    wf_setup(false);
    boot(CH_RESTORE_OK, 2, 0);
    uint32_t now = T;
    tick1(now, CH_EV_OK);                    /* open -> WF_AP */
    wf_ap_started(&s_wf, now, 1);
    (void)wf_take_acts(&s_wf);
    (void)wf_take_dirty(&s_wf);
    s_nlogs = 0;
    /* 60 s and 180 s idle in WF_AP: no DIM, no OFF (AC-11) */
    for (uint32_t t = now; t < now + 181000u; t += 1000u) {
        tick(t, NULL, 0);
    }
    expect(count_log("ui: power=") == 0, "no DIM/OFF during WF_AP");
    expect(s_ctx.power == CH_PWR_ON, "power stays ON during WF_AP");

    /* WF_WAIT / WF_JOIN also suppress */
    wf_client_connected(&s_wf, 1);
    expect(s_wf.state == WF_ST_WAIT, "WF_WAIT");
    tick(now + 182000u, NULL, 0);
    expect(s_ctx.power == CH_PWR_ON, "suppressed in WF_WAIT");
    expect(count_log("ui: power=") == 0, "still no power log");

    /* 300 s window expires while idle: ws_timeout, then normal DIM timing */
    uint32_t t_out = now + 300000u;
    tick(t_out, NULL, 0);
    expect(s_wf.state == WF_ST_TIMEOUT, "AP window -> WF_TIMEOUT");
    expect(s_wf.scene == WF_SCENE_TIMEOUT, "scene ws_timeout");
    expect(s_ctx.power == CH_PWR_ON, "no immediate DIM at the timeout tick");
    expect(count_log("ui: power=") == 0, "idle restarted when the AP closed");
    /* 60 s after the AP closed -> DIM; 180 s -> OFF */
    tick(t_out + 60000u, NULL, 0);
    expect(count_log("ui: power=dim") == 1, "DIM 60 s after AP off");
    tick(t_out + 180000u, NULL, 0);
    expect(count_log("ui: power=off") == 1, "OFF 180 s after AP off");

    /* wake from OFF returns to HOME_WIFISET and tears the card down */
    s_nlogs = 0;
    tick1(t_out + 180050u, CH_EV_OK);
    expect(find_log("ui: wake sel=2", 0) >= 0, "wake logs sel=2");
    expect(find_log("wf: radio off", 0) >= 0, "wake tears the card down");
    expect(count_log("wf: ap stop") == 0, "AP already off: no ap stop on wake");
    expect(s_ctx.state == CH_ST_HOME_WIFISET && s_ctx.power == CH_PWR_ON,
           "wake -> HOME_WIFISET");
    expect(wf_take_acts(&s_wf) & WF_ACT_RADIO_OFF, "radio off act on wake");
}

static void test_wifi_card_flow_keys(void)
{
    /* drive WF_AP -> WF_WAIT -> WF_JOIN -> WF_OK via the wf events, then
     * check the card key matrix for OK (skip) / DONE (reset) */
    make_ctx();
    wf_setup(false);
    boot(CH_RESTORE_OK, 2, 0);
    uint32_t now = T;
    tick1(now, CH_EV_OK);
    wf_ap_started(&s_wf, now, 1);
    wf_log_route(&s_wf, "/", 200);
    wf_log_route(&s_wf, "/wifi", 200);
    wf_log_form_post(&s_wf, 9, 12);
    wf_form_post(&s_wf, "test-ssid", 9, "testpass1234", 12);
    wf_sta_connect(&s_wf, now + 500);
    (void)wf_take_acts(&s_wf);
    expect(wf_sta_ok(&s_wf, "192.168.1.23", now + 900) == WF_SCENE_OK, "wf sta ok");
    (void)wf_take_dirty(&s_wf);
    s_nlogs = 0;
    /* WF_OK: UP is a no-op, OK skips the countdown (no ap restart) */
    now += 1000;
    tick1(now, CH_EV_UP);
    expect_log(0, "ui: key=UP state=CARD_WIFI sel=2 entered=1", "wf ok key UP");
    expect_log(1, "wf: key ignored state=WF_OK key=up", "WF_OK UP ignored");
    expect(s_wf.state == WF_ST_OK, "still WF_OK");
    now += 50;
    s_nlogs = 0;
    tick1(now, CH_EV_OK);
    expect_log(0, "ui: key=OK state=CARD_WIFI sel=2 entered=1", "wf ok key OK");
    expect_log(1, "wf: ok skip", "OK in WF_OK = wf: ok skip");
    expect(s_wf.state == WF_ST_DONE && s_wf.scene == WF_SCENE_DONE, "-> WF_DONE");
    expect(wf_take_acts(&s_wf) == 0, "ok skip never starts an AP");
    expect(count_log("wf: ap restart") == 0, "ok skip is not a restart");
    /* next OK (WF_DONE) restarts the AP: reason=reset */
    now += 50;
    tick1(now, CH_EV_OK);
    expect(find_log("wf: ap restart reason=reset", 0) >= 0, "DONE OK -> reset");
    expect(s_wf.state == WF_ST_AP && s_wf.scene == WF_SCENE_QR, "-> WF_AP/ws_qr");
    expect((wf_take_acts(&s_wf) & WF_ACT_AP_START) != 0, "AP start act (reset)");
    /* and the timeout tick no-ops in HOME: wf timers only in CARD_WIFI */
    wf_ap_started(&s_wf, now + 60, 1);
    now += 100;
    tick1(now, CH_EV_LONG_OK);
    expect(s_ctx.state == CH_ST_HOME_WIFISET, "back home");
    s_nlogs = 0;
    for (uint32_t t = now; t < now + 400000u; t += 5000u) {
        tick(t, NULL, 0);
    }
    expect(count_log("wf: ap timeout") == 0, "no wf timers outside CARD_WIFI");
    expect(count_log("wf: ") == 0, "no wf log outside the card");
}

int main(void)
{
    test_classify();
    test_boot();
    test_select_matrix();
    test_anim_frames();
    test_anim_dropped();
    test_open_back();
    test_happy();
    test_card_disabled();
    test_nvs();
    test_power();
    test_burst();
    test_measure_flags();
    test_wifi_card_entry();
    test_wifi_card_power();
    test_wifi_card_flow_keys();
    if (s_fails != 0) {
        printf("FAILED %d\n", s_fails);
        return 1;
    }
    printf("PASS test_cardhome_sm (gesture matrix, anim window, HAPPY, NVS, power, WiFi card)\n");
    return 0;
}
