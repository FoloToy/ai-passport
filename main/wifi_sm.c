/* wifi_sm.c - WiFi Setting card pure-logic state machine (WIFISET-V1 v0.5.3).
 * See wifi_sm.h for the contract.  Every `wf:` log line of SPEC §4.5 is
 * produced here; nothing in this file ever prints the AP password or the
 * home credentials (lengths and the password hash pw_h only). */
#include "wifi_sm.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* --------------------------- log plumbing ------------------------------- */

static void wf_log(wf_ctx_t *c, const char *fmt, ...)
{
    if (c == NULL || c->io.log == NULL) {
        return;
    }
    char line[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    c->io.log(c->io.log_user, line);
}

const char *wf_state_name(wf_state_t st)
{
    switch (st) {
    case WF_ST_AP:      return "WF_AP";
    case WF_ST_WAIT:    return "WF_WAIT";
    case WF_ST_JOIN:    return "WF_JOIN";
    case WF_ST_OK:      return "WF_OK";
    case WF_ST_DONE:    return "WF_DONE";
    case WF_ST_FAIL:    return "WF_FAIL";
    case WF_ST_TIMEOUT: return "WF_TIMEOUT";
    case WF_ST_NONE:
    default:            return "WF_NONE";
    }
}

/* --------------------------- SHA-256 (pw_h) ------------------------------ */

static const uint32_t K256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu,
    0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u,
    0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u,
    0xc19bf174u, 0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau, 0x983e5152u,
    0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu,
    0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u,
    0xd6990624u, 0xf40e3585u, 0x106aa070u, 0x19a4c116u, 0x1e376c08u,
    0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu,
    0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

#define ROR32(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_block(uint32_t h[8], const uint8_t p[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
               ((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR32(w[i - 15], 7) ^ ROR32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR32(w[i - 2], 17) ^ ROR32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ROR32(e, 6) ^ ROR32(e, 11) ^ ROR32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = hh + S1 + ch + K256[i] + w[i];
        uint32_t S0 = ROR32(a, 2) ^ ROR32(a, 13) ^ ROR32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        hh = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d;
    h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

void wf_sha256(const uint8_t *data, size_t len, uint8_t out[32])
{
    uint32_t h[8] = { 0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                      0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u };
    uint8_t blk[64];
    size_t i = 0;
    while (len - i >= 64) {
        sha256_block(h, data + i);
        i += 64;
    }
    size_t rem = len - i;
    memset(blk, 0, sizeof blk);
    if (rem > 0) {
        memcpy(blk, data + i, rem);
    }
    blk[rem] = 0x80;
    if (rem >= 56) {
        sha256_block(h, blk);
        memset(blk, 0, sizeof blk);
    }
    uint64_t bits = (uint64_t)len * 8u;
    for (int k = 0; k < 8; k++) {
        blk[56 + k] = (uint8_t)(bits >> (56 - 8 * k));
    }
    sha256_block(h, blk);
    for (int k = 0; k < 8; k++) {
        out[k * 4]     = (uint8_t)(h[k] >> 24);
        out[k * 4 + 1] = (uint8_t)(h[k] >> 16);
        out[k * 4 + 2] = (uint8_t)(h[k] >> 8);
        out[k * 4 + 3] = (uint8_t)(h[k]);
    }
}

void wf_sha256_hex(const uint8_t *data, size_t len, char out[65])
{
    uint8_t d[32];
    wf_sha256(data, len, d);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[i * 2] = hex[d[i] >> 4];
        out[i * 2 + 1] = hex[d[i] & 15];
    }
    out[64] = '\0';
}

void wf_pw_h(const char *pass, char out[WF_PW_H_LEN + 1])
{
    char full[65];
    wf_sha256_hex((const uint8_t *)pass, strlen(pass), full);
    memcpy(out, full, WF_PW_H_LEN);
    out[WF_PW_H_LEN] = '\0';
}

/* --------------------------- password generator -------------------------- */

static const char PASS_SET[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
#define PASS_SET_N 62u

static bool pass_fill(wf_ctx_t *c, char out[WF_AP_PASS_LEN + 1])
{
    if (c->io.rng == NULL) {
        return false;
    }
    /* rejection sampling for an unbiased index into PASS_SET: take the
     * largest multiple of 62 that fits a byte (62 * 4 = 248). */
    int n = 0;
    int guard = 0;
    while (n < WF_AP_PASS_LEN && guard < 64) {
        uint8_t b = 0;
        c->io.rng(c->io.rng_user, &b, 1);
        guard++;
        if (b >= 248u) {
            continue;
        }
        out[n++] = PASS_SET[b % PASS_SET_N];
    }
    out[n] = '\0';
    return n == WF_AP_PASS_LEN;
}

void wf_gen_pass(wf_ctx_t *c)
{
    char old[WF_AP_PASS_LEN + 1];
    memcpy(old, c->ap_pass, sizeof old);
    char nw[WF_AP_PASS_LEN + 1] = "";
    for (int attempt = 0; attempt < 8; attempt++) {
        if (!pass_fill(c, nw)) {
            break;
        }
        if (strcmp(nw, old) != 0) {
            break;
        }
    }
    if (strlen(nw) != WF_AP_PASS_LEN) {
        /* a broken RNG port must still leave a usable, well-formed value */
        memcpy(nw, "WifiSet1", WF_AP_PASS_LEN + 1);
    }
    memcpy(c->ap_pass, nw, sizeof nw);
    wf_pw_h(c->ap_pass, c->prev_pw_h);
}

/* --------------------------- state / scene ------------------------------ */

static wf_scene_t scene_of_state(wf_state_t st, wf_fail_kind_t fk)
{
    switch (st) {
    case WF_ST_AP:      return WF_SCENE_QR;
    case WF_ST_WAIT:    return WF_SCENE_WAIT;
    case WF_ST_JOIN:    return WF_SCENE_JOIN;
    case WF_ST_OK:      return WF_SCENE_OK;
    case WF_ST_DONE:    return WF_SCENE_DONE;
    case WF_ST_TIMEOUT: return WF_SCENE_TIMEOUT;
    case WF_ST_FAIL:
        if (fk == WF_FAIL_PASS) return WF_SCENE_FAIL_PASS;
        if (fk == WF_FAIL_NOTFOUND) return WF_SCENE_FAIL_NOTFOUND;
        return WF_SCENE_FAIL_OTHER;
    case WF_ST_NONE:
    default:            return WF_SCENE_NONE;
    }
}

static wf_scene_t set_state(wf_ctx_t *c, wf_state_t st)
{
    c->state = st;
    wf_scene_t s = scene_of_state(st, c->fail_kind);
    if (s != c->scene) {
        c->scene = s;
        c->dirty = true;
    }
    return s;
}

/* --------------------------- lifecycle ----------------------------------- */

void wf_init(wf_ctx_t *c, const wf_io_t *io)
{
    memset(c, 0, sizeof(*c));
    if (io != NULL) {
        c->io = *io;
    }
    c->state = WF_ST_NONE;
    c->scene = WF_SCENE_NONE;
}

void wf_boot_load(wf_ctx_t *c, bool has_creds, const char *ssid, size_t len)
{
    c->has_creds = has_creds;
    if (has_creds && ssid != NULL) {
        if (len > WF_SSID_MAX) {
            len = WF_SSID_MAX;
        }
        memcpy(c->ssid, ssid, len);
        c->ssid[len] = '\0';
        c->ssid_len = (uint8_t)len;
    }
    wf_log(c, "wf: nvs load has=%u", (unsigned)(has_creds ? 1 : 0));
}

bool wf_set_ap_ssid(wf_ctx_t *c, const char *ap_ssid)
{
    if (ap_ssid == NULL) {
        return false;
    }
    size_t n = strlen(ap_ssid);
    if (n == 0 || n > WF_AP_SSID_MAX) {
        return false;          /* SPEC U2 hard limit: never resize the QR */
    }
    memcpy(c->ap_ssid, ap_ssid, n + 1);
    return true;
}

void wf_set_pre(wf_ctx_t *c, uint32_t free_b, uint32_t largest)
{
    c->pre_free = free_b;
    c->pre_largest = largest;
    c->pre_valid = true;
}

void wf_set_post(wf_ctx_t *c, uint32_t free_b, uint32_t largest)
{
    c->post_free = free_b;
    c->post_largest = largest;
    c->post_valid = true;
}

wf_scene_t wf_enter(wf_ctx_t *c, uint32_t now_ms)
{
    (void)now_ms;
    c->fail_kind = WF_FAIL_NONE;
    c->ip[0] = '\0';
    if (c->has_creds) {
        /* NVS has the wifi credentials: WF_DONE screen, no AP (SPEC AC-3b / FLOW §5.2) */
        return set_state(c, WF_ST_DONE);
    }
    wf_gen_pass(c);
    c->ap_armed = false;             /* armed by wf_ap_started */
    c->acts |= WF_ACT_AP_START;
    return set_state(c, WF_ST_AP);
}

void wf_ap_started(wf_ctx_t *c, uint32_t now_ms, uint8_t channel)
{
    char h[WF_PW_H_LEN + 1];
    wf_pw_h(c->ap_pass, h);
    wf_log(c, "wf: ap start ssid_len=%u pw_len=%u ch=%u pw_h=%s",
           (unsigned)strlen(c->ap_ssid), (unsigned)strlen(c->ap_pass),
           (unsigned)channel, h);
    c->ap_on = true;
    c->ap_t0_ms = now_ms;
    c->ap_armed = true;
}

/* --------------------------- event handlers ------------------------------ */

wf_scene_t wf_client_connected(wf_ctx_t *c, uint8_t cur)
{
    if (c->state != WF_ST_AP && c->state != WF_ST_WAIT) {
        return c->scene;
    }
    wf_log(c, "wf: client connected cur=%u", (unsigned)cur);
    if (c->state == WF_ST_AP) {
        return set_state(c, WF_ST_WAIT);
    }
    return c->scene;
}

wf_scene_t wf_client_disconnected(wf_ctx_t *c, uint8_t cur)
{
    if (c->state != WF_ST_AP && c->state != WF_ST_WAIT) {
        return c->scene;
    }
    wf_log(c, "wf: client disconnected cur=%u", (unsigned)cur);
    if (c->state == WF_ST_WAIT) {
        return set_state(c, WF_ST_AP);
    }
    return c->scene;
}

const char *wf_form_check(const char *ssid, size_t ssid_len, const char *pass,
                          size_t pass_len)
{
    (void)ssid;
    (void)pass;
    if (ssid_len == 0) {
        return "empty_ssid";
    }
    if (ssid_len > WF_SSID_MAX) {
        return "long_ssid";
    }
    if (pass_len > WF_PASS_MAX) {
        return "long_pass";
    }
    if (pass_len == 0) {
        return "empty_pass";
    }
    return NULL;
}

wf_scene_t wf_form_post(wf_ctx_t *c, const char *ssid, size_t ssid_len,
                        const char *pass, size_t pass_len)
{
    /* the `wf: form post` line is logged by the httpd task at request time
     * (wf_log_form_post); this call only stores the accepted credentials. */
    if (ssid_len > WF_SSID_MAX) {
        ssid_len = WF_SSID_MAX;
    }
    if (pass_len > WF_PASS_MAX) {
        pass_len = WF_PASS_MAX;
    }
    memcpy(c->ssid, ssid, ssid_len);
    c->ssid[ssid_len] = '\0';
    c->ssid_len = (uint8_t)ssid_len;
    memcpy(c->pass, pass, pass_len);
    c->pass[pass_len] = '\0';
    c->pass_len = (uint8_t)pass_len;
    /* NVS was written by the caller before this call: the next enter must
     * take the WF_DONE path (AC-3b) instead of opening a new AP. */
    c->has_creds = true;
    return c->scene;
}

void wf_log_ap_stop(wf_ctx_t *c)
{
    if (!c->ap_on) {
        return;                /* AP already off: never a second stop line */
    }
    wf_log(c, "wf: ap stop");
    c->ap_on = false;
}

wf_scene_t wf_sta_connect(wf_ctx_t *c, uint32_t now_ms)
{
    if (c->ap_on) {
        wf_log_ap_stop(c);
        c->acts |= WF_ACT_AP_STOP;
    }
    wf_log(c, "wf: sta connect ssid_len=%u", (unsigned)c->ssid_len);
    c->sta_t0_ms = now_ms;
    c->sta_armed = true;
    c->acts |= WF_ACT_STA_START;
    return set_state(c, WF_ST_JOIN);
}

wf_scene_t wf_sta_ok(wf_ctx_t *c, const char *ip, uint32_t now_ms)
{
    if (c->state != WF_ST_JOIN) {
        return c->scene;
    }
    if (ip == NULL) {
        ip = "";
    }
    snprintf(c->ip, sizeof(c->ip), "%s", ip);
    wf_log(c, "wf: sta ok ip=%s", c->ip);
    c->sta_armed = false;
    c->ok_t0_ms = now_ms;
    c->ok_armed = true;
    return set_state(c, WF_ST_OK);
}

bool wf_format_ap_ssid(const uint8_t mac[6], char out[WF_AP_SSID_MAX + 1])
{
    if (mac == NULL || out == NULL) {
        return false;
    }
    int n = snprintf(out, WF_AP_SSID_MAX + 1, "AIPassport-%02X%02X",
                     (unsigned)mac[4], (unsigned)mac[5]);
    return n == WF_AP_SSID_MAX - 1;     /* 15 chars */
}

const char *wf_reason_str(int reason_code, wf_fail_kind_t *kind)
{
    wf_fail_kind_t k = WF_FAIL_OTHER;
    const char *s = "other";
    switch (reason_code) {
    case 201:
        k = WF_FAIL_NOTFOUND;
        s = "201";
        break;
    case 2:
        k = WF_FAIL_PASS;
        s = "2";
        break;
    case 15:
        k = WF_FAIL_PASS;
        s = "15";
        break;
    case 202:
        k = WF_FAIL_PASS;
        s = "202";
        break;
    case 204:
        k = WF_FAIL_PASS;
        s = "204";
        break;
    default:
        break;
    }
    if (kind != NULL) {
        *kind = k;
    }
    return s;
}

wf_scene_t wf_sta_fail(wf_ctx_t *c, int reason_code)
{
    if (c->state != WF_ST_JOIN) {
        return c->scene;
    }
    wf_fail_kind_t k = WF_FAIL_OTHER;
    const char *rs = wf_reason_str(reason_code, &k);
    wf_log(c, "wf: sta fail reason=%s", rs);
    c->sta_armed = false;
    c->fail_kind = k;
    return set_state(c, WF_ST_FAIL);
}

wf_scene_t wf_sta_guard_timeout(wf_ctx_t *c)
{
    if (c->state != WF_ST_JOIN) {
        return c->scene;
    }
    wf_log(c, "wf: sta fail reason=timeout");
    c->sta_armed = false;
    c->fail_kind = WF_FAIL_OTHER;
    return set_state(c, WF_ST_FAIL);
}

/* --------------------------- log helpers --------------------------------- */

void wf_log_route(wf_ctx_t *c, const char *path, int code)
{
    wf_log(c, "wf: http route=%s resp=%d", path != NULL ? path : "", code);
}

void wf_log_form_post(wf_ctx_t *c, size_t ssid_len, size_t pass_len)
{
    wf_log(c, "wf: form post ssid_len=%u pw_len=%u",
           (unsigned)ssid_len, (unsigned)pass_len);
}

void wf_log_form_bad(wf_ctx_t *c, const char *reason)
{
    wf_log(c, "wf: form bad reason=%s", reason != NULL ? reason : "other");
}

void wf_log_nvs_write_fail(wf_ctx_t *c)
{
    wf_log(c, "wf: nvs write fail");
}

void wf_log_qr_draw(wf_ctx_t *c, uint32_t ms)
{
    wf_log(c, "wf: qr draw ms=%u", (unsigned)ms);
}

void wf_log_heap_qr(wf_ctx_t *c, uint32_t ap_free, uint32_t httpd_free,
                    uint32_t qr_free, uint32_t free_b, uint32_t min_b)
{
    wf_log(c, "wf: heap ap=%u httpd=%u qr=%u free=%u min=%u",
           (unsigned)ap_free, (unsigned)httpd_free, (unsigned)qr_free,
           (unsigned)free_b, (unsigned)min_b);
}

void wf_log_heap_leave(wf_ctx_t *c, uint32_t min_b)
{
    wf_log(c, "wf: heap pre=%u:%u post=%u:%u min=%u",
           (unsigned)c->pre_free, (unsigned)c->pre_largest,
           (unsigned)c->post_free, (unsigned)c->post_largest,
           (unsigned)min_b);
}

/* --------------------------- keys ---------------------------------------- */

static wf_scene_t wf_restart(wf_ctx_t *c, const char *why)
{
    wf_log(c, "wf: ap restart reason=%s", why);
    wf_gen_pass(c);
    c->fail_kind = WF_FAIL_NONE;
    c->ap_armed = false;             /* armed again by wf_ap_started */
    c->acts |= WF_ACT_AP_START;
    return set_state(c, WF_ST_AP);
}

wf_scene_t wf_key(wf_ctx_t *c, wf_key_t key, uint32_t now_ms)
{
    (void)now_ms;
    const char *kname = (key == WF_KEY_OK) ? "ok"
                      : (key == WF_KEY_UP) ? "up" : "down";
    switch (c->state) {
    case WF_ST_AP:
    case WF_ST_WAIT:
    case WF_ST_JOIN:
        wf_log(c, "wf: key ignored state=%s key=%s",
               wf_state_name(c->state), kname);
        break;
    case WF_ST_OK:
        if (key == WF_KEY_OK) {
            /* O-1: skip the countdown only; never restarts the AP */
            wf_log(c, "wf: ok skip");
            c->ok_armed = false;
            set_state(c, WF_ST_DONE);
        } else {
            wf_log(c, "wf: key ignored state=%s key=%s",
                   wf_state_name(c->state), kname);
        }
        break;
    case WF_ST_DONE:
        if (key == WF_KEY_OK) {
            wf_restart(c, "reset");
        } else {
            wf_log(c, "wf: key ignored state=%s key=%s",
                   wf_state_name(c->state), kname);
        }
        break;
    case WF_ST_FAIL:
        if (key == WF_KEY_OK) {
            wf_restart(c, "retry");
        } else {
            wf_log(c, "wf: key ignored state=%s key=%s",
                   wf_state_name(c->state), kname);
        }
        break;
    case WF_ST_TIMEOUT:
        if (key == WF_KEY_OK) {
            wf_restart(c, "retry");
        } else {
            wf_log(c, "wf: key ignored state=%s key=%s",
                   wf_state_name(c->state), kname);
        }
        break;
    case WF_ST_NONE:
    default:
        break;
    }
    return c->scene;
}

/* --------------------------- tick ---------------------------------------- */

wf_scene_t wf_tick(wf_ctx_t *c, uint32_t now_ms)
{
    switch (c->state) {
    case WF_ST_AP:
    case WF_ST_WAIT:
        if (c->ap_armed && (uint32_t)(now_ms - c->ap_t0_ms) >= WF_AP_WINDOW_MS) {
            wf_log(c, "wf: ap timeout ms=%u", (unsigned)WF_AP_WINDOW_MS);
            wf_log_ap_stop(c);
            c->acts |= WF_ACT_AP_STOP;
            c->ap_armed = false;
            set_state(c, WF_ST_TIMEOUT);
        }
        break;
    case WF_ST_JOIN:
        if (c->sta_armed && (uint32_t)(now_ms - c->sta_t0_ms) >= WF_STA_GUARD_MS) {
            wf_sta_guard_timeout(c);
        }
        break;
    case WF_ST_OK:
        if (c->ok_armed && (uint32_t)(now_ms - c->ok_t0_ms) >= WF_OK_COUNTDOWN_MS) {
            c->ok_armed = false;
            set_state(c, WF_ST_DONE);
        }
        break;
    case WF_ST_DONE:
    case WF_ST_FAIL:
    case WF_ST_TIMEOUT:
    case WF_ST_NONE:
    default:
        break;
    }
    return c->scene;
}

/* --------------------------- leave / helpers ----------------------------- */

void wf_leave(wf_ctx_t *c)
{
    wf_log_ap_stop(c);         /* only when the AP is still on (S3) */
    wf_log(c, "wf: radio off");
    c->acts |= WF_ACT_RADIO_OFF;
    c->ap_armed = false;
    c->sta_armed = false;
    c->ok_armed = false;
    c->state = WF_ST_NONE;
    c->scene = WF_SCENE_NONE;
}

uint32_t wf_take_acts(wf_ctx_t *c)
{
    uint32_t a = c->acts;
    c->acts = 0;
    return a;
}

bool wf_take_dirty(wf_ctx_t *c)
{
    bool d = c->dirty;
    c->dirty = false;
    return d;
}

bool wf_power_suppressed(const wf_ctx_t *c)
{
    if (c == NULL) {
        return false;
    }
    return c->state == WF_ST_AP || c->state == WF_ST_WAIT ||
           c->state == WF_ST_JOIN;
}
