/* test_wifi_sm.c - L0 host test for the WIFISET-V1 pure logic.
 *
 * Covers (SPEC v0.5.3): the WF_* state machine (states, keys, timers,
 * 300 s AP window, 20 s STA guard, 10 s WF_OK countdown), the AP password
 * generator, wf_pw_h (SHA-256 first 8 hex), the QR payload builder and the
 * vendored qrcodegen wrapper (41 B -> v3 29x29, pinned against the §11
 * host matrix), the reason -> screen table (§4.7), the `wf:` log contract
 * of §4.5 (shape table + canonical sequences S1..S4) and the secret
 * non-disclosure rule (no log line ever contains the AP password or the
 * home password).  Pure logic only: fake clock, deterministic RNG, log
 * sink.  No ESP-IDF, no renderer.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "wifi_qr.h"
#include "wifi_sm.h"

#define MAX_LOGS 512
static char s_logs[MAX_LOGS][140];
static int s_nlogs;
static int s_fails;
static uint32_t s_rng_state = 0x12345678u;
static wf_ctx_t s_c;

static void t_log(void *user, const char *line)
{
    (void)user;
    if (s_nlogs < MAX_LOGS) {
        snprintf(s_logs[s_nlogs], sizeof(s_logs[0]), "%s", line);
        s_nlogs++;
    }
}

static void t_rng(void *user, uint8_t *out, size_t n)
{
    (void)user;
    for (size_t i = 0; i < n; i++) {
        s_rng_state ^= s_rng_state << 13;
        s_rng_state ^= s_rng_state >> 17;
        s_rng_state ^= s_rng_state << 5;
        out[i] = (uint8_t)(s_rng_state >> 24);
    }
}

static void expect(int ok, const char *what)
{
    if (!ok) {
        printf("FAIL %s\n", what);
        s_fails++;
    }
}

static void fresh(void)
{
    s_nlogs = 0;
    wf_io_t io = { t_log, NULL, t_rng, NULL };
    wf_init(&s_c, &io);
    expect(wf_set_ap_ssid(&s_c, "AIPassport-1A2B"), "ap ssid accepted");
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

static void expect_log(int i, const char *want, const char *what)
{
    if (i >= s_nlogs || strcmp(s_logs[i], want) != 0) {
        printf("FAIL %s: log[%d]='%s' want '%s'\n", what, i,
               (i < s_nlogs) ? s_logs[i] : "<none>", want);
        s_fails++;
    }
}

/* drive a fresh context from boot to WF_JOIN (after a valid POST) */
static uint32_t drive_to_join(uint32_t t)
{
    fresh();
    wf_boot_load(&s_c, false, NULL, 0);
    wf_enter(&s_c, t);
    wf_ap_started(&s_c, t + 100, 1);
    (void)wf_take_acts(&s_c);
    wf_log_route(&s_c, "/", 200);
    wf_log_route(&s_c, "/wifi", 200);
    wf_log_form_post(&s_c, 9, 12);
    wf_form_post(&s_c, "test-ssid", 9, "testpass1234", 12);
    wf_sta_connect(&s_c, t + 1000);
    return t + 1000;
}

/* ---------------- §4.5 log contract shape table (AC-13 regex) ----------- */

static int all_digits(const char *s)
{
    if (*s == '\0') {
        return 0;
    }
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9') {
            return 0;
        }
    }
    return 1;
}

