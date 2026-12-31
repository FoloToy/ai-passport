/* test_cardhome_sm.c - L0 host test for the CARDHOME-V0.6 state machine
 * (SPEC CARDHOME-V0.6 v0.6 rev4 §7.1-§7.3, AC-05..AC-17).
 * Pure logic: fake clock, fake log sink, fake last_card NVS writer.
 * No ESP-IDF, no renderer. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cardhome_sm.h"

#define T 50u                    /* loop tick */
#define MAX_LOGS 400
static char s_logs[MAX_LOGS][96];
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
    if (i < 0 || i >= s_nlogs || strcmp(s_logs[i], want) != 0) {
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

/* ------------------------------ classify -------------------------------- */

static void test_classify(void)
{
    uint8_t sel = 9;
    expect(ch_classify_last_card(CH_NVS_OK, 1, 0, &sel) == CH_RESTORE_OK &&
           sel == 0, "classify ok 0");
    expect(ch_classify_last_card(CH_NVS_OK, 1, 1, &sel) == CH_RESTORE_OK &&
           sel == 1, "classify ok 1");
    expect(ch_classify_last_card(CH_NVS_OK, 1, 2, &sel) == CH_RESTORE_OK &&
           sel == 2, "classify ok 2");
    expect(ch_classify_last_card(CH_NVS_OK, 1, 3, &sel) == CH_RESTORE_OK &&
           sel == 3, "classify ok 3");
    sel = 7;
    expect(ch_classify_last_card(CH_NVS_OK, 1, 4, &sel) == CH_RESTORE_GARBAGE &&
           sel == 0, "classify >3 garbage -> sel 0");
    expect(ch_classify_last_card(CH_NVS_OK, 1, 255, &sel) ==
           CH_RESTORE_GARBAGE && sel == 0, "classify 255 garbage -> sel 0");
    expect(ch_classify_last_card(CH_NVS_NOT_FOUND, 0, 0, &sel) ==
           CH_RESTORE_MISSING && sel == 0, "classify missing -> sel 0");
    expect(ch_classify_last_card(CH_NVS_TYPE_MISMATCH, 0, 0, &sel) ==
           CH_RESTORE_GARBAGE, "classify type mismatch garbage");
    expect(ch_classify_last_card(CH_NVS_LEN_MISMATCH, 2, 1, &sel) ==
           CH_RESTORE_GARBAGE, "classify len mismatch garbage");
    expect(ch_classify_last_card(CH_NVS_READ_ERROR, 0, 0, &sel) ==
           CH_RESTORE_READ_ERROR && sel == 0, "classify read_error -> sel 0");
    expect(strcmp(ch_state_name(CH_ST_HOME_GRID), "HOME_GRID") == 0 &&
           strcmp(ch_state_name(CH_ST_CARD_FACE), "CARD_FACE") == 0 &&
           strcmp(ch_state_name(CH_ST_CARD_CLOCK), "CARD_CLOCK") == 0 &&
           strcmp(ch_state_name(CH_ST_CARD_POKEMCP), "CARD_POKEMCP") == 0 &&
           strcmp(ch_state_name(CH_ST_CARD_WIFISET), "CARD_WIFI") == 0,
           "state names");
    expect(strcmp(ch_event_name(CH_EV_UP), "UP") == 0 &&
           strcmp(ch_event_name(CH_EV_DOWN), "DOWN") == 0 &&
           strcmp(ch_event_name(CH_EV_OK), "OK") == 0 &&
           strcmp(ch_event_name(CH_EV_LONG_OK), "LONG_OK") == 0,
           "event names");
}

/* -------------------------------- boot ---------------------------------- */

static void test_boot(void)
{
    /* AC-07: 4 restore reasons -> sel + log, state stays HOME_GRID */
    struct { ch_restore_t r; uint8_t v; uint8_t want_sel; const char *suffix; }
    cs[8] = {
        { CH_RESTORE_OK, 0, 0, "ui: restored sel=0 (reason=ok)" },
        { CH_RESTORE_OK, 1, 1, "ui: restored sel=1 (reason=ok)" },
        { CH_RESTORE_OK, 2, 2, "ui: restored sel=2 (reason=ok)" },
        { CH_RESTORE_OK, 3, 3, "ui: restored sel=3 (reason=ok)" },
        { CH_RESTORE_MISSING, 0, 0, "ui: restored sel=0 (reason=missing)" },
        { CH_RESTORE_GARBAGE, 0, 0, "ui: restored sel=0 (reason=garbage)" },
        { CH_RESTORE_READ_ERROR, 0, 0, "ui: restored sel=0 (reason=read_error)" },
        { CH_RESTORE_OK, 4, 0, "ui: restored sel=0 (reason=ok)" },
    };
    for (int i = 0; i < 8; i++) {
        make_ctx();
        boot(cs[i].r, cs[i].v, 100);
        expect_log(0, cs[i].suffix, "boot restored log");
        expect(s_ctx.state == CH_ST_HOME_GRID, "boot state HOME_GRID");
        expect(s_ctx.sel == cs[i].want_sel, "boot sel");
        expect(s_out.power_set && s_out.power == CH_PWR_ON, "boot power on");
        expect(s_out.render.kind == CH_RENDER_HOME_GRID &&
               s_out.render.sel == cs[i].want_sel &&
               s_out.render.avail == CH_AVAIL_ALL &&
               s_out.render.measure && !s_out.render.partial &&
               !s_out.render.select, "boot render = measured full HOME_GRID");
        expect(s_ctx.entered == 0, "boot does not enter a card (AC-07)");
        expect(s_saves == 0, "boot writes no NVS");
    }
    /* boot OK with an out-of-range value falls back to sel 0 */
    make_ctx();
    boot(CH_RESTORE_OK, 4, 100);
    expect(s_ctx.sel == 0 && s_ctx.state == CH_ST_HOME_GRID,
           "boot ok but value 4 -> sel 0");
    /* default available mask */
    expect(s_ctx.avail == CH_AVAIL_ALL, "default available = all four");
    ch_set_available(&s_ctx, 0xFE);
    expect(s_ctx.avail == (CH_AVAIL_ALL & 0xFE), "available mask clipped");
}

/* --------------------------- AC-03 select cycle -------------------------- */

static void test_select_cycle(void)
{
    make_ctx();
    boot(CH_RESTORE_MISSING, 0, 0);
    uint32_t now = 0;
    const uint8_t down_seq[4] = { 1, 2, 3, 0 };
    for (int i = 0; i < 4; i++) {
        s_nlogs = 0;
        now += 300;
        tick1(now, CH_EV_DOWN);
        char want[64];
        snprintf(want, sizeof(want), "ui: select from=%u to=%u", i,
                 down_seq[i]);
        expect_log(find_log("ui: select", 0), want, "DOWN select log");
        expect(s_ctx.sel == down_seq[i], "DOWN sel advances");
        expect(s_ctx.state == CH_ST_HOME_GRID, "select stays HOME_GRID");
        expect(s_out.render.kind == CH_RENDER_HOME_GRID &&
               s_out.render.sel == down_seq[i] && s_out.render.measure &&
               s_out.render.partial && s_out.render.select,
               "select render = partial measured select frame");
        expect(s_saves == 0, "select writes no NVS (AC-08)");
    }
    /* UP is the reverse order 0 -> 3 -> 2 -> 1 -> 0 */
    const uint8_t up_seq[4] = { 3, 2, 1, 0 };
    uint8_t from = 0;
    for (int i = 0; i < 4; i++) {
        s_nlogs = 0;
        now += 300;
        tick1(now, CH_EV_UP);
        char want[64];
        snprintf(want, sizeof(want), "ui: select from=%u to=%u", from,
                 up_seq[i]);
        expect_log(find_log("ui: select", 0), want, "UP select log");
        expect(s_ctx.sel == up_seq[i], "UP sel steps back");
        from = up_seq[i];
    }
    /* the v1.1 animation logs are gone (SPEC §12) */
    expect(count_log("ui: commit") == 0, "no ui: commit lines");
    expect(count_log("ui: dropped") == 0, "no ui: dropped lines");
    expect(s_saves == 0, "scroll session writes no NVS");
    /* AC-15: the select path never touches the card / radio */
    expect(count_log("ui: open") == 0, "select does not open a card");
    expect(count_log("face: happy") == 0, "select runs no card logic");
}

/* ------------------- AC-04 / AC-06 / AC-08 open + back ------------------- */

static void test_open_back(void)
{
    make_ctx();
    boot(CH_RESTORE_MISSING, 0, 0);
    uint32_t now = 0;
    static const char *const cname[4] = { "face", "clock", "pokemcp", "wifi" };
    static const ch_state_t cstate[4] = { CH_ST_CARD_FACE,
                                          CH_ST_CARD_CLOCK,
                                          CH_ST_CARD_POKEMCP,
                                          CH_ST_CARD_WIFISET };
    for (uint8_t sel = 0; sel < 4; sel++) {
        while (s_ctx.sel != sel) {
            now += 300;
            tick1(now, CH_EV_DOWN);
        }
        int saves_before = s_saves;
        s_nlogs = 0;
        now += 300;
        tick1(now, CH_EV_OK);
        char want[64];
        snprintf(want, sizeof(want), "ui: open card=%s sel=%u", cname[sel],
                 (unsigned)sel);
        expect_log(find_log("ui: open", 0), want, "AC-04 open log");
        expect(s_ctx.state == cstate[sel], "AC-04 state is CARD_*");
        expect(s_ctx.entered == 1, "entered flag set");
        expect(s_saves == saves_before + 1 && s_save_val == sel,
               "AC-08: OK entry writes last_card = sel exactly once");
        if (sel == 0) {
            expect(s_out.render.kind == CH_RENDER_FACE_CARD, "face render");
            s_nlogs = 0;
            now += 300;
            tick1(now, CH_EV_OK);
            expect_log(find_log("face: happy", 0), "face: happy",
                       "face page happy");
            expect(s_out.render.kind == CH_RENDER_FACE_CARD, "happy render");
            expect(s_ctx.state == CH_ST_CARD_FACE, "happy keeps state");
        } else if (sel == 1) {
            /* AC-16(g): CARD_CLOCK short presses are silent no-ops */
            expect(s_out.render.kind == CH_RENDER_CLOCK_CARD,
                   "clock render");
            for (int k = 0; k < 3; k++) {
                static const ch_event_t kk[3] = { CH_EV_UP, CH_EV_DOWN,
                                                  CH_EV_OK };
                s_nlogs = 0;
                now += 300;
                tick1(now, kk[k]);
                expect(s_nlogs == 0, "clock short press prints no line");
                expect(s_out.render.kind == CH_RENDER_NONE,
                       "clock short press paints nothing");
                expect(s_ctx.state == CH_ST_CARD_CLOCK,
                       "clock short press keeps state");
            }
        } else if (sel == 2) {
            expect(s_out.render.kind == CH_RENDER_POKEMCP_CARD,
                   "pokemcp render");
            s_nlogs = 0;
            now += 300;
            tick1(now, CH_EV_UP);
            expect_log(find_log("ui: card disabled", 0),
                       "ui: card disabled key=UP", "pokemcp placeholder key");
        } else {
            expect(s_out.wifi_enter, "wifi_enter flag on open");
        }
        /* AC-06: LONG_OK returns to HOME_GRID with sel unchanged */
        s_nlogs = 0;
        now += 300;
        tick1(now, CH_EV_LONG_OK);
        snprintf(want, sizeof(want), "ui: back from=%s sel=%u", cname[sel],
                 (unsigned)sel);
        expect_log(find_log("ui: back", 0), want, "AC-06 back log");
        expect(s_ctx.state == CH_ST_HOME_GRID && s_ctx.sel == sel &&
               s_ctx.entered == 0, "AC-06 back to HOME_GRID same sel");
        expect(s_out.render.kind == CH_RENDER_HOME_GRID &&
               s_out.render.sel == sel && s_out.render.measure &&
               !s_out.render.partial && !s_out.render.select,
               "back frame = measured full HOME_GRID");
        expect(s_saves == saves_before + 1, "back writes no NVS");
    }
    /* AC-04: UP/DOWN never enter a card */
    for (int i = 0; i < 9; i++) {
        now += 300;
        tick1(now, (i % 2) ? CH_EV_UP : CH_EV_DOWN);
        expect(s_ctx.state == CH_ST_HOME_GRID, "UP/DOWN never opens a card");
    }
    expect(s_saves == 4, "no extra NVS writes while scrolling");
}

/* --------------------------- AC-05 blocked ------------------------------- */

static void test_blocked(void)
{
    make_ctx();
    ch_set_available(&s_ctx, (uint8_t)(CH_AVAIL_ALL & ~0x04u));  /* PokeMCP off */
    boot(CH_RESTORE_OK, 2, 0);
    expect(s_ctx.avail == 0x0Bu, "available mask 0x0B (PokeMCP preparing)");
    uint32_t now = 0;
    s_nlogs = 0;
    now += 300;
    tick1(now, CH_EV_OK);
    expect_log(find_log("ui: home blocked", 0), "ui: home blocked sel=2",
               "AC-07 blocked log");
    expect(s_ctx.state == CH_ST_HOME_GRID && s_ctx.sel == 2, "stays home");
    expect(s_saves == 0, "blocked OK writes no NVS");
    expect(s_out.render.kind == CH_RENDER_NONE, "blocked OK paints nothing");
    expect(s_ctx.entered == 0, "blocked OK does not enter");
    /* the other cards still open */
    s_nlogs = 0;
    now += 300;
    tick1(now, CH_EV_DOWN);
    expect(s_ctx.sel == 3, "DOWN from preparing card still selects");
    s_nlogs = 0;
    now += 300;
    tick1(now, CH_EV_OK);
    expect(find_log("ui: open card=wifi sel=3", 0) >= 0, "wifi opens");
    expect(s_saves == 1 && s_save_val == 3, "wifi entry writes sel=3 once");
}

/* ---------------------------- AC-06 long OK ------------------------------ */

static void test_long_ok_home(void)
{
    make_ctx();
    boot(CH_RESTORE_OK, 2, 0);
    uint32_t now = 0;
    s_nlogs = 0;
    now += 100;
    tick1(now, CH_EV_LONG_OK);
    expect_log(find_log("ui: long_ok", 0), "ui: long_ok in home noop",
               "long OK in HOME_GRID is a no-op");
    expect(s_ctx.state == CH_ST_HOME_GRID && s_ctx.sel == 2, "no change");
    expect(s_out.render.kind == CH_RENDER_NONE, "no repaint");
    expect(s_saves == 0, "no NVS write");
}

/* ------------------- AC-11 dim / off (HOME_GRID vs CARD_*) --------------- */

static void test_dim_home(void)
{
    make_ctx();
    boot(CH_RESTORE_OK, 1, 0);
    uint32_t now = 0;
    /* idle to DIM at 30 s (AC-17) */
    s_nlogs = 0;
    while (now < 30000u) {
        now += T;
        tick(now, NULL, 0);
    }
    expect_log(find_log("ui: power=dim", 0), "ui: power=dim (idle_ms=30000)",
               "HOME_GRID dim at 30 s");
    expect(s_ctx.power == CH_PWR_DIM && s_out.power_set &&
           s_out.power == CH_PWR_DIM, "power DIM request");
    expect(s_out.render.kind == CH_RENDER_NONE, "dim paints no frame");
    /* any key at DIM only wakes: no select / open / back replay */
    static const ch_event_t keys[3] = { CH_EV_DOWN, CH_EV_OK, CH_EV_LONG_OK };
    for (int i = 0; i < 3; i++) {
        make_ctx();
        boot(CH_RESTORE_OK, 1, 0);
        now = 0;
        while (now < 30000u) {
            now += T;
            tick(now, NULL, 0);
        }
        s_nlogs = 0;
        now += T;
        tick1(now, keys[i]);
        expect(s_ctx.power == CH_PWR_ON, "DIM key restores light");
        expect(s_out.power_set && s_out.power == CH_PWR_ON, "power ON req");
        expect(s_ctx.sel == 1, "HOME_GRID dim wake keeps sel");
        expect(s_ctx.state == CH_ST_HOME_GRID, "still HOME_GRID");
        expect_log(find_log("ui: wake", 0), "ui: wake sel=1",
                   "dim wake log");
        expect(count_log("ui: select") == 0, "dim wake replays no select");
        expect(count_log("ui: open") == 0, "dim wake replays no open");
        expect(count_log("ui: long_ok") == 0, "dim wake replays no long OK");
        expect(s_out.render.kind == CH_RENDER_NONE,
               "dim wake paints nothing (same pixels)");
        expect(s_saves == 0, "dim wake writes no NVS");
    }
}

static void test_dim_card(void)
{
    /* CARD_*: DIM key restores the light AND applies the key (RAK-1 AC-17) */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    uint32_t now = 0;
    now += T;
    tick1(now, CH_EV_OK);               /* enter face */
    expect(s_ctx.state == CH_ST_CARD_FACE, "entered face");
    s_nlogs = 0;
    while (s_ctx.power == CH_PWR_ON && now < 600000u) {
        now += T;
        tick(now, NULL, 0);
    }
    expect(s_ctx.power == CH_PWR_DIM, "card dim at 30 s");
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_OK);
    expect(s_ctx.power == CH_PWR_ON, "card dim key restores light");
    expect(s_out.render.kind == CH_RENDER_FACE_CARD, "key applied: happy");
    expect(find_log("face: happy", 0) >= 0, "face: happy after dim key");
    expect(s_ctx.state == CH_ST_CARD_FACE, "still CARD_FACE");
    expect(count_log("ui: wake") == 0, "CARD_* dim wake prints no wake line");
}

