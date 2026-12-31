// main.c - CARDHOME-V1 card home: Face / PokeMCP card stack + card pages.
//
// Derivative application for the FoloToy AI Passport (ESP32-C3, ESP-IDF
// 5.5.3, no PSRAM). All screens and interactions are original to this app
// (the baseline demo test shell was removed with main/demo.h).
//
// Layers:
//   cardhome_sm.c  pure-logic UI state machine (host-tested L0):
//                  gesture x state matrix, animation window, HAPPY,
//                  idle power layer, last_card NVS contract, §7.4 logs
//   app_render.c   V1 renderer (BONE-GRAPHITE palette, geometry C,
//                  animation contract A frames, 8-row band text compose)
//   cardhome_sm.c  emits log lines + render/power requests; this file owns
//                  the deadline-paced 50 ms task, the key ring drain,
//                  NVS/battery/BLE ports and the debug-variant gates.
//
// CONFIG_* gates below need the generated Kconfig header.
#include "sdkconfig.h"

#include <string.h>

#include "app_render.h"
#include "cardhome_sm.h"
#include "clk_sm.h"              /* v0.6 CARD_CLOCK pure state machine     */
#include "clk_port.h"            /* v0.6 CARD_CLOCK device port            */
#if CONFIG_MOCHI_CLK_TEST
#include "clk_seam.h"            /* v0.6 debug seam: clk# console cmds     */
#endif
#include "wifi_sm.h"
#include "wifi_port.h"
#include "wifiset_golden.h"
#if CONFIG_MOCHI_DEBUG_DUMP
#include "capture_port.h"        /* debug variant: MODP streaming dump port */
#endif
#include "ble_card_sync.h"
#include "bsp.h"                 /* fw logic layer types (fw/include)      */
#include "bsp_battery.h"         /* repo BSP: CW2017 fuel gauge            */
#include "app_button.h"          /* repo key adapter, plain PORT_BTN_*     */
#include "bsp_display.h"         /* repo BSP: ST7789 + backlight           */
#include "power.h"               /* fw power policy (panel/backlight order)*/
#include "state_machine.h"       /* fw_state_t for the BLE ACK byte 1      */

#include "esp_log.h"
#include "esp_random.h"          /* esp_fill_random() for the AP password  */
#include "esp_system.h"          /* esp_get_free_heap_size() (AC-19)       */
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* app_ble.c */
const sync_io_t *mochi_ble_io(void);
esp_err_t mochi_ble_start(sync_ctx_t *sync);
void mochi_ble_pump(void);
void mochi_ble_stop(void);
bool mochi_ble_is_stopped(void);
bool mochi_ble_load_stored(uint8_t *buf, size_t *len, uint32_t *seq);

static const char *TAG = "mochi";

/* app_button.h plain ids must match the frozen fw bsp_btn_t enum */
_Static_assert((int)BSP_BTN_NONE  == PORT_BTN_NONE,  "btn id drift");
_Static_assert((int)BSP_BTN_LEFT  == PORT_BTN_LEFT,  "btn id drift");
_Static_assert((int)BSP_BTN_RIGHT == PORT_BTN_RIGHT, "btn id drift");
_Static_assert((int)BSP_BTN_OK    == PORT_BTN_OK,    "btn id drift");
_Static_assert((int)BSP_BTN_BACK  == PORT_BTN_BACK,  "btn id drift");

#define LOOP_MS          CH_TICK_MS   /* 50 ms deadline-paced tick (SPEC v1.1 §7.8 ⑤) */
#define BATTERY_EVERY_MS 1000u
#define LAST_CARD_KEY    "last_card"
#define NVS_NAMESPACE    "mochi"

static ch_ctx_t   s_ctx;
static sync_ctx_t s_sync;
static wf_ctx_t   s_wf;          /* WIFISET-V1 card sub-state machine      */
static bool       s_ble_stopped; /* BLE torn down for the WiFi card        */
static uint8_t    s_battery_pct;
static uint16_t   s_draw_error_logged;

/* v0.6 CARD_CLOCK: clock state machine + scene bookkeeping.
 * s_clk_in_clock is true from the enter tick to the leave tick (ui: back or
 * power=off); s_clk_entering marks the enter paint for the P(enter) line. */
static clk_ctx_t  s_clk;
static bool       s_clk_in_clock;
static bool       s_clk_entering;
static bool       s_clk_has_creds;
static char       s_clk_ssid[33];
static char       s_clk_pass[65];

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* ------------------------------ ports ---------------------------------- */

static void sm_log(void *user, const char *line)
{
    (void)user;
    ESP_LOGI(TAG, "%s", line);
}

/* clk_sm log sink: identical surface (`mochi: clk: ...`). */
static void clk_log_sink(void *user, const char *line)
{
    (void)user;
    ESP_LOGI(TAG, "%s", line);
}

