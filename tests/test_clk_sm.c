/* test_clk_sm.c - L0 host test for the RAK-15 FACECLOCK-V1 clock state
 * machine (SPEC v0.14 §4 AC-1..17, §5.1 log contract, §5.3 seam matrix,
 * §5.5 heap path expectations the device side follows).
 *
 * Drives the real clk_sm.c with a fake monotonic clock, a log sink and a
 * mock radio (events injected per tick). No ESP-IDF, no renderer.
 *
 * Covered:
 *   - AC-13 timezone math: UTC+8, no DST, 24 h wrap (pure epoch -> HH:MM)
 *   - AC-11 enter rules: fresh first frame vs --:-- (>=24 h stale drops
 *     validity BEFORE the first paint), S1/S2/S10 sequences
 *   - AC-7/S3 sync ok sequence (ok -> paint sync -> radio off synced) and
 *     the mono_ms = (mono_at_us - tv_usec)/1000 rule
 *   - AC-10/S4/S5/S8 3 attempts, 60 s retry, 15 s guard, reason mapping,
 *     giveup, real-SNTP badtime
 *   - AC-9 leave while in-flight / retry-wait -> radio off reason=home
 *   - AC-4/S11/S12/S13a/S13b seam clk# epoch x state matrix, incl. the
 *     "to abandon an in-flight attempt" predicate and tries reset rules
 *   - seam shift (VALID / SYNCING / NONE no-op), batt latch + auto L0
 *     (70,70,71 -> 1 redraw; none -> read 70 -> auto -> 70 % + 1 redraw)
 *   - flipcap arm/capture/auto-disarm, shot flag
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clk_sm.h"
#include "app_render.h"

static int s_fails;

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        s_fails++;
    }
}

/* ------------------------------ log capture ------------------------------ */

#define MAX_LINES 64
static char s_lines[MAX_LINES][160];
static int s_nlines;

static void cap_log(void *user, const char *line)
{
    (void)user;
    if (s_nlines < MAX_LINES) {
        snprintf(s_lines[s_nlines], sizeof(s_lines[0]), "%s", line);
        s_nlines++;
    }
}

static void lines_reset(void)
{
    s_nlines = 0;
    s_lines[0][0] = '\0';
}

static const char *line_at(int i)
{
    return (i >= 0 && i < s_nlines) ? s_lines[i] : "";
}

static int lines_has(const char *prefix)
{
    for (int i = 0; i < s_nlines; i++) {
        if (strncmp(s_lines[i], prefix, strlen(prefix)) == 0) {
            return 1;
        }
    }
    return 0;
}

static int lines_count(const char *prefix)
{
    int n = 0;
    for (int i = 0; i < s_nlines; i++) {
        if (strncmp(s_lines[i], prefix, strlen(prefix)) == 0) {
            n++;
        }
    }
    return n;
}

/* assert the whole captured sequence equals the expected array */
static void expect_seq(const char *what, const char *const *want, int n)
{
    int ok = (n == s_nlines);
    for (int i = 0; ok && i < n; i++) {
        if (strcmp(want[i], s_lines[i]) != 0) {
            ok = 0;
        }
    }
    if (!ok) {
        printf("FAIL %s\n", what);
        printf("  want %d lines:", n);
        for (int i = 0; i < n; i++) {
            printf("\n    [%d] %s", i, want[i]);
        }
        printf("\n  got %d lines:", s_nlines);
        for (int i = 0; i < s_nlines; i++) {
            printf("\n    [%d] %s", i, s_lines[i]);
        }
        printf("\n");
        s_fails++;
    }
}

/* ------------------------------ fixtures --------------------------------- */

static clk_ctx_t C;

static void ctx_reset(void)
{
    lines_reset();
    clk_sm_init(&C, cap_log, NULL);
}

/* 2026-12-28 15:04 UTC+8 (the SPEC fixed seam epoch) */
#define E_1504 1798441440u

static void out_reset(clk_out_t *o)
{
    memset(o, 0, sizeof(*o));
}

/* enter page with creds and run the enter paint; returns after sync start */
static void enter_and_start(uint32_t now, clk_out_t *out)
{
    clk_sm_enter(&C, now, true);
    clk_sm_batt_enter(&C, now, 70);
    out_reset(out);
    clk_sm_painted_enter(&C, now, 12, out);
}

static clk_events_t ev_none(void)
{
    clk_events_t e;
    memset(&e, 0, sizeof(e));
    return e;
}

static clk_events_t ev_time(uint32_t tv_sec, uint32_t tv_usec,
                            int64_t mono_at_us)
{
    clk_events_t e;
    memset(&e, 0, sizeof(e));
    e.got_time = true;
    e.tv_sec = tv_sec;
    e.tv_usec = tv_usec;
    e.mono_at_us = mono_at_us;
    return e;
}

/* ---------------------------- AC-13 timezone ----------------------------- */