static void test_off_wake(void)
{
    make_ctx();
    boot(CH_RESTORE_OK, 2, 0);
    uint32_t now = 0;
    s_nlogs = 0;
    while (now < 60000u) {
        now += T;
        tick(now, NULL, 0);
    }
    expect_log(find_log("ui: power=off", 0), "ui: power=off (idle_ms=60000)",
               "off at 60 s");
    expect(s_ctx.power == CH_PWR_OFF && s_out.power_set &&
           s_out.power == CH_PWR_OFF, "power OFF request");
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_UP);
    expect_log(find_log("ui: wake", 0), "ui: wake sel=2", "off wake log");
    expect(s_ctx.state == CH_ST_HOME_GRID && s_ctx.sel == 2 &&
           s_ctx.power == CH_PWR_ON, "off wake -> HOME_GRID same sel");
    expect(s_out.render.kind == CH_RENDER_HOME_GRID &&
           s_out.render.sel == 2 && !s_out.render.measure &&
           !s_out.render.partial && !s_out.render.select,
           "wake repaint = full HOME_GRID, not measured");
    expect(count_log("ui: select") == 0, "off wake key is consumed");
    expect(s_saves == 0, "off wake does not rewrite NVS");
    /* off from a card returns to HOME_GRID too */
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    now = 0;
    now += T;
    tick1(now, CH_EV_OK);
    s_nlogs = 0;
    while (s_ctx.power != CH_PWR_OFF && now < 600000u) {
        now += T;
        tick(now, NULL, 0);
    }
    expect(s_ctx.power == CH_PWR_OFF, "card off at 60 s");
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_LONG_OK);
    expect(s_ctx.state == CH_ST_HOME_GRID && s_ctx.sel == 0,
           "off wake from card -> HOME_GRID");
    expect_log(find_log("ui: wake", 0), "ui: wake sel=0", "off wake log");
    expect(count_log("ui: back") == 0, "off wake from card has no back line");
}