/* AC-16 / §7.2: write only last_card, single set+commit attempt. */
static bool sm_save_last_card(void *user, uint8_t value)
{
    (void)user;
#if CONFIG_MOCHI_FAULT_LAST_CARD_WRITE_FAIL_ONCE
    static bool s_failed_once;
    if (!s_failed_once) {
        s_failed_once = true;
        ESP_LOGW(TAG, "fault injection: last_card write fails once");
        return false;
    }
#endif
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    esp_err_t err = nvs_set_u8(h, LAST_CARD_KEY, value);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err == ESP_OK;
}

/* WIFISET-V1: AP password entropy from the hardware RNG (io.rng port). */
static void wf_rng(void *user, uint8_t *out, size_t n)
{
    (void)user;
    esp_fill_random(out, n);
}

/* AC-01 / AC-02 / AC-03: read + classify last_card (never erases NVS). */
static ch_restore_t read_last_card(uint8_t *out_sel)
{
    *out_sel = 0;
#if CONFIG_MOCHI_FAULT_LAST_CARD_MISSING
    return ch_classify_last_card(CH_NVS_NOT_FOUND, 0, 0, out_sel);
#elif CONFIG_MOCHI_FAULT_LAST_CARD_GARBAGE
    /* fixed injected value 0x03 (>=3 -> garbage fallback; 0/1/2 are the
     * three CARD HOME cards of WIFISET-V1) */
    return ch_classify_last_card(CH_NVS_OK, 1, 0x03, out_sel);
#elif CONFIG_MOCHI_FAULT_LAST_CARD_READ_ERROR
    return ch_classify_last_card(CH_NVS_READ_ERROR, 0, 0, out_sel);
#else
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ch_classify_last_card(CH_NVS_NOT_FOUND, 0, 0, out_sel);
    }
    if (err != ESP_OK) {
        return ch_classify_last_card(CH_NVS_READ_ERROR, 0, 0, out_sel);
    }
    uint8_t v = 0;
    size_t len = sizeof(v);
    err = nvs_get_u8(h, LAST_CARD_KEY, &v);
    nvs_close(h);
    if (err == ESP_OK) {
        return ch_classify_last_card(CH_NVS_OK, len, v, out_sel);
    }
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ch_classify_last_card(CH_NVS_NOT_FOUND, 0, 0, out_sel);
    }
    if (err == ESP_ERR_NVS_TYPE_MISMATCH) {
        return ch_classify_last_card(CH_NVS_TYPE_MISMATCH, 0, 0, out_sel);
    }
    if (err == ESP_ERR_NVS_INVALID_LENGTH) {
        return ch_classify_last_card(CH_NVS_LEN_MISMATCH, 0, 0, out_sel);
    }
    return ch_classify_last_card(CH_NVS_READ_ERROR, 0, 0, out_sel);
#endif
}

/* BLE Card Sync ACK byte 1 keeps the fw_state_t power-level vocabulary. */
static fw_state_t map_fw_state(const ch_ctx_t *c)
{
    if (c->power == CH_PWR_OFF) {
        return ST_A_OUT;
    }
    if (c->power == CH_PWR_DIM) {
        return ST_C_DIM;
    }
    return ST_B_SHELL;
}

static ch_event_t map_key(int port_btn)
{
    switch (port_btn) {
    case PORT_BTN_LEFT:  return CH_EV_UP;
    case PORT_BTN_RIGHT: return CH_EV_DOWN;
    case PORT_BTN_OK:    return CH_EV_OK;
    default:             return CH_EV_LONG_OK;   /* PORT_BTN_BACK */
    }
}

/* --------- AC-14 measurement lines (SPEC v1.2 §7 AC-14, §7.3) ---------- */
/* Release variant only (`CONFIG_MOCHI_DEBUG_DUMP=n`); the debug variant's
 * console bytes and MODP capture stream stay unchanged.  `ms` wraps only
 * render_home_grid()/render_home_grid_partial() (every draw is flushed
 * inside it), so no log I/O is inside the measurement.
 *
 * Frames the state machine marks `measure` (boot first frame, every
 * selection frame, the back-to-home frame) emit exactly one
 * `perf: frame kind=home ms=<u>` line.
 *
 * AC-14 heap segment (N = 30 selections): after the boot heap lines the
 * segment opens with `heap: stage=before_select free=<u>`; every selection
 * frame samples the free heap right before the render and keeps the
 * minimum; after the 30th selection of the segment the terminal lines
 * `heap: stage=select_min free=<u>` and `heap: stage=after_select free=<u>`
 * are printed and the next segment opens immediately (`before_select`). */