static void test_tz(void)
{
    /* AC-13: pure UTC+8 conversion, no DST, 24 h wrap. Sets a VALID time
     * base directly (no sync path) and reads the display back. */
    int hh, mm;
    bool valid;
    static const struct { uint32_t epoch; int hh, mm; } t[] = {
        { 0u,                8,  0 },   /* 1970-01-01 00:00Z -> 08:00 */
        { 57600u,            0,  0 },   /* 16:00Z -> 00:00 next day  */
        { 86399u,            7, 59 },
        { 86400u,            8,  0 },
        { E_1504,           15,  4 },   /* 2026-12-28 07:04Z -> 15:04 */
        { E_1504 - 1u,      15,  3 },
        { E_1504 + 3600u,   16,  4 },
        { E_1504 + 32100u,  23, 59 },   /* +8 h 55 min -> 23:59      */
        { E_1504 + 32160u,   0,  0 },   /* +8 h 56 min -> 00:00      */
        /* AC-13 named cases (SPEC v0.14): pure conversion, no badtime gate */
        { 946656000u,        0,  0 },   /* 1999-12-31T16:00Z -> 2000-01-01 00:00 */
        { 946684800u,        8,  0 },   /* 2000-01-01T00:00Z -> 08:00           */
        { 1798415939u,       7, 58 },   /* 2026-12-27T23:58:59Z -> 07:58        */
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        ctx_reset();
        clk_sm_init(&C, cap_log, NULL);
        C.state = CLK_ST_VALID;
        C.have_epoch = true;
        C.epoch_s = t[i].epoch;
        C.mono_ms = 5000;
        C.last_ok_mono_ms = 5000;
        clk_sm_display(&C, 5000, &hh, &mm, &valid, NULL);
        if (!valid || hh != t[i].hh || mm != t[i].mm) {
            printf("  epoch %u -> %02d:%02d valid=%d (want %02d:%02d)\n",
                   (unsigned)t[i].epoch, hh, mm, (int)valid, t[i].hh, t[i].mm);
            expect(0, "AC-13 tz mapping");
        }
        /* minute carries: 60 s later the same epoch reads +1 minute */
        clk_sm_display(&C, 5000 + 60000, &hh, &mm, &valid, NULL);
        int want_mm = (t[i].mm + 1) % 60;
        int want_hh = (t[i].mm == 59) ? (t[i].hh + 1) % 24 : t[i].hh;
        if (hh != want_hh || mm != want_mm) {
            printf("  epoch %u +60s -> %02d:%02d (want %02d:%02d)\n",
                   (unsigned)t[i].epoch, hh, mm, want_hh, want_mm);
            expect(0, "AC-13 tz +60 s");
        }
    }
}

/* --------------------------- S1 nosrc (AC-8) ------------------------------ */

static void test_s1_nosrc(void)
{
    clk_out_t out;
    ctx_reset();
    clk_sm_enter(&C, 500, false);
    clk_sm_batt_enter(&C, 500, 70);
    int hh, mm, batt;
    bool valid;
    clk_sm_display(&C, 500, &hh, &mm, &valid, &batt);
    expect(!valid, "S1: first frame --:--");
    expect(batt == 70, "S1: battery from enter read");
    out_reset(&out);
    clk_sm_painted_enter(&C, 500, 31, &out);
    static const char *const want[] = {
        "clk: paint reason=enter zone=frame ms=31",
        "clk: nosrc",
    };
    expect_seq("S1 sequence", want, 2);
    expect(out.act == 0, "S1: no radio action");
    expect(out.ren == 0, "S1: no render request");
    expect(C.state == CLK_ST_NONE && C.none_why == CLK_NONE_NOSRC,
           "S1: state NONE/nosrc");
    /* ticks produce nothing */
    lines_reset();
    out_reset(&out);
    clk_sm_tick(&C, 5000, NULL, &out);
    expect(s_nlines == 0 && out.act == 0 && out.ren == 0,
           "S1: no clk: sync* while nosrc");
    expect(clk_sm_seam_epoch_check(&C) == 1, "S1: seam epoch -> nosrc");
    /* leave: no radio off (radio never started) */
    bool r = clk_sm_leave(&C, 6000, &out);
    expect(!r && out.act == 0 && s_nlines == 0, "S1: leave silent");
}

/* ------------------------------ S3 sync ok ------------------------------- */

static void test_s3_sync_ok_fresh_and_stale(void)
{
    clk_out_t out;
    int hh, mm, batt;
    bool valid;
    ctx_reset();
    clk_sm_enter(&C, 1000, true);
    clk_sm_batt_enter(&C, 1000, 70);
    clk_sm_display(&C, 1000, &hh, &mm, &valid, &batt);
    expect(!valid, "S3: enter frame is --:--");
    out_reset(&out);
    clk_sm_painted_enter(&C, 1000, 40, &out);
    expect(out.act == (uint32_t)CLK_ACT_RADIO_ON, "S3: radio on after start");
    expect(C.phase == CLK_PH_INFLIGHT && C.start_mono == 1000,
           "S3: in-flight");

    /* guard not yet fired at 15,000 - 1 */
    out_reset(&out);
    clk_events_t e = ev_none();
    clk_sm_tick(&C, 15999, &e, &out);
    expect(out.act == 0 && s_nlines == 2, "S3: guard holds before 15 s");

    /* SNTP answer at mono 5250 ms: tv_usec 250,000 -> mono_ms 5250 */
    e = ev_time(E_1504, 250000, (int64_t)5250 * 1000 + 250000);
    out_reset(&out);
    clk_sm_tick(&C, 5300, &e, &out);
    expect(strcmp(line_at(2),
           "clk: sync ok epoch=1798441440 mono_ms=5250") == 0,
           "S3: sync ok line");
    expect(out.ren == (uint32_t)CLK_REN_SYNC, "S3: band repaint requested");
    expect(out.act == 0, "S3: no radio action yet (after paint)");
    expect(C.state == CLK_ST_VALID && C.tries == 0, "S3: VALID");

    clk_sm_display(&C, 5300, &hh, &mm, &valid, &batt);
    expect(valid && hh == 15 && mm == 4, "S3: display 15:04");

    out_reset(&out);
    clk_sm_painted_sync(&C, 9, &out);
    expect(out.act == (uint32_t)CLK_ACT_RADIO_OFF_LOG &&
           strcmp(out.radio_off_reason, "synced") == 0,
           "S3: radio off synced after paint");
    clk_sm_radio_off_done(&C, 92);
    static const char *const want[] = {
        "clk: paint reason=enter zone=frame ms=40",
        "clk: sync start",
        "clk: sync ok epoch=1798441440 mono_ms=5250",
        "clk: paint reason=sync zone=band ms=9",
        "clk: radio off reason=synced ms=92",
    };
    expect_seq("S3 sequence", want, 5);

    /* due_ms = mono_ms + 60000 (epoch % 60 == 0) = 65250 */
    expect(C.due_ms == 65250u, "S3: due_ms = 65250");
    out_reset(&out);
    clk_sm_tick(&C, 65249, &e, &out);
    expect(out.ren == 0, "S3: no tick before due");
    out_reset(&out);
    clk_sm_tick(&C, 65250, &e, &out);
    expect(out.ren == (uint32_t)CLK_REN_TICK, "S3: tick at due");
    clk_sm_tick_painted(&C, 65270, 65270);
    expect(strcmp(line_at(s_nlines - 1),
                  "clk: tick local=15:05 due_ms=65250 done_ms=65270") == 0,
           "S3: tick line");
    expect(C.due_ms == 125250u, "S3: next due +60000");

    /* ---- leave and re-enter while fresh (S2) ---- */
    lines_reset();
    out_reset(&out);
    clk_sm_leave(&C, 70000, &out);
    expect(out.act == 0 && s_nlines == 0, "S2: leave from VALID silent");
    expect(C.state == CLK_ST_VALID, "S2: VALID kept across leave");

    out_reset(&out);
    clk_sm_enter(&C, 70000, true);
    clk_sm_display(&C, 70000, &hh, &mm, &valid, &batt);
    expect(valid && hh == 15 && mm == 5, "S2: first frame HH:MM (fresh)");
    out_reset(&out);
    clk_sm_painted_enter(&C, 70000, 8, &out);
    static const char *const want2[] = {
        "clk: paint reason=enter zone=frame ms=8",
        "clk: sync skip why=fresh",
    };
    expect_seq("S2 sequence", want2, 2);
    expect(out.act == 0, "S2: no radio action");
    clk_sm_leave(&C, 71000, &out);

    /* ---- S10: >= 24 h later the old value must not show ---- */
    uint32_t late = 70000u + 86400u * 1000u;
    lines_reset();
    out_reset(&out);
    clk_sm_enter(&C, late, true);
    clk_sm_batt_enter(&C, late, 70);
    clk_sm_display(&C, late, &hh, &mm, &valid, &batt);
    expect(!valid, "S10: >= 24 h stale -> first frame --:--");
    expect(C.state == CLK_ST_SYNCING, "S10: drops to SYNCING before paint");
    out_reset(&out);
    clk_sm_painted_enter(&C, late, 10, &out);
    static const char *const want3[] = {
        "clk: paint reason=enter zone=frame ms=10",
        "clk: sync start",
    };
    expect_seq("S10 sequence", want3, 2);
    expect(out.act == (uint32_t)CLK_ACT_RADIO_ON, "S10: radio on");
}