/* -------------------------- HAPPY expiry --------------------------------- */

static void test_happy_expiry(void)
{
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    uint32_t now = 0;
    now += T;
    tick1(now, CH_EV_OK);
    now += T;
    tick1(now, CH_EV_OK);                 /* happy */
    expect(s_ctx.happy, "happy set");
    s_nlogs = 0;
    int frames = 0;
    for (int i = 0; i < 30; i++) {
        now += T;
        tick(now, NULL, 0);
        if (s_out.render.kind == CH_RENDER_FACE_CARD) {
            frames++;
        }
    }
    expect(frames == 1 && !s_ctx.happy, "happy expires once after 900 ms");
}

/* ------------------- v0.6 AC-16/AC-17 clock page power ------------------- */

static void test_power_boundaries(void)
{
    make_ctx();
    boot(CH_RESTORE_OK, 0, 0);
    uint32_t now = 0;
    s_nlogs = 0;
    while (now < 29950u) {              /* 29.95 s: still ON */
        now += T;
        tick(now, NULL, 0);
    }
    expect(s_ctx.power == CH_PWR_ON, "29.95 s still ON");
    expect(count_log("ui: power=") == 0, "no power line before 30 s");
    now = 30000u;
    tick(now, NULL, 0);
    expect(s_ctx.power == CH_PWR_DIM, "30.0 s -> DIM");
    expect_log(find_log("ui: power=dim", 0), "ui: power=dim (idle_ms=30000)",
               "dim at exactly 30 s");
    expect(count_log("ui: power=dim") == 1, "exactly one dim line");
    while (now < 59950u) {              /* 59.95 s: still DIM */
        now += T;
        tick(now, NULL, 0);
    }
    expect(s_ctx.power == CH_PWR_DIM, "59.95 s still DIM");
    now = 60000u;
    tick(now, NULL, 0);
    expect(s_ctx.power == CH_PWR_OFF, "60.0 s -> OFF");
    expect_log(find_log("ui: power=off", 0), "ui: power=off (idle_ms=60000)",
               "off at exactly 60 s");
    expect(count_log("ui: power=off") == 1, "exactly one off line");
    /* no repeat while off */
    for (int i = 0; i < 20; i++) {
        now += T;
        tick(now, NULL, 0);
    }
    expect(count_log("ui: power=off") == 1 && count_log("ui: power=dim") == 1,
           "no repeated power lines");
}