#if !CONFIG_MOCHI_DEBUG_DUMP
#define SELECT_SEG_N 30u   /* AC-14: 30 consecutive selections per segment */

static uint32_t s_heap_pre_ui;
static uint32_t s_heap_post_ui;
static bool     s_sel_seg_open;   /* a selection segment is open          */
static uint32_t s_sel_n;          /* selection frames seen in the segment */
static uint32_t s_sel_min;        /* min free heap sampled before render  */

static uint32_t perf_us_to_ms(int64_t us)
{
    return (uint32_t)((us + 500) / 1000);
}

static void select_seg_open(void)
{
    s_sel_seg_open = true;
    s_sel_n = 0;
    s_sel_min = 0xFFFFFFFFu;
    ESP_LOGI(TAG, "heap: stage=before_select free=%u",
             (unsigned)esp_get_free_heap_size());
}

/* Home frame paint with the battery level.  Release variant times it, but
 * only when the state machine flags the frame `measure`; selection frames
 * paint through render_home_grid_partial() (panel + changed cells) and
 * sample the AC-14 heap minimum before the render. */
static void render_home_grid_batt(const ch_render_t *r)
{
    if (r->select) {
        if (!s_sel_seg_open) {
            select_seg_open();
        }
        uint32_t h = (uint32_t)esp_get_free_heap_size();
        if (h < s_sel_min) {
            s_sel_min = h;
        }
    }
    int64_t t0 = esp_timer_get_time();
    if (r->partial) {
        render_home_grid_partial(r->sel, r->avail, s_battery_pct);
    } else {
        render_home_grid(r->sel, r->avail, s_battery_pct);
    }
    int64_t t1 = esp_timer_get_time();
    if (r->measure) {
        ESP_LOGI(TAG, "perf: frame kind=home ms=%u",
                 (unsigned)perf_us_to_ms(t1 - t0));
    }
    if (r->select) {
        s_sel_n++;
        if (s_sel_n >= SELECT_SEG_N) {
            /* AC-14 terminal lines: sampled after the 30th selection frame,
             * before any other log line */
            ESP_LOGI(TAG, "heap: stage=select_min free=%u",
                     (unsigned)s_sel_min);
            ESP_LOGI(TAG, "heap: stage=after_select free=%u",
                     (unsigned)esp_get_free_heap_size());
            select_seg_open();        /* next 30-selection segment opens now */
        }
    }
}
#else
/* debug variant: no perf/heap lines; the partial path is still used */
static void render_home_grid_batt(const ch_render_t *r)
{
    if (r->partial) {
        render_home_grid_partial(r->sel, r->avail, s_battery_pct);
    } else {
        render_home_grid(r->sel, r->avail, s_battery_pct);
    }
}
#endif /* !CONFIG_MOCHI_DEBUG_DUMP */

/* ------------------------- v0.6 CARD_CLOCK loop -------------------------- */

/* Apply the clock state machine's requests: radio actions, the band /
 * battery redraws, the seam full-frame shot and the paired log lines. */
static void clk_apply(const clk_out_t *out)
{
    if (out->act & CLK_ACT_RADIO_ON) {
        if (s_clk_has_creds) {
            clk_port_radio_start(s_clk_ssid, s_clk_pass);
        }
    }
    if (out->act & CLK_ACT_RADIO_STOP) {
        clk_port_radio_stop();           /* silent: fail teardown / abort */
    }
    if (out->ren & CLK_REN_SYNC) {
        int hh = 0, mm = 0, batt = -1;
        bool valid = false;
        clk_sm_display(&s_clk, now_ms(), &hh, &mm, &valid, &batt);
        uint32_t t0 = now_ms();
        render_clock_band(hh, mm, valid);
        uint32_t ms = now_ms() - t0;
        clk_out_t o2;
        memset(&o2, 0, sizeof(o2));
        clk_sm_painted_sync(&s_clk, ms, &o2);
        clk_port_heap("sync_ok");        /* §5.5: ok line before radio off */
        if (o2.act & CLK_ACT_RADIO_OFF_LOG) {
            uint32_t t = now_ms();
            clk_port_radio_stop();
            clk_sm_radio_off_done(&s_clk, now_ms() - t);
            clk_port_heap("radio_off");
        }
    }
    if (out->ren & CLK_REN_FLIP) {
        int hh = 0, mm = 0, batt = -1;
        bool valid = false;
        clk_sm_display(&s_clk, now_ms(), &hh, &mm, &valid, &batt);
        render_clock_band(hh, mm, valid);        /* seam shift: no log */
    }
    if (out->ren & CLK_REN_TICK) {
        int hh = 0, mm = 0, batt = -1;
        bool valid = false;
        clk_sm_display(&s_clk, now_ms(), &hh, &mm, &valid, &batt);
#if CONFIG_MOCHI_DEBUG_DUMP
        bool cap = out->flipcap_capture;
        if (cap) {
            capture_arm();               /* flipcap: this tick redraw only */
        }
#endif
        render_clock_band(hh, mm, valid);
#if CONFIG_MOCHI_DEBUG_DUMP
        if (cap) {
            capture_end_scene();
        }
#endif
        uint32_t done = now_ms();
        clk_sm_tick_painted(&s_clk, done, done);
#if CONFIG_MOCHI_DEBUG_DUMP
        if (cap) {
            capture_disarm_quiet();
        }
#endif
    }
    if (out->ren & CLK_REN_BATT) {
        render_clock_batt(s_clk.batt_disp);
    }
#if CONFIG_MOCHI_DEBUG_DUMP
    if (out->shot) {                     /* clk# shot: full-frame MODP dump */
        int hh = 0, mm = 0, batt = -1;
        bool valid = false;
        clk_sm_display(&s_clk, now_ms(), &hh, &mm, &valid, &batt);
        capture_arm();
        render_clock_card(hh, mm, valid, batt);
        capture_end_scene();
        capture_disarm_quiet();
    }
#endif
    if (out->act & CLK_ACT_RADIO_OFF_LOG) {
        uint32_t t = now_ms();
        clk_port_radio_stop();           /* no-op when the radio is down */
        clk_sm_radio_off_done(&s_clk, now_ms() - t);
        clk_port_heap("radio_off");
    }
}