/* -------------------- AC-10 failures, retries, giveup -------------------- */

static void test_s4_timeouts_giveup(void)
{
    clk_out_t out;
    ctx_reset();
    enter_and_start(1000, &out);

    clk_events_t e = ev_none();
    uint32_t t = 1000;
    /* attempt 1: guard fires exactly at +15000 */
    out_reset(&out);
    clk_sm_tick(&C, t + 14999, &e, &out);
    expect(out.act == 0, "S4: no fail before 15 s");
    out_reset(&out);
    clk_sm_tick(&C, t + 15000, &e, &out);
    expect(strcmp(line_at(s_nlines - 1),
                  "clk: sync fail reason=timeout ms=15000") == 0,
           "S4: fail timeout ms=15000");
    expect(out.act == (uint32_t)CLK_ACT_RADIO_STOP, "S4: silent teardown");
    expect(C.phase == CLK_PH_RETRY && C.tries == 1, "S4: retry-wait tries=1");
    uint32_t fail1 = t + 15000;

    /* retry wait: exactly 60 s from the fail line */
    out_reset(&out);
    clk_sm_tick(&C, fail1 + 59999, &e, &out);
    expect(out.act == 0 && C.phase == CLK_PH_RETRY, "S4: retry waits 60 s");
    out_reset(&out);
    clk_sm_tick(&C, fail1 + 60000, &e, &out);
    expect(strcmp(line_at(s_nlines - 1), "clk: sync start") == 0,
           "S4: attempt 2 starts");
    expect(out.act == (uint32_t)CLK_ACT_RADIO_ON && C.phase == CLK_PH_INFLIGHT,
           "S4: attempt 2 radio on");
    uint32_t t2 = fail1 + 60000;

    out_reset(&out);
    clk_sm_tick(&C, t2 + 15000, &e, &out);
    expect(C.tries == 2 && C.phase == CLK_PH_RETRY, "S4: attempt 2 timeout");
    uint32_t t3 = t2 + 15000 + 60000;
    out_reset(&out);
    clk_sm_tick(&C, t3, &e, &out);
    expect(out.act == (uint32_t)CLK_ACT_RADIO_ON, "S4: attempt 3 starts");
    out_reset(&out);
    clk_sm_tick(&C, t3 + 15000, &e, &out);
    expect(C.state == CLK_ST_NONE && C.none_why == CLK_NONE_GIVEUP,
           "S4: giveup -> NONE/giveup");
    expect(out.act == ((uint32_t)CLK_ACT_RADIO_STOP | (uint32_t)CLK_ACT_RADIO_OFF_LOG) &&
           strcmp(out.radio_off_reason, "giveup") == 0,
           "S4: giveup radio off requested");
    expect(strcmp(line_at(s_nlines - 1), "clk: sync giveup tries=3") == 0,
           "S4: giveup line");
    clk_sm_radio_off_done(&C, 0);
    expect(strcmp(line_at(s_nlines - 1),
                  "clk: radio off reason=giveup ms=0") == 0,
           "S4: radio off giveup line");
    expect(lines_count("clk: sync start") == 3, "S4: 3 starts");
    expect(lines_count("clk: sync fail reason=timeout") == 3, "S4: 3 fails");
    /* total: 3*15 + 2*60 = 165 s from first start */
    expect(t3 + 15000 - 1000 == 165000u, "S4: 165 s total window");
    /* after giveup: no more clk: lines until leave */
    lines_reset();
    out_reset(&out);
    for (uint32_t k = 1; k <= 20; k++) {
        clk_sm_tick(&C, t3 + 15000 + k * 5000, &e, &out);
    }
    expect(s_nlines == 0 && out.act == 0, "S4: silent after giveup");
    expect(clk_sm_seam_epoch_check(&C) == 2, "S4: seam -> giveup");
    /* re-enter restarts the 3 tries */
    out_reset(&out);
    clk_sm_leave(&C, t3 + 200000, &out);
    out_reset(&out);
    enter_and_start(t3 + 210000, &out);
    expect(C.tries == 0 && C.phase == CLK_PH_INFLIGHT &&
           out.act == (uint32_t)CLK_ACT_RADIO_ON, "S4: re-enter retries 3");
}