static void test_dim_clock(void)
{
    /* CARD_CLOCK: DIM key restores the light and applies the key silently */
    make_ctx();
    boot(CH_RESTORE_OK, 1, 0);
    uint32_t now = 0;
    now += T;
    tick1(now, CH_EV_OK);               /* enter clock (sel 1) */
    expect(s_ctx.state == CH_ST_CARD_CLOCK, "entered clock");
    expect_log(find_log("ui: open", 0), "ui: open card=clock sel=1",
               "clock open log");
    s_nlogs = 0;
    while (s_ctx.power == CH_PWR_ON && now < 600000u) {
        now += T;
        tick(now, NULL, 0);
    }
    expect(s_ctx.power == CH_PWR_DIM, "clock dim at 30 s");
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_OK);               /* short OK: silent no-op */
    expect(s_ctx.power == CH_PWR_ON, "clock dim key restores light");
    expect(s_ctx.state == CH_ST_CARD_CLOCK, "still CARD_CLOCK");
    expect(s_nlogs == 0, "clock dim short OK: no wake line, no log");
    expect(s_out.render.kind == CH_RENDER_NONE, "clock dim short OK paints nothing");
    /* LONG_OK at DIM works normally (back to home, no wake line) */
    now += 1000;
    tick(now, NULL, 0);
    while (s_ctx.power == CH_PWR_ON && now < 900000u) {
        now += T;
        tick(now, NULL, 0);
    }
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_LONG_OK);
    expect(s_ctx.state == CH_ST_HOME_GRID && s_ctx.sel == 1,
           "clock LONG_OK back to HOME_GRID sel=1");
    expect_log(find_log("ui: back", 0), "ui: back from=clock sel=1",
               "clock back log");
    expect(count_log("ui: wake") == 0, "CARD_* dim wake prints no wake line");
}