#if CONFIG_MOCHI_CLK_TEST
/* seam hooks (clk_seam.c drives clk_sm through these) */
static int clk_seam_gate_cb(void *user)
{
    (void)user;
    if (s_ctx.state != CH_ST_CARD_CLOCK) {
        return 1;                        /* notclock */
    }
    if (s_ctx.power == CH_PWR_DIM) {
        return 2;                        /* dim */
    }
    if (s_ctx.power == CH_PWR_OFF) {
        return 3;                        /* off */
    }
    return 0;
}

static uint32_t clk_seam_now_cb(void *user)
{
    (void)user;
    return now_ms();
}

static void clk_seam_log_cb(void *user, const char *line)
{
    (void)user;
    ESP_LOGI(TAG, "%s", line);
}

static void clk_seam_apply_cb(void *user, const clk_out_t *out)
{
    (void)user;
    clk_apply(out);
}

static void clk_seam_start(void)
{
    clk_seam_io_t io = {
        .clk = &s_clk,
        .user = NULL,
        .gate = clk_seam_gate_cb,
        .now_ms = clk_seam_now_cb,
        .log = clk_seam_log_cb,
        .apply = clk_seam_apply_cb,
    };
    clk_seam_bind(&io);
}
#endif /* CONFIG_MOCHI_CLK_TEST */

static void apply_out(const ch_out_t *out)
{
    if (out->power_set) {
        switch (out->power) {
        case CH_PWR_ON:  power_set(PWR_ON);  break;
        case CH_PWR_DIM: power_set(PWR_DIM); break;
        case CH_PWR_OFF: power_set(PWR_OFF); break;
        }
    }
    switch (out->render.kind) {
    case CH_RENDER_HOME_GRID:
        render_home_grid_batt(&out->render);
        break;
    case CH_RENDER_FACE_CARD:
        render_face_card();
        break;
    case CH_RENDER_CLOCK_CARD: {
        /* v0.6 CARD_CLOCK: the inner page draws the big clock band + the
         * battery row (AC-16); the enter paint also emits P(enter) and the
         * follow-up line. */
        int hh = 0, mm = 0, batt = -1;
        bool valid = false;
        uint32_t t0 = now_ms();
        clk_sm_display(&s_clk, t0, &hh, &mm, &valid, &batt);
        render_clock_card(hh, mm, valid, batt);
        uint32_t ms = now_ms() - t0;
        if (s_clk_entering) {
            s_clk_entering = false;
            clk_out_t co;
            memset(&co, 0, sizeof(co));
            clk_sm_painted_enter(&s_clk, now_ms(), ms, &co);
            clk_port_heap("enter");      /* §5.5: after the enter frame */
            clk_apply(&co);
        }
        break;
    }
    case CH_RENDER_POKEMCP_CARD:
        render_pokemcp_card();
        break;
    case CH_RENDER_NONE:
    default:
        break;
    }
    if (render_draw_error_count() != s_draw_error_logged) {
        s_draw_error_logged = (uint16_t)render_draw_error_count();
        ESP_LOGE(TAG, "render draw_error count=%u", (unsigned)s_draw_error_logged);
    }
}

/* --------------------- debug variant: key script (§7.5-3) --------------- */