static void test_s5_second_attempt_ok_and_disc(void)
{
    clk_out_t out;
    ctx_reset();
    enter_and_start(1000, &out);
    /* wrong password: disconnect reason 202 at +700 ms */
    clk_events_t e = ev_none();
    e.disc = true;
    e.disc_reason = 202;
    out_reset(&out);
    clk_sm_tick(&C, 1700, &e, &out);
    expect(strcmp(line_at(s_nlines - 1),
                  "clk: sync fail reason=202 ms=700") == 0,
           "S5: fail 202 ms=700");
    expect(C.phase == CLK_PH_RETRY && C.tries == 1, "S5: retry-wait");
    /* reason whitelist mapping */
    static const struct { int code; const char *s; } rm[] = {
        { 201, "201" }, { 15, "15" }, { 204, "204" }, { 2, "2" },
        { 999, "other" },
    };
    for (size_t i = 0; i < sizeof(rm) / sizeof(rm[0]); i++) {
        ctx_reset();
        enter_and_start(100, &out);
        e = ev_none();
        e.disc = true;
        e.disc_reason = rm[i].code;
        out_reset(&out);
        clk_sm_tick(&C, 200, &e, &out);
        char want[64];
        snprintf(want, sizeof(want), "clk: sync fail reason=%s ms=100",
                 rm[i].s);
        expect(strcmp(line_at(s_nlines - 1), want) == 0,
               "reason mapping table");
    }
    /* attempt 2 succeeds */
    ctx_reset();
    enter_and_start(1000, &out);
    e = ev_none();
    e.disc = true;
    e.disc_reason = 202;
    clk_sm_tick(&C, 1700, &e, &out);
    uint32_t t2 = 1700 + 60000;
    out_reset(&out);
    clk_sm_tick(&C, t2, &e, &out);
    expect(out.act == (uint32_t)CLK_ACT_RADIO_ON, "S5: retry starts");
    /* tick with no event yet */
    e = ev_none();
    out_reset(&out);
    clk_sm_tick(&C, t2 + 3000, &e, &out);
    e = ev_time(E_1504 + 5, 0, (int64_t)(t2 + 3500) * 1000);
    out_reset(&out);
    clk_sm_tick(&C, t2 + 3500, &e, &out);
    expect(C.state == CLK_ST_VALID && C.tries == 0, "S5: attempt 2 ok");
    expect(out.ren == (uint32_t)CLK_REN_SYNC, "S5: sync repaint");
}

static void test_s8_real_badtime(void)
{
    clk_out_t out;
    ctx_reset();
    enter_and_start(1000, &out);
    clk_events_t e = ev_time(1577836799u, 0, (int64_t)2000 * 1000);
    out_reset(&out);
    clk_sm_tick(&C, 2000, &e, &out);
    expect(strcmp(line_at(s_nlines - 1),
                  "clk: sync fail reason=badtime ms=1000") == 0,
           "S8: badtime fail");
    expect(C.state == CLK_ST_SYNCING && C.phase == CLK_PH_RETRY,
           "S8: retry after badtime");
    expect(!lines_has("clk: sync ok"), "S8: no sync ok on badtime");
    /* threshold itself is valid (inclusive) */
    ctx_reset();
    enter_and_start(1000, &out);
    e = ev_time(1577836800u, 0, (int64_t)2000 * 1000);
    out_reset(&out);
    clk_sm_tick(&C, 2000, &e, &out);
    expect(C.state == CLK_ST_VALID, "S8: epoch == threshold accepted");
}

/* --------------------- AC-9 leave while syncing -------------------------- */

static void test_leave_home(void)
{
    clk_out_t out;
    /* in-flight */
    ctx_reset();
    enter_and_start(1000, &out);
    lines_reset();
    out_reset(&out);
    bool r = clk_sm_leave(&C, 5000, &out);
    expect(r && out.act == (uint32_t)CLK_ACT_RADIO_OFF_LOG &&
           strcmp(out.radio_off_reason, "home") == 0,
           "AC-9: leave in-flight -> radio off home");
    clk_sm_radio_off_done(&C, 92);
    expect(strcmp(line_at(0), "clk: radio off reason=home ms=92") == 0,
           "AC-9: home line");
    expect(C.state == CLK_ST_NONE && C.tries == 0, "AC-9: NONE after leave");
    /* nothing further */
    lines_reset();
    out_reset(&out);
    clk_sm_tick(&C, 50000, NULL, &out);
    expect(s_nlines == 0 && out.act == 0, "AC-9: silent after leave");
    /* re-enter starts again (tries reset) */
    out_reset(&out);
    clk_sm_enter(&C, 60000, true);
    clk_sm_painted_enter(&C, 60000, 0, &out);
    expect(out.act == (uint32_t)CLK_ACT_RADIO_ON && C.tries == 0,
           "AC-9: re-enter restarts");

    /* retry-wait: radio already down -> short ms, same line */
    ctx_reset();
    enter_and_start(1000, &out);
    clk_events_t e = ev_none();
    e.disc = true;
    e.disc_reason = 202;
    clk_sm_tick(&C, 1700, &e, &out);
    expect(C.phase == CLK_PH_RETRY, "AC-9: retry-wait");
    lines_reset();
    out_reset(&out);
    r = clk_sm_leave(&C, 30000, &out);
    expect(r && out.act == (uint32_t)CLK_ACT_RADIO_OFF_LOG,
           "AC-9: leave retry-wait -> home line");
    clk_sm_radio_off_done(&C, 0);
    expect(strcmp(line_at(0), "clk: radio off reason=home ms=0") == 0,
           "AC-9: retry-wait home ms short");
}

/* --------------------- v0.6 AC-17 leave because OFF ---------------------- */

