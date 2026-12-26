/* wifi_sm.h - WiFi Setting card pure-logic state machine (WIFISET-V1 v0.5.3).
 *
 * Platform-neutral: no ESP-IDF, no rendering.  The device runtime
 * (wifi_port.c / main.c) feeds key events, Wi-Fi / HTTP events and a
 * millisecond clock; this module owns the WF_* sub-state machine, the
 * timers (300 s AP window, 20 s STA guard, 10 s WF_OK countdown), the AP
 * password generator, the payload text and EVERY `wf:` log line of the
 * SPEC §4.5 log contract.  The host test (tests/test_wifi_sm.c) drives the
 * same functions with a fake clock, a deterministic RNG and a log sink.
 *
 * Device actions the runtime must perform are flagged in `acts`
 * (wf_take_acts): AP start, AP stop, STA start, radio off.  Heap samples
 * and the QR draw time are formatted/logged through the wf_log_* helpers
 * so the log contract stays in one place.
 */
#ifndef WIFI_SM_H
#define WIFI_SM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ---- timing / limits (SPEC v0.5.3 §4.2, §4.5) --------------------------- */
#define WF_AP_WINDOW_MS     300000u  /* 300 s AP window from `wf: ap start`  */
#define WF_STA_GUARD_MS      20000u  /* guard 20 s from `wf: sta connect`    */
#define WF_OK_COUNTDOWN_MS   10000u  /* WF_OK -> WF_DONE after 10 s          */
#define WF_AP_PASS_LEN            8
#define WF_AP_SSID_MAX           16  /* U2 hard limit (payload 26 + len)     */
#define WF_SSID_MAX              32
#define WF_PASS_MAX              64
#define WF_IP_MAX                15  /* "255.255.255.255"                    */
#define WF_PW_H_LEN               8

/* ---- device actions (wf_take_acts) -------------------------------------- */
#define WF_ACT_AP_START   (1u << 0)  /* bring up AP + httpd + DNS + paint QR */
#define WF_ACT_AP_STOP    (1u << 1)  /* stop httpd + DNS + AP                */
#define WF_ACT_STA_START  (1u << 2)  /* switch to STA and connect (ssid/pass)*/
#define WF_ACT_RADIO_OFF  (1u << 3)  /* deinit Wi-Fi; log leave heap line    */

typedef enum {
    WF_ST_NONE = 0,     /* not inside the WiFi Setting card               */
    WF_ST_AP,           /* WF_AP    - SoftAP + httpd up, waiting for phone */
    WF_ST_WAIT,         /* WF_WAIT  - client connected, waiting for POST   */
    WF_ST_JOIN,         /* WF_JOIN  - STA connecting to the home AP        */
    WF_ST_OK,           /* WF_OK    - connected, 10 s countdown            */
    WF_ST_DONE,         /* WF_DONE  - success screen stays                 */
    WF_ST_FAIL,         /* WF_FAIL  - STA failed (fail_kind -> screen)     */
    WF_ST_TIMEOUT       /* WF_TIMEOUT - 300 s window expired, AP stopped   */
} wf_state_t;

const char *wf_state_name(wf_state_t st);       /* "WF_AP" ... "WF_TIMEOUT" */

/* Scenes of DESIGN §2 (the same ids as the golden manifest). */
typedef enum {
    WF_SCENE_NONE = 0,
    WF_SCENE_QR,            /* ws_qr                                   */
    WF_SCENE_WAIT,          /* ws_wait                                 */
    WF_SCENE_JOIN,          /* ws_join                                 */
    WF_SCENE_OK,            /* ws_ok  (no `OK 重新設定` hint)          */
    WF_SCENE_DONE,          /* ws_ok  + `OK 重新設定` (WF_DONE only)   */
    WF_SCENE_FAIL_PASS,     /* ws_fail_pass                            */
    WF_SCENE_FAIL_NOTFOUND, /* ws_fail_notfound                        */
    WF_SCENE_FAIL_OTHER,    /* ws_fail_other                           */
    WF_SCENE_TIMEOUT        /* ws_timeout                              */
} wf_scene_t;

typedef enum {
    WF_FAIL_NONE = 0,
    WF_FAIL_PASS,
    WF_FAIL_NOTFOUND,
    WF_FAIL_OTHER
} wf_fail_kind_t;

/* key ids (same order as the cardhome event enum) */
typedef enum {
    WF_KEY_UP = 0,
    WF_KEY_DOWN,
    WF_KEY_OK
} wf_key_t;

typedef struct {
    void (*log)(void *user, const char *line);
    void *log_user;
    void (*rng)(void *user, uint8_t *out, size_t n);
    void *rng_user;
} wf_io_t;

typedef struct {
    wf_io_t io;
    wf_state_t state;
    wf_scene_t scene;        /* scene currently requested on screen      */
    bool dirty;              /* scene changed: runtime must repaint      */
    bool has_creds;          /* NVS wifi keys present (boot read)           */
    bool ap_on;              /* AP + httpd + DNS are up right now        */
    char ap_ssid[WF_AP_SSID_MAX + 1];
    char ap_pass[WF_AP_PASS_LEN + 1];   /* RAM only, never logged          */
    char prev_pw_h[WF_PW_H_LEN + 1];    /* last pw_h: restart must differ  */
    char ssid[WF_SSID_MAX + 1];         /* home SSID (NVS at boot, or POST)*/
    char pass[WF_PASS_MAX + 1];         /* home password (RAM copy)        */
    uint8_t ssid_len;
    uint8_t pass_len;
    char ip[WF_IP_MAX + 1];             /* last STA ip ("" = unknown)      */
    wf_fail_kind_t fail_kind;
    uint32_t ap_t0_ms;       /* `wf: ap start` time (300 s window)         */
    uint32_t sta_t0_ms;      /* `wf: sta connect` time (20 s guard)        */
    uint32_t ok_t0_ms;       /* `wf: sta ok` time (10 s countdown)         */
    bool ap_armed;           /* ap_t0 valid (window running)               */
    bool sta_armed;          /* sta_t0 valid (guard running)               */
    bool ok_armed;           /* ok_t0 valid (countdown running)            */
    uint32_t acts;           /* pending device actions (wf_take_acts)      */
    uint32_t pre_free;       /* device heap sample after ble_stop          */
    uint32_t pre_largest;
    bool pre_valid;
    uint32_t post_free;      /* device heap sample after esp_wifi_deinit   */
    uint32_t post_largest;
    bool post_valid;
} wf_ctx_t;