#if CONFIG_MOCHI_KEY_SCRIPT_ENABLE
static const char *s_script = CONFIG_MOCHI_KEY_SCRIPT;
static const char *s_script_p;
static bool s_script_done;
static bool s_script_have;
static uint32_t s_script_ms;
static ch_event_t s_script_ev;

/* Script format: "ms:EV,ms:EV" with EV in {UP,DOWN,OK,LONG_OK}; the time
 * base is the start of app_task (t=0 at the first tick after boot). */
static bool script_parse_next(void)
{
    if (s_script_p == NULL) {
        s_script_p = s_script;
    }
    while (*s_script_p == ' ' || *s_script_p == ',') {
        s_script_p++;
    }
    if (*s_script_p == '\0') {
        s_script_done = true;
        return false;
    }
    uint32_t ms = 0;
    bool digits = false;
    while (*s_script_p >= '0' && *s_script_p <= '9') {
        ms = ms * 10u + (uint32_t)(*s_script_p - '0');
        s_script_p++;
        digits = true;
    }
    if (!digits || *s_script_p != ':') {
        s_script_done = true;
        return false;
    }
    s_script_p++;
    if (strncmp(s_script_p, "LONG_OK", 7) == 0) {
        s_script_ev = CH_EV_LONG_OK;
        s_script_p += 7;
    } else if (strncmp(s_script_p, "DOWN", 4) == 0) {
        s_script_ev = CH_EV_DOWN;
        s_script_p += 4;
    } else if (strncmp(s_script_p, "UP", 2) == 0) {
        s_script_ev = CH_EV_UP;
        s_script_p += 2;
    } else if (strncmp(s_script_p, "OK", 2) == 0) {
        s_script_ev = CH_EV_OK;
        s_script_p += 2;
    } else {
        s_script_done = true;
        return false;
    }
    s_script_ms = ms;
    s_script_have = true;
    return true;
}

static uint8_t key_script_inject(ch_event_t *evs, uint8_t n, uint32_t t_ms)
{
    while (n < 16 && !s_script_done) {
        if (!s_script_have && !script_parse_next()) {
            break;
        }
        if (t_ms < s_script_ms) {
            break;
        }
        evs[n++] = s_script_ev;
        s_script_have = false;
    }
    return n;
}
#endif /* CONFIG_MOCHI_KEY_SCRIPT_ENABLE */

/* ------------------- debug variant: capture scenes (§7.5-1) ------------- */

#if CONFIG_MOCHI_DEBUG_DUMP && CONFIG_MOCHI_DUMP_ON_BOOT
/* CARDHOME-V0.6 capture scene list (host golden: mocks-v06 / manifest v06).
 * The boot frame (scene 1 of the dump) was already closed before this table
 * runs.  HOME_GRID scenes use the fixed golden parameter set (wifiset_golden.h
 * battery 98) and the same available[4] masks as the host golden: S1..S4 =
 * all available (sel 0..3), S5 = sel 2 preparing, S9 = sel 0 with PokeMCP
 * preparing; then the card pages (Face, the six clk_card_* clock frames,
 * PokeMCP) and the 8 WiFi Setting scenes (WIFISET-V1 regression, unchanged).
 * `v06_home_off` is not a rendered frame (power OFF switches the panel off),
 * so it has no dump scene. */
#define V06_AVAIL_NO_POKE  (uint8_t)(V06_AVAIL_ALL & ~V06_AVAIL_POKEMCP)