static void test_leave_off(void)
{
    clk_out_t out;
    clk_events_t e = ev_none();

    /* in-flight -> radio off reason=off */
    ctx_reset();
    enter_and_start(1000, &out);
    lines_reset();
    out_reset(&out);
    bool r = clk_sm_leave_reason(&C, 5000, "off", &out);
    expect(r && out.act == (uint32_t)CLK_ACT_RADIO_OFF_LOG &&
           strcmp(out.radio_off_reason, "off") == 0,
           "AC-17: OFF leave in-flight -> radio off off");
    clk_sm_radio_off_done(&C, 92);
    expect(strcmp(line_at(0), "clk: radio off reason=off ms=92") == 0,
           "AC-17: off line");
    lines_reset();
    out_reset(&out);
    clk_sm_tick(&C, 50000, &e, &out);
    expect(s_nlines == 0 && out.act == 0, "AC-17: silent after off leave");

    /* retry-wait -> reason=off with short ms */
    ctx_reset();
    enter_and_start(1000, &out);
    e = ev_none();
    e.disc = true;
    e.disc_reason = 202;
    clk_sm_tick(&C, 1700, &e, &out);
    expect(C.phase == CLK_PH_RETRY, "AC-17: retry-wait");
    lines_reset();
    out_reset(&out);
    r = clk_sm_leave_reason(&C, 30000, "off", &out);
    expect(r && out.act == (uint32_t)CLK_ACT_RADIO_OFF_LOG &&
           strcmp(out.radio_off_reason, "off") == 0,
           "AC-17: OFF leave retry-wait -> radio off off");
    clk_sm_radio_off_done(&C, 0);
    expect(strcmp(line_at(0), "clk: radio off reason=off ms=0") == 0,
           "AC-17: retry-wait off ms short");

    /* no creds (nosrc): no radio -> 0 clk lines */
    ctx_reset();
    clk_sm_enter(&C, 1000, false);
    clk_sm_batt_enter(&C, 1000, 70);
    out_reset(&out);
    clk_sm_painted_enter(&C, 1000, 12, &out);
    lines_reset();
    out_reset(&out);
    r = clk_sm_leave_reason(&C, 5000, "off", &out);
    expect(!r && s_nlines == 0 && out.act == 0,
           "AC-17: OFF leave nosrc -> 0 clk lines");

    /* already synced (VALID, radio closed) -> 0 clk lines */
    ctx_reset();
    clk_sm_enter(&C, 1000, true);
    clk_sm_batt_enter(&C, 1000, 70);
    out_reset(&out);
    clk_sm_painted_enter(&C, 1000, 40, &out);
    e = ev_time(E_1504, 250000, (int64_t)5250 * 1000 + 250000);
    out_reset(&out);
    clk_sm_tick(&C, 5300, &e, &out);
    expect(C.state == CLK_ST_VALID, "AC-17: synced (VALID)");
    lines_reset();
    out_reset(&out);
    r = clk_sm_leave_reason(&C, 9000, "off", &out);
    expect(!r && s_nlines == 0 && out.act == 0,
           "AC-17: OFF leave synced -> 0 clk lines");
}

/* ------------------ §5.3 seam clk# epoch x state matrix ------------------ */