/* ---- lifecycle ---------------------------------------------------------- */
void wf_init(wf_ctx_t *c, const wf_io_t *io);

/* Boot read of the NVS wifi namespace: logs `wf: nvs load has=<0|1>`; copies the saved
 * home SSID (when present) for the WF_DONE-from-NVS screen. */
void wf_boot_load(wf_ctx_t *c, bool has_creds, const char *ssid, size_t len);

/* Device supplies the AP SSID (`AIPassport-XXXX`, <=16 chars) before the
 * first enter.  Longer strings are rejected (SPEC U2 hard limit). */
bool wf_set_ap_ssid(wf_ctx_t *c, const char *ap_ssid);

/* Device samples pre heap (free, largest) after ble_stop / before
 * esp_wifi_init and stores it for the leave line. */
void wf_set_pre(wf_ctx_t *c, uint32_t free_b, uint32_t largest);
void wf_set_post(wf_ctx_t *c, uint32_t free_b, uint32_t largest);

/* Enter the card from HOME sel=2 (OK): has=0 -> WF_AP + new password +
 * WF_ACT_AP_START; has=1 -> WF_DONE (no AP, no act). */
wf_scene_t wf_enter(wf_ctx_t *c, uint32_t now_ms);

/* AP came up (esp_wifi_start OK): logs `wf: ap start ...`, starts the
 * 300 s window. */
void wf_ap_started(wf_ctx_t *c, uint32_t now_ms, uint8_t channel);

/* Device -> SM events */
wf_scene_t wf_client_connected(wf_ctx_t *c, uint8_t cur);
wf_scene_t wf_client_disconnected(wf_ctx_t *c, uint8_t cur);
wf_scene_t wf_form_post(wf_ctx_t *c, const char *ssid, size_t ssid_len,
                        const char *pass, size_t pass_len);
wf_scene_t wf_sta_connect(wf_ctx_t *c, uint32_t now_ms);
wf_scene_t wf_sta_ok(wf_ctx_t *c, const char *ip, uint32_t now_ms);
wf_scene_t wf_sta_fail(wf_ctx_t *c, int reason_code);
wf_scene_t wf_sta_guard_timeout(wf_ctx_t *c);

/* Pure POST validation; returns the `wf: form bad` reason or NULL. */
const char *wf_form_check(const char *ssid, size_t ssid_len, const char *pass,
                          size_t pass_len);

/* Log helpers (SPEC §4.5) */
void wf_log_route(wf_ctx_t *c, const char *path, int code);
void wf_log_form_post(wf_ctx_t *c, size_t ssid_len, size_t pass_len);
void wf_log_form_bad(wf_ctx_t *c, const char *reason);
void wf_log_nvs_write_fail(wf_ctx_t *c);
void wf_log_qr_draw(wf_ctx_t *c, uint32_t ms);
void wf_log_heap_qr(wf_ctx_t *c, uint32_t ap_free, uint32_t httpd_free,
                    uint32_t qr_free, uint32_t free_b, uint32_t min_b);
void wf_log_heap_leave(wf_ctx_t *c, uint32_t min_b);
void wf_log_ap_stop(wf_ctx_t *c);        /* AP on -> off, once            */

/* Keys inside the card (short presses; LONG_OK is cardhome's leave path). */
wf_scene_t wf_key(wf_ctx_t *c, wf_key_t key, uint32_t now_ms);

/* Periodic tick: AP window, STA guard, WF_OK countdown. */
wf_scene_t wf_tick(wf_ctx_t *c, uint32_t now_ms);

/* Leave the card (long OK / OFF wake): `wf: ap stop` when the AP is on,
 * `wf: radio off`, requests WF_ACT_RADIO_OFF. */
void wf_leave(wf_ctx_t *c);

uint32_t wf_take_acts(wf_ctx_t *c);
bool wf_take_dirty(wf_ctx_t *c);
bool wf_power_suppressed(const wf_ctx_t *c);   /* WF_AP / WF_WAIT / WF_JOIN */

/* ---- pure helpers (host-tested) ----------------------------------------- */
void wf_gen_pass(wf_ctx_t *c);            /* 8 chars [A-Za-z0-9], differs */
void wf_pw_h(const char *pass, char out[WF_PW_H_LEN + 1]);
void wf_sha256(const uint8_t *data, size_t len, uint8_t out[32]);
void wf_sha256_hex(const uint8_t *data, size_t len, char out[65]);
const char *wf_reason_str(int reason_code, wf_fail_kind_t *kind);
/* AIPassport-XXXX from the STA MAC tail (bytes 4..5, uppercase hex). */
bool wf_format_ap_ssid(const uint8_t mac[6], char out[WF_AP_SSID_MAX + 1]);

#endif /* WIFI_SM_H */