static int all_hex8(const char *s)
{
    if (strlen(s) != 8) {
        return 0;
    }
    for (; *s != '\0'; s++) {
        if (!((*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

static int is_word_in(const char *s, const char *const *set, int n)
{
    for (int i = 0; i < n; i++) {
        if (strcmp(s, set[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int log_line_ok(const char *line)
{
    unsigned a, b, c, d, e;
    char s1[40], s2[40];
    if (strncmp(line, "wf: ", 4) != 0) {
        return 0;
    }
    const char *p = line + 4;
    if (sscanf(p, "nvs load has=%u", &a) == 1) {
        return a <= 1;
    }
    if (sscanf(p, "ap start ssid_len=%u pw_len=%u ch=%u pw_h=%39s", &a, &b,
               &c, s1) == 4) {
        return a >= 1 && a <= 16 && b == 8 && c == 1 && all_hex8(s1);
    }
    if (sscanf(p, "qr draw ms=%u", &a) == 1) {
        return 1;
    }
    if (sscanf(p, "heap ap=%u httpd=%u qr=%u free=%u min=%u", &a, &b, &c, &d,
               &e) == 5) {
        return 1;
    }
    if (sscanf(p, "client connected cur=%u", &a) == 1) {
        return 1;
    }
    if (sscanf(p, "client disconnected cur=%u", &a) == 1) {
        return 1;
    }
    if (sscanf(p, "http route=%39s resp=%u", s1, &a) == 2) {
        return s1[0] == '/' && a >= 100 && a <= 599;
    }
    if (sscanf(p, "form post ssid_len=%u pw_len=%u", &a, &b) == 2) {
        return a >= 1 && a <= 32 && b >= 1 && b <= 64;
    }
    if (sscanf(p, "form bad reason=%39s", s1) == 1) {
        static const char *const r[] = { "empty_ssid", "long_ssid", "long_pass",
                                         "empty_pass" };
        return is_word_in(s1, r, 4);
    }
    if (strcmp(p, "nvs write fail") == 0) {
        return 1;
    }
    if (sscanf(p, "sta connect ssid_len=%u", &a) == 1) {
        return a >= 1 && a <= 32;
    }
    if (sscanf(p, "sta ok ip=%39s", s1) == 1) {
        unsigned q1, q2, q3, q4;
        char extra;
        return sscanf(s1, "%u.%u.%u.%u%c", &q1, &q2, &q3, &q4, &extra) == 4 &&
               q1 <= 255 && q2 <= 255 && q3 <= 255 && q4 <= 255;
    }
    if (sscanf(p, "sta fail reason=%39s", s1) == 1) {
        static const char *const r[] = { "15", "201", "202", "204", "2",
                                         "timeout", "other" };
        return is_word_in(s1, r, 7);
    }
    if (strcmp(p, "ap timeout ms=300000") == 0) {
        return 1;
    }
    if (strcmp(p, "ap stop") == 0) {
        return 1;
    }
    if (sscanf(p, "ap restart reason=%39s", s1) == 1) {
        static const char *const r[] = { "retry", "reset" };
        return is_word_in(s1, r, 2);
    }
    if (sscanf(p, "key ignored state=%39s key=%39s", s1, s2) == 2) {
        static const char *const st[] = { "WF_AP", "WF_WAIT", "WF_JOIN",
                                          "WF_OK", "WF_DONE", "WF_FAIL",
                                          "WF_TIMEOUT" };
        static const char *const k[] = { "ok", "up", "down" };
        return is_word_in(s1, st, 7) && is_word_in(s2, k, 3);
    }
    if (strcmp(p, "ok skip") == 0) {
        return 1;
    }
    if (strcmp(p, "radio off") == 0) {
        return 1;
    }
    if (sscanf(p, "heap pre=%u:%u post=%u:%u min=%u", &a, &b, &c, &d, &e) == 5) {
        return 1;
    }
    return 0;
}

static void check_all_logs(void)
{
    for (int i = 0; i < s_nlogs; i++) {
        if (!log_line_ok(s_logs[i])) {
            printf("FAIL log contract shape: [%d] '%s'\n", i, s_logs[i]);
            s_fails++;
        }
        /* AC-5 / AC-13: the AP password and the home password never appear */
        if (s_c.ap_pass[0] != '\0' && strstr(s_logs[i], s_c.ap_pass) != NULL) {
            printf("FAIL AP password leaked in log[%d] '%s'\n", i, s_logs[i]);
            s_fails++;
        }
        if (s_c.pass[0] != '\0' && strstr(s_logs[i], s_c.pass) != NULL) {
            printf("FAIL home password leaked in log[%d] '%s'\n", i, s_logs[i]);
            s_fails++;
        }
    }
    (void)all_digits;
}

/* ------------------------------ tests ------------------------------------ */

static void test_sha256_and_pw_h(void)
{
    char hex[65];
    wf_sha256_hex((const uint8_t *)"abc", 3, hex);
    expect(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
           "sha256(abc) known vector");
    wf_sha256_hex((const uint8_t *)"", 0, hex);
    expect(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
           "sha256('') known vector");
    char h[WF_PW_H_LEN + 1];
    wf_pw_h("Ab3dE9f2", h);
    expect(strcmp(h, "e81f2231") == 0, "pw_h(Ab3dE9f2) = first 8 hex");
}

static void test_pass_gen(void)
{
    static const char SET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
    char seen[1000][9];
    int dup = 0;
    s_rng_state = 0xC0FFEE01u;
    for (int i = 0; i < 1000; i++) {
        wf_ctx_t c;
        wf_io_t io = { t_log, NULL, t_rng, NULL };
        wf_init(&c, &io);
        wf_gen_pass(&c);
        if (strlen(c.ap_pass) != 8) {
            expect(0, "pass length 8");
            break;
        }
        for (int k = 0; k < 8; k++) {
            if (strchr(SET, c.ap_pass[k]) == NULL) {
                expect(0, "pass charset [A-Za-z0-9]");
            }
        }
        for (int j = 0; j < i; j++) {
            if (strcmp(seen[j], c.ap_pass) == 0) {
                dup++;
            }
        }
        memcpy(seen[i], c.ap_pass, 9);
    }
    expect(dup == 0, "1000 passwords all distinct");

    /* restart never repeats the previous password or pw_h */
    fresh();
    wf_gen_pass(&s_c);
    char h1[9];
    wf_pw_h(s_c.ap_pass, h1);
    for (int i = 0; i < 200; i++) {
        char prev[9], hp[9];
        memcpy(prev, s_c.ap_pass, 9);
        wf_pw_h(prev, hp);
        wf_gen_pass(&s_c);
        expect(strcmp(prev, s_c.ap_pass) != 0, "regenerated password differs");
        char h2[9];
        wf_pw_h(s_c.ap_pass, h2);
        expect(strcmp(hp, h2) != 0, "regenerated pw_h differs");
    }
}

static void test_ap_ssid(void)
{
    wf_ctx_t c;
    wf_io_t io = { t_log, NULL, t_rng, NULL };
    wf_init(&c, &io);
    expect(!wf_set_ap_ssid(&c, "AIPassport-1A2BZZ"), "17 chars rejected");
    expect(!wf_set_ap_ssid(&c, ""), "empty rejected");
    expect(wf_set_ap_ssid(&c, "AIPassport-1A2B"), "15 chars accepted");
    const uint8_t mac[6] = { 0xac, 0xa2, 0x6a, 0xff, 0x74, 0x5c };
    char out[WF_AP_SSID_MAX + 1];
    expect(wf_format_ap_ssid(mac, out) && strcmp(out, "AIPassport-745C") == 0,
           "AP SSID from STA MAC tail");
}

static void test_payload_and_encoder(void)
{
    char p[64];
    int n = wifi_qr_payload("AIPassport-1A2B", "Ab3dE9f2", p, sizeof p);
    expect(n == 41 && strcmp(p, "WIFI:T:WPA;S:AIPassport-1A2B;P:Ab3dE9f2;;") == 0,
           "41-byte payload text");
    expect(wifi_qr_payload("AIPassport-1A2BZ", "Ab3dE9f2", p, sizeof p) == 42,
           "16-char SSID -> 42 B (v3-M ceiling)");
    expect(wifi_qr_payload("AIPassport-1A2BZZ", "Ab3dE9f2", p, sizeof p) == -1,
           "17-char SSID must be refused");
    expect(wifi_qr_payload("AIPassport-1A2B", "Ab3dE9f2XY", p, sizeof p) == -1,
           "43 B must be refused");
    expect(wifi_qr_payload("AIPassport-1A2B", "Ab3dE9f2", p, 10) == -1,
           "cap too small refused");

    expect(wifi_qr_payload("AIPassport-1A2B", "Ab3dE9f2", p, sizeof p) > 0, "build");
    wifi_qr_t qr;
    expect(wifi_qr_encode(p, &qr), "encode 41 B");
    expect(qr.size == 29, "v3 = 29 modules");
    static const char *const golden[29] = {
    "11111110011001100001101111111",
    "10000010011010011000001000001",
    "10111010101000111011001011101",
    "10111010110111110110101011101",
    "10111010111110011111101011101",
    "10000010100001110000101000001",
    "11111110101010101010101111111",
    "00000000100000011001100000000",
    "10111110010111010111001111100",
    "00000101100000101001101010110",
    "00010110100111011010011101000",
    "10111000101000000000011010011",
    "00000011111011011000100111100",
    "00001100000011100011110110110",
    "10100110001101010010110100100",
    "01000100001010100001000001000",
    "01000011110111010110100101011",
    "11101101101011101001110011010",
    "10011011101111011110111110000",
    "10000101101010110011000010001",
    "10011011111000010000111111100",
    "00000000100101011011100010100",
    "11111110010111110111101010100",
    "10000010111001000011100011000",
    "10111010111110101110111111011",
    "10111010110000000101000011011",
    "10111010111010010110000111110",
    "10000010011110010000110011010",
    "11111110110111111001010011000"
    };
    int bad = 0, dark = 0;
    for (int y = 0; y < 29; y++) {
        for (int x = 0; x < 29; x++) {
            int m = wifi_qr_module(&qr, x, y);
            if ((golden[y][x] == '1') != (m != 0)) {
                bad++;
            }
            if (m) {
                dark++;
            }
        }
    }
    expect(bad == 0, "matrix equals the WIFISET-V1 §11 host matrix");
    expect(dark == 429, "429 dark modules");
    expect(WIFI_QR_SYMBOL_PX == 145 && WIFI_QR_BOX_PX == 185 &&
           WIFI_QR_SYM_X == 48 && WIFI_QR_SYM_Y == 60 &&
           WIFI_QR_BOX_X == 28 && WIFI_QR_BOX_Y == 40 &&
           WIFI_QR_QUIET_PX == 20, "QR geometry constants");
    expect(WIFI_QR_BUFFER_LEN == 107, "static buffer 107 B");
    expect(!wifi_qr_module(&qr, -1, 0) && !wifi_qr_module(&qr, 29, 0),
           "out of range module is light");
    /* a payload that cannot fit v3-M is refused (never resized) */
    expect(!wifi_qr_encode("0123456789012345678901234567890123456789012345", &qr),
           "45-byte payload does not fit v3-M");
}

static void test_form_check(void)
{
    expect(strcmp(wf_form_check("", 0, "x", 1), "empty_ssid") == 0, "empty_ssid");
    expect(strcmp(wf_form_check("aaaa", 4, "", 0), "empty_pass") == 0, "empty_pass");
    char s33[33];
    memset(s33, 'a', 33);
    expect(strcmp(wf_form_check(s33, 33, "x", 1), "long_ssid") == 0, "long_ssid");
    char p65[65];
    memset(p65, 'b', 65);
    expect(strcmp(wf_form_check("ok", 2, p65, 65), "long_pass") == 0, "long_pass");
    expect(wf_form_check("test-ssid", 9, "testpass1234", 12) == NULL, "valid");
    expect(wf_form_check(s33, 32, p65, 64) == NULL, "32/64 boundary valid");
}

static void test_s1_success_sequence(void)
{
    fresh();
    wf_boot_load(&s_c, false, NULL, 0);
    expect_log(0, "wf: nvs load has=0", "boot has=0");
    uint32_t t = 1000;
    expect(wf_enter(&s_c, t) == WF_SCENE_QR, "enter -> ws_qr");
    expect((wf_take_acts(&s_c) & WF_ACT_AP_START) != 0, "enter asks AP start");
    expect(wf_power_suppressed(&s_c), "power suppressed in WF_AP");
    wf_ap_started(&s_c, t + 100, 1);
    char want[120], h[9];
    wf_pw_h(s_c.ap_pass, h);
    snprintf(want, sizeof want,
             "wf: ap start ssid_len=15 pw_len=8 ch=1 pw_h=%s", h);
    expect_log(1, want, "ap start line");
    wf_log_qr_draw(&s_c, 35);
    expect_log(2, "wf: qr draw ms=35", "qr draw line");
    wf_log_heap_qr(&s_c, 290000, 285000, 284000, 284000, 270000);
    expect_log(3, "wf: heap ap=290000 httpd=285000 qr=284000 free=284000 min=270000",
               "heap line");
    expect(wf_client_connected(&s_c, 1) == WF_SCENE_WAIT, "client -> ws_wait");
    expect_log(4, "wf: client connected cur=1", "client connected line");
    expect(s_c.state == WF_ST_WAIT, "state WF_WAIT");
    expect(wf_client_disconnected(&s_c, 0) == WF_SCENE_QR, "disc -> ws_qr");
    expect_log(5, "wf: client disconnected cur=0", "client disconnected");
    (void)wf_client_connected(&s_c, 1);
    wf_log_route(&s_c, "/", 200);
    expect_log(7, "wf: http route=/ resp=200", "route line");
    wf_log_route(&s_c, "/wifi", 200);
    wf_log_form_post(&s_c, 9, 12);
    wf_form_post(&s_c, "test-ssid", 9, "testpass1234", 12);
    expect(wf_sta_connect(&s_c, t + 1000) == WF_SCENE_JOIN, "-> ws_join");
    uint32_t acts = wf_take_acts(&s_c);
    expect((acts & WF_ACT_AP_STOP) && (acts & WF_ACT_STA_START),
           "ap stop + sta start asked");
    expect(wf_power_suppressed(&s_c), "power suppressed in WF_JOIN");
    expect(wf_sta_ok(&s_c, "192.168.1.23", t + 1200) == WF_SCENE_OK, "-> ws_ok");
    expect(!wf_power_suppressed(&s_c), "power normal in WF_OK");

    /* canonical S1 order: ap start < qr draw < heap < client connected <
     * http route=/ < form post < ap stop < sta connect < sta ok */
    int i1 = find_log("wf: ap start", 0);
    int i2 = find_log("wf: qr draw ms=", 0);
    int i3 = find_log("wf: heap ap=", 0);
    int i4 = find_log("wf: client connected cur=1", 0);
    int i5 = find_log("wf: http route=/ resp=200", 0);
    int i6 = find_log("wf: form post ssid_len=9 pw_len=12", 0);
    int i7 = find_log("wf: ap stop", 0);
    int i8 = find_log("wf: sta connect ssid_len=9", 0);
    int i9 = find_log("wf: sta ok ip=192.168.1.23", 0);
    expect(i1 >= 0 && i1 < i2 && i2 < i3 && i3 < i4 && i4 < i5 && i5 < i6 &&
           i6 < i7 && i7 < i8 && i8 < i9, "S1 canonical order");
    expect(count_log("wf: ap stop") == 1, "one ap stop");

    /* WF_OK: 10 s countdown -> WF_DONE, same screen gains the OK hint */
    expect(wf_tick(&s_c, t + 1200 + WF_OK_COUNTDOWN_MS - 1) == WF_SCENE_OK,
           "countdown still running");
    expect(wf_tick(&s_c, t + 1200 + WF_OK_COUNTDOWN_MS) == WF_SCENE_DONE,
           "countdown -> WF_DONE");
    expect(s_c.state == WF_ST_DONE, "state WF_DONE");

    /* leave from WF_DONE: AP already off -> no ap stop line */
    int before = s_nlogs;
    wf_set_pre(&s_c, 300000, 290000);
    wf_leave(&s_c);
    expect_log(before, "wf: radio off", "leave logs radio off");
    wf_set_post(&s_c, 305000, 290000);
    wf_log_heap_leave(&s_c, 270000);
    expect_log(before + 1,
               "wf: heap pre=300000:290000 post=305000:290000 min=270000",
               "leave heap line (pre/post from the device)");
    expect(find_log("wf: ap stop", before) < 0, "no ap stop when AP off");
    expect((wf_take_acts(&s_c) & WF_ACT_RADIO_OFF) != 0, "radio off act");
    expect(s_c.state == WF_ST_NONE, "state none after leave");

    check_all_logs();
}

static void test_s2_timeout_retry(void)
{
    fresh();
    wf_boot_load(&s_c, false, NULL, 0);
    uint32_t t = 5000;
    wf_enter(&s_c, t);
    wf_ap_started(&s_c, t, 1);
    wf_log_qr_draw(&s_c, 30);
    wf_log_heap_qr(&s_c, 290000, 285000, 284000, 284000, 270000);
    (void)wf_take_acts(&s_c);
    char h1[9];
    wf_pw_h(s_c.ap_pass, h1);
    expect(count_log("wf: ap start") == 1, "one ap start");

    expect(wf_tick(&s_c, t + WF_AP_WINDOW_MS - 1) == WF_SCENE_QR,
           "window not yet expired");
    expect(wf_tick(&s_c, t + WF_AP_WINDOW_MS) == WF_SCENE_TIMEOUT,
           "300 s -> ws_timeout");
    int a = find_log("wf: ap timeout ms=300000", 0);
    int b = find_log("wf: ap stop", 0);
    expect(a >= 0 && b == a + 1, "timeout then ap stop");
    expect((wf_take_acts(&s_c) & WF_ACT_AP_STOP) != 0, "AP stop act");
    expect(!wf_power_suppressed(&s_c), "power normal in WF_TIMEOUT");
    expect(wf_key(&s_c, WF_KEY_UP, t + WF_AP_WINDOW_MS + 50) == WF_SCENE_TIMEOUT,
           "UP ignored in timeout");
    expect(find_log("wf: key ignored state=WF_TIMEOUT key=up", 0) >= 0,
           "timeout UP key ignored line");

    uint32_t t2 = t + WF_AP_WINDOW_MS + 100;
    expect(wf_key(&s_c, WF_KEY_OK, t2) == WF_SCENE_QR, "OK retries -> ws_qr");
    expect(find_log("wf: ap restart reason=retry", 0) >= 0, "restart retry");
    expect(count_log("wf: ap stop") == 1, "no second ap stop on retry");
    expect((wf_take_acts(&s_c) & WF_ACT_AP_START) != 0, "new AP start act");
    char h2[9];
    wf_pw_h(s_c.ap_pass, h2);
    expect(strcmp(h1, h2) != 0, "pw_h differs on retry");
    wf_ap_started(&s_c, t2 + 50, 1);
    expect(count_log("wf: ap start") == 2, "second ap start");
    check_all_logs();
}

static void test_s3_leave(void)
{
    fresh();
    wf_boot_load(&s_c, false, NULL, 0);
    wf_enter(&s_c, 100);
    wf_ap_started(&s_c, 100, 1);
    wf_log_qr_draw(&s_c, 30);
    wf_log_heap_qr(&s_c, 290000, 285000, 284000, 284000, 270000);
    (void)wf_take_acts(&s_c);
    s_nlogs = 0;
    wf_leave(&s_c);
    expect_log(0, "wf: ap stop", "S3: ap stop first");
    expect_log(1, "wf: radio off", "S3: radio off second");
    expect((wf_take_acts(&s_c) & WF_ACT_RADIO_OFF) != 0, "radio off act");
    /* device sampled post deinit: line with pre:largest post:largest min */
    wf_set_pre(&s_c, 300000, 290000);
    wf_set_post(&s_c, 305000, 290000);
    wf_log_heap_leave(&s_c, 270000);
    expect_log(2, "wf: heap pre=300000:290000 post=305000:290000 min=270000",
               "leave heap line");
    check_all_logs();
}

static void test_s4_ok_skip(void)
{
    fresh();
    uint32_t t = drive_to_join(1000);
    (void)wf_take_acts(&s_c);
    expect(wf_sta_ok(&s_c, "192.168.1.23", t + 500) == WF_SCENE_OK, "ok");
    s_nlogs = 0;
    expect(wf_key(&s_c, WF_KEY_OK, t + 1000) == WF_SCENE_DONE, "ok skip -> DONE");
    expect_log(0, "wf: ok skip", "S4 ok skip line");
    expect(count_log("wf: ap restart") == 0, "no restart on ok skip");
    expect(count_log("wf: key ignored") == 0, "no key ignored on ok skip");
    expect((wf_take_acts(&s_c) & WF_ACT_AP_START) == 0, "no AP start act");
    expect(count_log("wf: ap start") == 0, "no ap start line");
    /* a second OK in WF_DONE does restart the AP (reason=reset) */
    expect(wf_key(&s_c, WF_KEY_OK, t + 2000) == WF_SCENE_QR, "DONE OK -> ws_qr");
    expect_log(1, "wf: ap restart reason=reset", "restart reset line");
    expect((wf_take_acts(&s_c) & WF_ACT_AP_START) != 0, "AP start act");
    expect(count_log("wf: ap stop") == 0, "AP already off: no ap stop");
    wf_ap_started(&s_c, t + 2050, 1);
    expect(count_log("wf: ap start") == 1, "new ap start after reset");
    check_all_logs();
}

static void test_fail_table(void)
{
    static const struct {
        int code;
        const char *reason;
        wf_scene_t scene;
    } tab[] = {
        { 201, "201", WF_SCENE_FAIL_NOTFOUND },
        { 2,   "2",   WF_SCENE_FAIL_PASS },
        { 15,  "15",  WF_SCENE_FAIL_PASS },
        { 202, "202", WF_SCENE_FAIL_PASS },
        { 204, "204", WF_SCENE_FAIL_PASS },
        { 999, "other", WF_SCENE_FAIL_OTHER },
        { 0,   "other", WF_SCENE_FAIL_OTHER },
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        uint32_t t = drive_to_join(1000);
        s_nlogs = 0;
        expect(wf_sta_fail(&s_c, tab[i].code) == tab[i].scene,
               "reason -> scene");
        char want[80];
        snprintf(want, sizeof want, "wf: sta fail reason=%s", tab[i].reason);
        expect_log(0, want, "sta fail line");
        expect(s_c.state == WF_ST_FAIL, "state WF_FAIL");
        /* retry from FAIL restarts the AP with reason=retry, new pw */
        char h1[9];
        wf_pw_h(s_c.ap_pass, h1);
        expect(wf_key(&s_c, WF_KEY_OK, t + 9000) == WF_SCENE_QR, "retry");
        expect_log(1, "wf: ap restart reason=retry", "restart retry");
        char h2[9];
        wf_pw_h(s_c.ap_pass, h2);
        expect(strcmp(h1, h2) != 0, "retry regenerates the password");
        check_all_logs();
    }

    /* guard: no STA event for 20 s -> timeout reason, ws_fail_other */
    uint32_t t = drive_to_join(2000);
    s_nlogs = 0;
    expect(wf_tick(&s_c, t + WF_STA_GUARD_MS - 1) == WF_SCENE_JOIN,
           "guard not yet expired");
    expect(wf_tick(&s_c, t + WF_STA_GUARD_MS) == WF_SCENE_FAIL_OTHER,
           "guard -> ws_fail_other");
    expect_log(0, "wf: sta fail reason=timeout", "guard timeout line");
    /* late events after FAIL are ignored */
    expect(wf_sta_fail(&s_c, 202) == WF_SCENE_FAIL_OTHER, "late fail ignored");
    expect(wf_sta_ok(&s_c, "1.2.3.4", t + WF_STA_GUARD_MS + 100) == WF_SCENE_FAIL_OTHER,
           "late ok ignored");
    expect(s_nlogs == 1, "no log from late events");
    check_all_logs();
}

static void test_keys(void)
{
    static const struct {
        int from;               /* 0 AP, 1 WAIT, 2 JOIN, 3 OK, 4 DONE, 5 FAIL, 6 TIMEOUT */
        wf_key_t key;
        const char *want;
    } tab[] = {
        { 0, WF_KEY_UP,   "wf: key ignored state=WF_AP key=up" },
        { 0, WF_KEY_DOWN, "wf: key ignored state=WF_AP key=down" },
        { 0, WF_KEY_OK,   "wf: key ignored state=WF_AP key=ok" },
        { 1, WF_KEY_UP,   "wf: key ignored state=WF_WAIT key=up" },
        { 1, WF_KEY_DOWN, "wf: key ignored state=WF_WAIT key=down" },
        { 1, WF_KEY_OK,   "wf: key ignored state=WF_WAIT key=ok" },
        { 2, WF_KEY_UP,   "wf: key ignored state=WF_JOIN key=up" },
        { 2, WF_KEY_DOWN, "wf: key ignored state=WF_JOIN key=down" },
        { 2, WF_KEY_OK,   "wf: key ignored state=WF_JOIN key=ok" },
        { 3, WF_KEY_UP,   "wf: key ignored state=WF_OK key=up" },
        { 3, WF_KEY_DOWN, "wf: key ignored state=WF_OK key=down" },
        { 4, WF_KEY_UP,   "wf: key ignored state=WF_DONE key=up" },
        { 4, WF_KEY_DOWN, "wf: key ignored state=WF_DONE key=down" },
        { 5, WF_KEY_UP,   "wf: key ignored state=WF_FAIL key=up" },
        { 6, WF_KEY_DOWN, "wf: key ignored state=WF_TIMEOUT key=down" },
    };
    for (size_t i = 0; i < sizeof tab / sizeof tab[0]; i++) {
        uint32_t t = 1000;
        if (tab[i].from == 0) {
            fresh();
            wf_enter(&s_c, 100);
            wf_ap_started(&s_c, 100, 1);
        } else if (tab[i].from == 1) {
            fresh();
            wf_enter(&s_c, 100);
            wf_ap_started(&s_c, 100, 1);
            (void)wf_client_connected(&s_c, 1);
        } else if (tab[i].from == 2) {
            t = drive_to_join(1000);
        } else if (tab[i].from == 3) {
            t = drive_to_join(1000);
            wf_sta_ok(&s_c, "192.168.1.23", t + 100);
        } else if (tab[i].from == 4) {
            t = drive_to_join(1000);
            wf_sta_ok(&s_c, "192.168.1.23", t + 100);
            wf_key(&s_c, WF_KEY_OK, t + 200);       /* ok skip -> DONE */
        } else if (tab[i].from == 5) {
            t = drive_to_join(1000);
            wf_sta_fail(&s_c, 202);
        } else {
            fresh();
            wf_enter(&s_c, 100);
            wf_ap_started(&s_c, 100, 1);
            wf_tick(&s_c, 100 + WF_AP_WINDOW_MS);
        }
        s_nlogs = 0;
        wf_state_t st0 = s_c.state;
        uint32_t acts0 = s_c.acts;
        (void)wf_key(&s_c, tab[i].key, t + 500);
        expect_log(0, tab[i].want, "key ignored line");
        expect(s_c.state == st0 && s_c.acts == acts0, "ignored key changed nothing");
        check_all_logs();
    }
}

static void test_enter_from_nvs(void)
{
    fresh();
    wf_boot_load(&s_c, true, "test-ssid", 9);
    expect_log(0, "wf: nvs load has=1", "boot has=1");
    expect(s_c.has_creds, "has creds");
    s_nlogs = 0;
    expect(wf_enter(&s_c, 100) == WF_SCENE_DONE, "enter has=1 -> ws_ok (DONE)");
    expect(s_c.state == WF_ST_DONE, "state WF_DONE");
    expect(s_c.acts == 0, "no AP start when has=1");
    expect(strcmp(s_c.ssid, "test-ssid") == 0, "saved ssid loaded for display");
    expect(!wf_power_suppressed(&s_c), "no power suppression in WF_DONE");
    /* OK -> reset: new AP with a fresh random password */
    char h1[9];
    wf_pw_h(s_c.ap_pass, h1);
    expect(wf_key(&s_c, WF_KEY_OK, 200) == WF_SCENE_QR, "OK -> ws_qr");
    expect_log(0, "wf: ap restart reason=reset", "restart reset");
    char h2[9];
    wf_pw_h(s_c.ap_pass, h2);
    expect(strcmp(h1, h2) != 0, "fresh password");
    expect(s_c.ap_pass[0] != '\0' && strlen(s_c.ap_pass) == 8, "8-char pass");
    wf_ap_started(&s_c, 250, 1);
    expect(find_log("wf: ap start ssid_len=15 pw_len=8 ch=1 pw_h=", 0) == 1,
           "ap start after reset");
    /* wait: form validation errors still leave the state unchanged */
    s_nlogs = 0;
    wf_log_route(&s_c, "/wifi", 400);
    wf_log_form_bad(&s_c, "empty_pass");
    expect_log(0, "wf: http route=/wifi resp=400", "bad route");
    expect_log(1, "wf: form bad reason=empty_pass", "form bad");
    expect(s_c.state == WF_ST_AP, "state unchanged on bad POST");
    wf_log_route(&s_c, "/wifi", 500);
    wf_log_nvs_write_fail(&s_c);
    expect_log(2, "wf: http route=/wifi resp=500", "nvs fail route");
    expect_log(3, "wf: nvs write fail", "nvs write fail line");
    expect(s_c.state == WF_ST_AP, "state unchanged on NVS failure");
    wf_log_route(&s_c, "/wifi", 405);
    wf_log_route(&s_c, "/generate_204", 302);
    wf_log_route(&s_c, "/foo", 404);
    check_all_logs();
}

int main(void)
{
    test_sha256_and_pw_h();
    test_pass_gen();
    test_ap_ssid();
    test_payload_and_encoder();
    test_form_check();
    test_s1_success_sequence();
    test_s2_timeout_retry();
    test_s3_leave();
    test_s4_ok_skip();
    test_fail_table();
    test_keys();
    test_enter_from_nvs();
    if (s_fails != 0) {
        printf("FAILED %d\n", s_fails);
        return 1;
    }
    printf("PASS test_wifi_sm (WIFISET-V1: state machine, keys, timers, "
           "password gen, payload/QR, reason table, log contract, S1-S4)\n");
    return 0;
}