static void test_seam_epoch_matrix(void)
{
    clk_out_t out;
    clk_events_t e = ev_none();

    /* S11 from CLK_VALID */
    ctx_reset();
    enter_and_start(1000, &out);
    e = ev_time(E_1504, 0, 5000 * 1000);
    clk_sm_tick(&C, 5000, &e, &out);
    clk_sm_painted_sync(&C, 5, &out);
    clk_sm_radio_off_done(&C, 0);
    lines_reset();
    expect(clk_sm_seam_epoch_check(&C) == 0, "S11/VALID: accepted");
    expect(!clk_sm_seam_epoch_aborts(&C), "S11/VALID: no abort");
    out_reset(&out);
    clk_sm_seam_epoch_apply(&C, 9000, E_1504 + 3600, &out);
    expect(strcmp(line_at(0),
                  "clk: sync ok epoch=1798445040 mono_ms=9000") == 0,
           "S11/VALID: sync ok with mono_ms=now");
    expect(out.ren == (uint32_t)CLK_REN_SYNC && out.act == 0,
           "S11/VALID: band repaint, no radio");
    clk_sm_painted_sync(&C, 6, &out);
    expect(out.act == 0, "S11: no radio off line");
    expect(lines_count("clk: sync start") == 0, "S11: no sync start");
    expect(C.state == CLK_ST_VALID && C.tries == 0, "S11/VALID: VALID");
    /* due recomputed from the new epoch (epoch%60 == 0 -> +60 s) */
    expect(C.due_ms == 69000u, "S11: due recomputed");

    /* S12: CLK_VALID + < threshold: single injection, no side effects */
    lines_reset();
    out_reset(&out);
    C.tries = 2;                /* prove tries is untouched */
    uint32_t due_before = C.due_ms;
    uint32_t epoch_before = C.epoch_s;
    clk_sm_seam_epoch_apply(&C, 12000, 1000u, &out);
    static const char *const want_s12[] = {
        "clk: sync start",
        "clk: sync fail reason=badtime ms=0",
    };
    expect_seq("S12 sequence", want_s12, 2);
    expect(out.act == 0 && out.ren == 0, "S12: no actions");
    expect(C.state == CLK_ST_VALID && C.tries == 2 &&
           C.epoch_s == epoch_before && C.due_ms == due_before,
           "S12: state untouched");
    expect(C.phase == CLK_PH_IDLE, "S12: no retry scheduled");
    C.tries = 0;

    /* S11 from CLK_SYNCING in-flight: abort predicate + no ending line */
    ctx_reset();
    enter_and_start(1000, &out);
    lines_reset();
    expect(clk_sm_seam_epoch_check(&C) == 0, "S11/in-flight: accepted");
    expect(clk_sm_seam_epoch_aborts(&C), "S11/in-flight: abort required");
    out_reset(&out);
    clk_sm_seam_epoch_apply(&C, 4000, E_1504, &out);
    expect(strcmp(line_at(0), "clk: sync ok epoch=1798441440 mono_ms=4000") == 0,
           "S11/in-flight: sync ok after silent abort");
    expect(out.act == 0 && out.ren == (uint32_t)CLK_REN_SYNC,
           "S11/in-flight: no radio action");
    expect(!lines_has("clk: sync fail"), "S11/in-flight: no fail line");
    expect(C.state == CLK_ST_VALID && C.tries == 0, "S11/in-flight: VALID");
    expect(C.phase == CLK_PH_IDLE, "S11/in-flight: timers cancelled");
    /* the old in-flight guard must not fire after the abort */
    lines_reset();
    out_reset(&out);
    clk_sm_tick(&C, 20000, &e, &out);
    expect(s_nlines == 0 && out.act == 0, "S11: aborted guard silent");
    /* late SNTP answer after abort is ignored */
    e = ev_time(E_1504, 0, 21000 * 1000);
    clk_sm_tick(&C, 21000, &e, &out);
    expect(s_nlines == 0, "S11: late got_time ignored");

    /* S11 from retry-wait */
    ctx_reset();
    enter_and_start(1000, &out);
    e = ev_none();
    e.disc = true;
    e.disc_reason = 2;
    clk_sm_tick(&C, 2000, &e, &out);
    expect(C.phase == CLK_PH_RETRY, "S11/retry: retry-wait");
    lines_reset();
    expect(!clk_sm_seam_epoch_aborts(&C), "S11/retry: no abort needed");
    out_reset(&out);
    clk_sm_seam_epoch_apply(&C, 5000, E_1504, &out);
    expect(C.state == CLK_ST_VALID && C.tries == 0 &&
           C.phase == CLK_PH_IDLE, "S11/retry: retry cancelled, VALID");
    expect(out.act == 0, "S11/retry: no radio off");
    /* the retry timer no longer fires */
    lines_reset();
    clk_sm_tick(&C, 100000, &e, &out);
    expect(!lines_has("clk: sync start"), "S11/retry: no retry start");

    /* S13a: in-flight, < threshold, tries 0 -> 1, retry-wait 60 s */
    ctx_reset();
    enter_and_start(1000, &out);
    lines_reset();
    expect(clk_sm_seam_epoch_aborts(&C), "S13a: abort required");
    out_reset(&out);
    clk_sm_seam_epoch_apply(&C, 3000, 1000u, &out);
    static const char *const want_s13[] = {
        "clk: sync start",
        "clk: sync fail reason=badtime ms=0",
    };
    expect_seq("S13a sequence", want_s13, 2);
    expect(C.state == CLK_ST_SYNCING && C.phase == CLK_PH_RETRY &&
           C.tries == 1, "S13a: retry-wait tries=1");
    expect(out.act == 0, "S13a: no radio off, no STA open");
    e = ev_none();
    out_reset(&out);
    clk_sm_tick(&C, 3000 + 59999, &e, &out);
    expect(out.act == 0, "S13a: waits 60 s");
    out_reset(&out);
    clk_sm_tick(&C, 3000 + 60000, &e, &out);
    expect(out.act == (uint32_t)CLK_ACT_RADIO_ON &&
           strcmp(line_at(s_nlines - 1), "clk: sync start") == 0,
           "S13a: next attempt takes the real path");
    expect(C.tries == 1, "S13a: real attempt does not bump tries");

    /* S13b: retry-wait with tries=2 -> < threshold -> giveup immediately */
    ctx_reset();
    enter_and_start(1000, &out);
    e = ev_none();
    e.disc = true;
    e.disc_reason = 202;
    clk_sm_tick(&C, 2000, &e, &out);            /* tries 1, retry */
    clk_sm_tick(&C, 62000, &e, &out);           /* attempt 2 starts */
    e.disc = true;
    e.disc_reason = 202;
    clk_sm_tick(&C, 63000, &e, &out);           /* tries 2, retry */
    expect(C.tries == 2 && C.phase == CLK_PH_RETRY, "S13b: setup tries=2");
    lines_reset();
    out_reset(&out);
    clk_sm_seam_epoch_apply(&C, 70000, 1000u, &out);
    expect(C.state == CLK_ST_NONE && C.none_why == CLK_NONE_GIVEUP,
           "S13b: giveup -> NONE");
    expect(out.act == (uint32_t)CLK_ACT_RADIO_OFF_LOG &&
           strcmp(out.radio_off_reason, "giveup") == 0,
           "S13b: radio off giveup");
    expect(strcmp(line_at(2), "clk: sync giveup tries=3") == 0,
           "S13b: giveup line");
    clk_sm_radio_off_done(&C, 0);
    expect(strcmp(line_at(3), "clk: radio off reason=giveup ms=0") == 0,
           "S13b: radio off giveup line");
    expect(clk_sm_seam_epoch_check(&C) == 2, "S13b: later epoch refused");

    /* S13: in-flight tries=2 -> < threshold -> tries 3 -> giveup */
    ctx_reset();
    enter_and_start(1000, &out);
    C.tries = 2;
    lines_reset();
    out_reset(&out);
    clk_sm_seam_epoch_apply(&C, 3000, 1000u, &out);
    expect(C.state == CLK_ST_NONE && C.none_why == CLK_NONE_GIVEUP,
           "S13 in-flight tries=3 -> giveup");
    expect(out.act == (uint32_t)CLK_ACT_RADIO_OFF_LOG, "S13: radio off giveup");
}

/* ------------------------------ seam shift ------------------------------- */