static const struct {
    uint8_t kind;       /* 0 HOME, 1 face, 2 clock, 3 pokemcp, 4 wifi */
    uint8_t sel;        /* HOME sel; clock hh                          */
    uint8_t avail;      /* HOME avail; clock mm                        */
    uint8_t extra;      /* wifi scene; clock: 0 valid, 1 unsync        */
    int8_t batt;        /* clock: battery pct (-1 = none)              */
} s_v06_scenes[] = {
    { 0, 0, V06_AVAIL_ALL, 0, 0 },        /* v06_home_face (S1)              */
    { 0, 1, V06_AVAIL_ALL, 0, 0 },        /* v06_home_clock (S2)             */
    { 0, 2, V06_AVAIL_ALL, 0, 0 },        /* v06_home_pokemcp (S3)           */
    { 0, 3, V06_AVAIL_ALL, 0, 0 },        /* v06_home_wifi (S4)              */
    { 0, 2, V06_AVAIL_NO_POKE, 0, 0 },    /* v06_home_poke_preparing (S5)    */
    { 0, 0, V06_AVAIL_NO_POKE, 0, 0 },    /* v06_home_poke_preparing_unselected (S9) */
    { 1, 0, V06_AVAIL_ALL, 0, 0 },        /* v06_entered_face (S8)           */
    { 2, 15, 4, 0, 70 },                  /* clk_card_1504 (70 %)            */
    { 2, 9, 5, 0, -1 },                   /* clk_card_0905 (--%)             */
    { 2, 10, 0, 0, 100 },                 /* clk_card_1000 (100 %)           */
    { 2, 0, 0, 1, 70 },                   /* clk_card_unsync (--:--)         */
    { 2, 23, 59, 0, 70 },                 /* clk_card_2359                   */
    { 2, 0, 0, 0, 70 },                   /* clk_card_0000                   */
    { 3, 0, V06_AVAIL_ALL, 0, 0 },        /* v06_entered_pokemcp             */
    { 4, 0, 0, WIFI_SCENE_QR, 0 },            /* ws_qr            */
    { 4, 0, 0, WIFI_SCENE_WAIT, 0 },          /* ws_wait          */
    { 4, 0, 0, WIFI_SCENE_JOIN, 0 },          /* ws_join          */
    { 4, 0, 0, WIFI_SCENE_DONE, 0 },          /* ws_ok (WF_DONE)  */
    { 4, 0, 0, WIFI_SCENE_FAIL_PASS, 0 },     /* ws_fail_pass     */
    { 4, 0, 0, WIFI_SCENE_FAIL_NOTFOUND, 0 }, /* ws_fail_notfound */
    { 4, 0, 0, WIFI_SCENE_FAIL_OTHER, 0 },    /* ws_fail_other    */
    { 4, 0, 0, WIFI_SCENE_TIMEOUT, 0 },       /* ws_timeout       */
};

static void capture_v06_scenes(void)
{
    int n = (int)(sizeof(s_v06_scenes) / sizeof(s_v06_scenes[0]));
    for (int i = 0; i < n; i++) {
        switch (s_v06_scenes[i].kind) {
        case 0:
            render_home_grid(s_v06_scenes[i].sel, s_v06_scenes[i].avail,
                             WIFISET_GOLDEN_BATTERY);
            break;
        case 1:
            render_face_card();
            break;
        case 2:
            /* clk_card_*: battery 70 % except 0905 (--%, none) and 1000 (100 %) */
            render_clock_card(s_v06_scenes[i].sel, s_v06_scenes[i].avail,
                              s_v06_scenes[i].extra == 0,
                              s_v06_scenes[i].batt);
            break;
        case 3:
            render_pokemcp_card();
            break;
        default: {
            wifi_view_t v;
            v.scene = (wifi_scene_t)s_v06_scenes[i].extra;
            v.ap_ssid = WIFISET_GOLDEN_AP_SSID;
            v.ap_pass = WIFISET_GOLDEN_AP_PASS;
            v.ssid = WIFISET_GOLDEN_SSID;
            v.ip = WIFISET_GOLDEN_IP;
            render_wifi(&v);
            break;
        }
        }
        capture_end_scene();
    }
}
#endif /* CONFIG_MOCHI_DEBUG_DUMP && CONFIG_MOCHI_DUMP_ON_BOOT */

/* SPEC v0.6 §11 R2: available[4] source.  Release build: all four cards
 * are available (Face, Clock, the PokeMCP placeholder page, WiFi Setting).
 * The preparing states S5/S9 come from the debug fault gate that clears the
 * PokeMCP bit (CONFIG_MOCHI_FAULT_CARD_DISABLE_MASK, default 0). */
static uint8_t card_avail_mask(void)
{
    uint8_t mask = V06_AVAIL_ALL;
#ifdef CONFIG_MOCHI_FAULT_CARD_DISABLE_MASK
    mask = (uint8_t)(mask & ~(uint8_t)CONFIG_MOCHI_FAULT_CARD_DISABLE_MASK);
#endif
    return mask;
}

/* ------------------------------ app task -------------------------------- */