static void test_off_from_clock(void)
{
    make_ctx();
    boot(CH_RESTORE_OK, 1, 0);
    uint32_t now = 0;
    now += T;
    tick1(now, CH_EV_OK);
    expect(s_ctx.state == CH_ST_CARD_CLOCK, "entered clock");
    s_nlogs = 0;
    while (s_ctx.power != CH_PWR_OFF && now < 600000u) {
        now += T;
        tick(now, NULL, 0);
    }
    expect(s_ctx.power == CH_PWR_OFF, "clock off at 60 s");
    expect_log(find_log("ui: power=off", 0), "ui: power=off (idle_ms=60000)",
               "clock off line");
    expect(count_log("ui: back") == 0, "OFF is not a back line");
    /* OFF wake: any key -> HOME_GRID, sel unchanged, key consumed */
    s_nlogs = 0;
    now += T;
    tick1(now, CH_EV_OK);
    expect(s_ctx.state == CH_ST_HOME_GRID && s_ctx.sel == 1 &&
           s_ctx.power == CH_PWR_ON, "off wake from clock -> HOME_GRID sel=1");
    expect_log(find_log("ui: wake", 0), "ui: wake sel=1",
               "off wake from clock log");
    expect(count_log("ui: back") == 0 && count_log("ui: open") == 0,
           "wake key consumed (no open/back)");
    expect(s_out.render.kind == CH_RENDER_HOME_GRID &&
           s_out.render.sel == 1 && !s_out.render.measure,
           "wake repaint = full HOME_GRID, not measured");
}

int main(void)
{
    test_classify();
    test_boot();
    test_select_cycle();
    test_open_back();
    test_blocked();
    test_long_ok_home();
    test_dim_home();
    test_dim_card();
    test_off_wake();
    test_happy_expiry();
    test_power_boundaries();
    test_dim_clock();
    test_off_from_clock();
    if (s_fails != 0) {
        printf("FAILED %d\n", s_fails);
        return 1;
    }
    printf("PASS test_cardhome_sm (CARDHOME-V0.6 4-card transitions, "
           "AC-05..AC-17)\n");
    return 0;
}