static void test_seam_shift(void)
{
    clk_out_t out;
    clk_events_t e = ev_none();
    /* VALID: epoch += sec, last_ok -= sec, mono_ms same, due recomputed */
    ctx_reset();
    enter_and_start(1000, &out);
    e = ev_time(E_1504, 0, 5000 * 1000);
    clk_sm_tick(&C, 5000, &e, &out);
    clk_sm_painted_sync(&C, 5, &out);
    clk_sm_radio_off_done(&C, 0);
    uint32_t due0 = C.due_ms;
    expect(due0 == 65000u, "shift: due 65000 after 15:04:00 sync");
    lines_reset();
    out_reset(&out);
    clk_sm_seam_shift(&C, 10000, 3600, &out);       /* +1 h -> 16:04:00 */
    expect(C.epoch_s == E_1504 + 3600, "shift: epoch += sec");
    expect(C.last_ok_mono_ms == 5000 - 3600 * 1000, "shift: age += sec");
    expect(C.mono_ms == 5000, "shift: mono_ms unchanged");
    expect(out.ren == (uint32_t)CLK_REN_FLIP, "shift: band redraw, no log");
    expect(s_nlines == 0, "shift: no paint/tick lines");
    expect(C.due_ms == due0, "shift whole hours keeps the boundary");
    /* +30 s moves the minute boundary */
    out_reset(&out);
    clk_sm_seam_shift(&C, 10000, 30, &out);         /* 16:04:30 */
    expect(C.epoch_s == E_1504 + 3630, "shift: epoch += 30");
    expect(C.due_ms == 5000 + 30000, "shift: due recomputed (30 s later)");
    int hh, mm;
    bool valid;
    clk_sm_display(&C, 10000, &hh, &mm, &valid, NULL);
    expect(valid && hh == 16 && mm == 4, "shift: display follows the epoch");

    /* SYNCING in-flight: only epoch/last_ok/due; timers untouched */
    ctx_reset();
    enter_and_start(1000, &out);        /* in-flight since 1000, guard @16000 */
    C.epoch_s = 100000;
    C.mono_ms = 0;
    C.last_ok_mono_ms = 0;
    C.have_epoch = true;
    lines_reset();
    out_reset(&out);
    clk_sm_seam_shift(&C, 5000, 100, &out);
    expect(C.epoch_s == 100100 && C.last_ok_mono_ms == -100000,
           "shift/SYNCING: epoch and age moved");
    e = ev_none();
    expect(out.ren == 0 && out.act == 0, "shift/SYNCING: no redraw, no radio");
    expect(C.state == CLK_ST_SYNCING && C.phase == CLK_PH_INFLIGHT &&
           C.tries == 0, "shift/SYNCING: state, tries untouched");
    out_reset(&out);
    clk_sm_tick(&C, 16000, &e, &out);
    expect(strcmp(line_at(s_nlines - 1), "clk: sync fail reason=timeout ms=15000") == 0,
           "shift/SYNCING: guard timer untouched");

    /* NONE: no-op, ack rc=0 (rc is the seam layer's 0) */
    ctx_reset();
    clk_sm_enter(&C, 1000, false);
    clk_sm_painted_enter(&C, 1000, 5, &out);
    lines_reset();
    out_reset(&out);
    uint32_t ep = C.epoch_s;
    clk_sm_seam_shift(&C, 2000, 50, &out);
    expect(C.epoch_s == ep && out.ren == 0 && out.act == 0 && s_nlines == 0,
           "shift/NONE: no-op");
}

/* --------------------------- AC-17 battery row --------------------------- */

static void test_battery_l0(void)
{
    clk_out_t out;
    int hh, mm, batt;
    bool valid;

    /* periodic read sequence 70,70,71 -> exactly 1 redraw */
    ctx_reset();
    clk_sm_enter(&C, 1000, false);
    clk_sm_batt_enter(&C, 1000, 70);
    clk_sm_painted_enter(&C, 1000, 1, &out);
    clk_sm_display(&C, 1000, &hh, &mm, &valid, &batt);
    expect(batt == 70, "batt: enter read 70");
    expect(!clk_sm_batt_due(&C, 1999), "batt: not due before 1000 ms");
    expect(clk_sm_batt_due(&C, 2000), "batt: due at +1000 ms");
    out_reset(&out);
    clk_sm_batt_feed(&C, 2000, 70, &out);
    expect(out.ren == 0, "batt: 70 -> 70 no redraw");
    expect(!clk_sm_batt_due(&C, 2999), "batt: next read +1000 ms later");
    out_reset(&out);
    clk_sm_batt_feed(&C, 3000, 71, &out);
    expect(out.ren == (uint32_t)CLK_REN_BATT, "batt: 70 -> 71 redraw once");
    clk_sm_display(&C, 3000, &hh, &mm, &valid, &batt);
    expect(batt == 71, "batt: display 71");
    out_reset(&out);
    clk_sm_batt_feed(&C, 4000, 71, &out);
    expect(out.ren == 0, "batt: 71 -> 71 no redraw");
    clk_sm_leave(&C, 4500, &out);

    /* AC-17 soc mapping through the periodic read: -1 none, 0 legal, >100 */
    ctx_reset();
    clk_sm_enter(&C, 1000, false);
    clk_sm_batt_enter(&C, 1000, -1);
    clk_sm_painted_enter(&C, 1000, 1, &out);
    clk_sm_display(&C, 1000, &hh, &mm, &valid, &batt);
    expect(batt == -1, "batt: -1 -> none");
    out_reset(&out);
    clk_sm_batt_feed(&C, 2000, 0, &out);
    clk_sm_display(&C, 2000, &hh, &mm, &valid, &batt);
    expect(out.ren == (uint32_t)CLK_REN_BATT && batt == 0,
           "batt: 0 is a legal value (not none)");
    out_reset(&out);
    clk_sm_batt_feed(&C, 3000, 101, &out);
    clk_sm_display(&C, 3000, &hh, &mm, &valid, &batt);
    expect(out.ren == (uint32_t)CLK_REN_BATT && batt == 100, "batt: >100 -> 100");
    clk_sm_leave(&C, 3500, &out);

    /* seam latch: none -> periodic 70 does not override -> auto -> 70 % +
     * exactly one redraw (SDET v0.7 n-10) */
    ctx_reset();
    clk_sm_enter(&C, 1000, false);
    clk_sm_batt_enter(&C, 1000, 70);
    clk_sm_painted_enter(&C, 1000, 1, &out);
    out_reset(&out);
    clk_sm_seam_batt_set(&C, -1, &out);
    expect(out.ren == (uint32_t)CLK_REN_BATT, "batt seam none redraw");
    clk_sm_display(&C, 1000, &hh, &mm, &valid, &batt);
    expect(batt == -1, "batt seam: latched none");
    out_reset(&out);
    clk_sm_batt_feed(&C, 2000, 70, &out);
    expect(out.ren == 0, "batt latch: periodic read does not override");
    clk_sm_display(&C, 2000, &hh, &mm, &valid, &batt);
    expect(batt == -1, "batt latch: still none");
    out_reset(&out);
    clk_sm_seam_batt_auto(&C, &out);
    expect(out.ren == (uint32_t)CLK_REN_BATT, "batt auto: one redraw");
    clk_sm_display(&C, 2000, &hh, &mm, &valid, &batt);
    expect(batt == 70, "batt auto: shows last periodic read 70");
    out_reset(&out);
    clk_sm_seam_batt_auto(&C, &out);
    expect(out.ren == 0, "batt auto twice: no further redraw");
    /* latch 100 -> latch 100 again still redraws (immediate redraw rule) */
    out_reset(&out);
    clk_sm_seam_batt_set(&C, 100, &out);
    expect(out.ren == (uint32_t)CLK_REN_BATT, "batt seam 100 redraw");
    out_reset(&out);
    clk_sm_seam_batt_set(&C, 100, &out);
    expect(out.ren == (uint32_t)CLK_REN_BATT, "batt seam re-set redraws");
    /* leave releases the latch */
    clk_sm_leave(&C, 2500, &out);
    expect(C.batt_latch == false, "batt latch: released on leave");
}