static void app_task(void *arg)
{
    (void)arg;
    uint32_t t0 = now_ms();
    /* idle counts from the task start: boot render / debug dump time is
     * not idle time (AC-17) */
    s_ctx.last_tick_ms = t0;
    uint32_t last_battery = t0;
    /* deadline pacing (SPEC §7.8 ⑤): the loop runs on a fixed 50 ms grid
     * in esp_timer microseconds, not render + tick.  Each iteration sleeps
     * to the next grid point; an overrunning frame eats the slack instead
     * of shifting the grid (e stays nominal, D10). */
    int64_t loop_next_us = esp_timer_get_time();

    for (;;) {
        uint32_t now = now_ms();
        ch_event_t evs[16];
        uint8_t n = 0;
        int key;

        while (n < 16 && mochi_button_poll(&key)) {
            if (key != PORT_BTN_NONE) {
                evs[n++] = map_key(key);
            }
        }
#if CONFIG_MOCHI_KEY_SCRIPT_ENABLE
        n = key_script_inject(evs, n, now - t0);
#endif

        ch_power_t prev_power = s_ctx.power;
        ch_out_t out;
        ch_tick(&s_ctx, evs, n, now, &out);
        /* WIFISET-V1: entering the card stops BLE once, then the pre heap
         * sample is taken before esp_wifi_init (SPEC §4.5). */
        if (out.wifi_enter) {
            if (!s_ble_stopped) {
                mochi_ble_stop();
                s_ble_stopped = true;
                s_sync.advertising = false;
                s_sync.window_left_ms = 0;
            }
            wifiset_on_enter(&s_wf);
        }
        wifiset_apply_acts(&s_wf, now);
        wifiset_poll(&s_wf, now);
        wifiset_apply_acts(&s_wf, now);
        /* v0.6 CARD_CLOCK: scene boundaries.  Enter = first tick in the
         * clock page with the screen on; leave = ui: back or OFF.  The
         * enter decision runs before apply_out so the first frame is
         * already --:-- or HH:MM. */
        bool in_clock = (s_ctx.state == CH_ST_CARD_CLOCK &&
                         s_ctx.power != CH_PWR_OFF);
        bool clk_left = false;
        bool clk_left_off = false;
        if (in_clock && !s_clk_in_clock) {
            s_clk_in_clock = true;
            s_clk_has_creds = clk_port_creds(s_clk_ssid, sizeof s_clk_ssid,
                                             s_clk_pass, sizeof s_clk_pass);
            clk_sm_enter(&s_clk, now, s_clk_has_creds);
            clk_sm_batt_enter(&s_clk, now, clk_port_batt_soc());
            s_clk_entering = true;
        } else if (!in_clock && s_clk_in_clock) {
            clk_out_t co;
            memset(&co, 0, sizeof(co));
            s_clk_in_clock = false;
            clk_left = true;
            clk_left_off = (s_ctx.state == CH_ST_CARD_CLOCK &&
                            s_ctx.power == CH_PWR_OFF);
            if (clk_sm_leave_reason(&s_clk, now,
                                    clk_left_off ? "off" : "home", &co)) {
                clk_apply(&co);
            }
        }
        apply_out(&out);
        if (clk_left && !clk_left_off) {
            clk_port_heap("exit");       /* §5.5: leave completed (back) */
        }
        if (s_clk_in_clock) {
            clk_events_t cev;
            clk_out_t co;
            memset(&co, 0, sizeof(co));
            clk_port_poll(&cev);
            /* Re-read the clock after the paint: apply_out() can take a
             * whole frame and clk_sm_painted_enter() stamps start_mono with
             * the POST-paint clock (2026-12-28 RAK-15 device bug: ticking
             * with the pre-paint `now` wrapped the 15 s guard). */
            uint32_t cnow = now_ms();
            clk_sm_tick(&s_clk, cnow, &cev, &co);
            if (clk_sm_batt_due(&s_clk, cnow)) {
                clk_sm_batt_feed(&s_clk, cnow, clk_port_batt_soc(), &co);
            }
            clk_apply(&co);
        }
#if CONFIG_MOCHI_CLK_TEST
        clk_seam_pump();
#endif
        if (s_ctx.state == CH_ST_CARD_WIFISET && wf_take_dirty(&s_wf)) {
            wifiset_paint(&s_wf);
        }

        if (!s_ble_stopped && prev_power == CH_PWR_OFF &&
            s_ctx.power == CH_PWR_ON) {
            /* wake from OFF (old A_OUT wake): open the BLE sync window */
            sync_start_window(&s_sync, SYNC_ADV_WINDOW_MS);
        }

        if (now - last_battery >= BATTERY_EVERY_MS) {
            last_battery = now;
            uint8_t b = bsp_battery_pct();
            if (b != s_battery_pct) {
                s_battery_pct = b;
                if (s_ctx.state == CH_ST_HOME_GRID) {
                    /* battery redraw: render only, never a measured frame
                     * (AC-14: no perf line); full frame */
                    render_home_grid(s_ctx.sel, s_ctx.avail, s_battery_pct);
                }
            }
        }

        if (!s_ble_stopped) {
            mochi_ble_pump();
            sync_set_state(&s_sync, map_fw_state(&s_ctx));
            sync_tick(&s_sync, LOOP_MS);
        }

        loop_next_us += (int64_t)LOOP_MS * 1000;
        int64_t rem_us = loop_next_us - esp_timer_get_time();
        if (rem_us > 0) {
            /* whole-tick sleep, rounded up: the grid stays anchored */
            vTaskDelay(pdMS_TO_TICKS((uint32_t)((rem_us + 999) / 1000)));
        } else {
            taskYIELD();             /* grid already behind: catch up */
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "mochi boot");

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    /* WIFISET-V1: boot read of the NVS wifi namespace (`wf: nvs load has=`),
     * the AP SSID from the STA MAC tail, then the wf state machine. */
    wf_io_t wio = { sm_log, NULL, wf_rng, NULL };
    wf_init(&s_wf, &wio);
    (void)wifiset_boot(&s_wf);
    char ap_ssid[WF_AP_SSID_MAX + 1];
    if (wifiset_make_ap_ssid(ap_ssid)) {
        (void)wf_set_ap_ssid(&s_wf, ap_ssid);
    }

    ESP_ERROR_CHECK(bsp_display_init());
#if CONFIG_MOCHI_DEBUG_DUMP
    /* wrap the esp_lcd port with the MODP streaming port BEFORE render_init:
     * capture resolves render_port_esp_lcd(), which registers the SPI
     * color-trans-done callback on bsp_display_io() (must exist already). */
    render_attach_port(render_port_capture());
#if !CONFIG_MOCHI_DUMP_ON_BOOT
    /* DEBUG_DUMP without the boot dump (SPEC §7.5-1 Kconfig gate): the
     * capture port boots armed, so disarm before the first draw - nothing
     * is captured or streamed (re-arming is not part of V1). */
    capture_disarm();
#endif
#endif
#if !CONFIG_MOCHI_DEBUG_DUMP
    s_heap_pre_ui = (uint32_t)esp_get_free_heap_size();   /* SPEC §7.4 pre_ui  */
#endif
    render_init();
#if !CONFIG_MOCHI_DEBUG_DUMP
    s_heap_post_ui = (uint32_t)esp_get_free_heap_size();  /* SPEC §7.4 post_ui */
#endif

    /* CW2017 fuel gauge; a missing chip only degrades the battery readout */
    if (bsp_battery_init() != ESP_OK) {
        ESP_LOGW(TAG, "fuel gauge init failed; battery readout disabled");
    }
    s_battery_pct = bsp_battery_pct();

    if (!mochi_button_init()) {
        ESP_LOGE(TAG, "button init failed; navigation disabled");
    }

    /* BLE card sync (unchanged contract): stored seq only; V1 shows no
     * postcard, the blob stays in NVS untouched (AC-18). */
    uint8_t blob[SYNC_CARD_MAX];
    size_t len = sizeof(blob);
    uint32_t stored_seq = 0;
    (void)mochi_ble_load_stored(blob, &len, &stored_seq);
    sync_init(&s_sync, mochi_ble_io(), stored_seq);
    if (mochi_ble_start(&s_sync) != ESP_OK) {
        ESP_LOGE(TAG, "BLE start failed; sync disabled for this boot");
    }

    power_io_t pio = {
        bsp_backlight_set,
        bsp_panel_on,
        bsp_panel_off,
    };
    power_init(&pio);

#if CONFIG_MOCHI_DEBUG_DUMP && CONFIG_MOCHI_DEBUG_COLORPAGE && CONFIG_MOCHI_DUMP_ON_BOOT
    /* optional first scene: 5-color self-test page (default n) */
    render_colorpage();
    capture_end_scene();
#endif

    /* AC-01/02/03: restore last_card once, before the first render */
    ch_io_t io = { sm_log, NULL, sm_save_last_card, NULL };
    ch_init(&s_ctx, &io);
    s_ctx.wf = &s_wf;
    ch_set_available(&s_ctx, card_avail_mask());
    uint8_t sel = 0;
    ch_restore_t reason = read_last_card(&sel);
    ch_out_t boot_out;
    ch_boot(&s_ctx, reason, sel, now_ms(), &boot_out);
    apply_out(&boot_out);            /* boot HOME_GRID frame (v06_home_*) */
#if !CONFIG_MOCHI_DEBUG_DUMP
    /* AC-14 boot order: perf -> pre_ui -> post_ui -> before_select */
    ESP_LOGI(TAG, "heap: stage=pre_ui free=%u", (unsigned)s_heap_pre_ui);
    ESP_LOGI(TAG, "heap: stage=post_ui free=%u", (unsigned)s_heap_post_ui);
    select_seg_open();               /* first 30-selection segment opens */
#endif

#if CONFIG_MOCHI_DEBUG_DUMP && CONFIG_MOCHI_DUMP_ON_BOOT
    capture_end_scene();             /* close the boot home frame */
    capture_v06_scenes();            /* 22 scenes (v0.6 manifest)          */
    capture_disarm();
    /* the console dump is done; show the real screen again */
    render_home_grid(s_ctx.sel, s_ctx.avail, s_battery_pct);
#endif

    clk_sm_init(&s_clk, clk_log_sink, NULL);
#if CONFIG_MOCHI_CLK_TEST
    clk_seam_start();
#endif

    if (xTaskCreate(app_task, "mochi_app", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "app task creation failed");
    }
}