/* -------------------- flipcap / shot (AC-4, AC-14) ----------------------- */

static void test_flipcap(void)
{
    clk_out_t out;
    clk_events_t e;
    ctx_reset();
    clk_sm_enter(&C, 1000, true);
    clk_sm_batt_enter(&C, 1000, 70);
    clk_sm_painted_enter(&C, 1000, 5, &out);
    e = ev_time(E_1504, 0, 2000 * 1000);           /* valid at mono 2000 */
    out_reset(&out);
    clk_sm_tick(&C, 2000, &e, &out);
    clk_sm_painted_sync(&C, 4, &out);
    clk_sm_radio_off_done(&C, 0);
    e = ev_none();

    clk_sm_seam_flipcap(&C, true);
    expect(C.flipcap_armed, "flipcap: armed");
    out_reset(&out);
    clk_sm_tick(&C, C.due_ms, &e, &out);
    expect(out.ren == (uint32_t)CLK_REN_TICK, "flipcap: tick due");
    expect(out.flipcap_capture && C.flipcap_capture,
           "flipcap: captures this tick's redraw");
    clk_sm_tick_painted(&C, C.due_ms, C.due_ms + 22);
    expect(!C.flipcap_armed && !C.flipcap_capture, "flipcap: auto disarm");
    /* next minute is not captured */
    out_reset(&out);
    clk_sm_tick(&C, C.due_ms, &e, &out);
    expect(out.ren == (uint32_t)CLK_REN_TICK && !out.flipcap_capture,
           "flipcap: only one capture");

    /* a sync ok in the same iteration voids the window; next minute retries */
    clk_sm_seam_flipcap(&C, true);
    out_reset(&out);
    clk_sm_seam_epoch_apply(&C, 30000, E_1504 + 100, &out);  /* S11: ren SYNC */
    expect((out.ren & CLK_REN_SYNC) != 0, "flipcap: sync repaint present");
    out_reset(&out);
    clk_sm_tick(&C, C.due_ms, &e, &out);
    if ((out.ren & CLK_REN_SYNC) != 0) {
        expect(!out.flipcap_capture, "flipcap: sync in window voids capture");
    } else {
        expect(out.flipcap_capture, "flipcap: clean tick captured");
        clk_sm_tick_painted(&C, C.due_ms, C.due_ms);
    }
    /* seam flipcap 0 disarms */
    clk_sm_seam_flipcap(&C, true);
    clk_sm_seam_flipcap(&C, false);
    expect(!C.flipcap_armed, "flipcap 0: disarmed");
    /* leave disarms */
    clk_sm_seam_flipcap(&C, true);
    clk_sm_leave(&C, 50000, &out);
    expect(!C.flipcap_armed, "flipcap: leave disarms");
}

/* Device regression 2026-12-28 (RAK-15 Run B1, clktest a3fa056):
 * main loop painted the enter frame (77 ms) so clk_sm_painted_enter()
 * stamped start_mono = now+77, then the SAME iteration called
 * clk_sm_tick() with the pre-paint `now`: (uint32_t)(now - start_mono)
 * wrapped to 2^32-79 and the 15 s guard fired at once ->
 *   clk: sync fail reason=timeout ms=4294967217
 * The guard must never turn a negative delta into a timeout. */
static void test_stale_now_no_false_timeout(void)
{
    clk_out_t out;
    ctx_reset();
    clk_sm_enter(&C, 1000, true);
    clk_sm_batt_enter(&C, 1000, 70);
    out_reset(&out);
    clk_sm_painted_enter(&C, 1077, 77, &out);   /* paint took 77 ms */
    expect(C.phase == CLK_PH_INFLIGHT && C.start_mono == 1077,
           "stale: start_mono is the post-paint stamp");
    out_reset(&out);
    clk_events_t e = ev_none();
    clk_sm_tick(&C, 1000, &e, &out);            /* stale now < start_mono */
    expect(C.phase == CLK_PH_INFLIGHT && C.tries == 0 && out.act == 0,
           "stale: negative now-start_mono is not a timeout");
    expect(!lines_has("clk: sync fail"), "stale: no fail line yet");
    /* the real guard still fires at start_mono + 15 s */
    out_reset(&out);
    clk_sm_tick(&C, 1077 + 15000, &e, &out);
    expect(C.phase == CLK_PH_RETRY && C.tries == 1,
           "stale: real timeout at 15 s");
    expect(lines_count("clk: sync fail reason=timeout ms=15000") == 1,
           "stale: ms=15000 (not 2^32-79)");
}

int main(void)
{
    test_tz();
    test_s1_nosrc();
    test_s3_sync_ok_fresh_and_stale();
    test_s4_timeouts_giveup();
    test_s5_second_attempt_ok_and_disc();
    test_s8_real_badtime();
    test_leave_home();
    test_leave_off();
    test_seam_epoch_matrix();
    test_seam_shift();
    test_battery_l0();
    test_flipcap();
    test_stale_now_no_false_timeout();
    if (s_fails != 0) {
        printf("test_clk_sm: FAIL (%d)\n", s_fails);
        return 1;
    }
    printf("test_clk_sm: PASS\n");
    return 0;
}
