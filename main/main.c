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

/* ------------- AC-19 measurement lines (SPEC §7.4, v0.6.2/v0.6.3) ------ */
/* Release variant only (`CONFIG_MOCHI_DEBUG_DUMP=n`); the debug variant's
 * console bytes and MODP capture stream stay unchanged.  `ms` wraps only
 * render_home() (every band is drawn and flush_wait'ed inside it), so no
 * log I/O is inside the measurement.  Intermediate-frame timings are kept
 * in RAM and printed after the `ui: commit` line (SPEC §7.4 line-order).
 * v0.6.3 Q2: only the frames the state machine marks `measure` (boot first
 * frame, animation frames, commit terminal frame) are timed and logged --
 * wake / back / battery redraws call render_home() without `perf:` lines. */
#if !CONFIG_MOCHI_DEBUG_DUMP
static struct {
    const char *dir;        /* "fwd" | "rev" */
    uint16_t e;
    uint32_t ms;
    uint32_t t;             /* ms from `ui: select` to render start (AC-04) */
} s_perf_anim[CH_ANIM_FRAMES];
static uint8_t  s_perf_anim_n;
static uint32_t s_heap_pre_ui;
static uint32_t s_heap_post_ui;
static uint32_t s_heap_before_switch;   /* AC-08: sampled when the window opens */
static uint32_t s_heap_anim_min;        /* min over the 3 intermediate frames  */
static uint32_t s_heap_after_anim;      /* after the commit terminal frame     */
static bool     s_anim_window;          /* inside an animation window          */

static uint32_t perf_us_to_ms(int64_t us)
{
    return (uint32_t)((us + 500) / 1000);
}

/* Animation frames are buffered and printed after the `ui: commit` line in
 * the SPEC §7.4 order: perf anim x3 -> perf home -> heap before_switch ->
 * heap anim_min -> heap after_anim.  The boot frame prints the home line
 * only (no animation window open). */
static void perf_frame_home(int from, int to, int e, uint32_t ms, uint32_t t_ms)
{
    if (from != to && e < V1_ANIM_T_MS) {
        if (s_perf_anim_n < CH_ANIM_FRAMES) {
            s_perf_anim[s_perf_anim_n].dir = (to > from) ? "fwd" : "rev";
            s_perf_anim[s_perf_anim_n].e = (uint16_t)e;
            s_perf_anim[s_perf_anim_n].ms = ms;
            s_perf_anim[s_perf_anim_n].t = t_ms;
            s_perf_anim_n++;
        }
        return;
    }
    for (uint8_t i = 0; i < s_perf_anim_n; i++) {
        ESP_LOGI(TAG, "perf: frame kind=anim dir=%s e=%u ms=%u t=%u",
                 s_perf_anim[i].dir, (unsigned)s_perf_anim[i].e,
                 (unsigned)s_perf_anim[i].ms, (unsigned)s_perf_anim[i].t);
    }
    s_perf_anim_n = 0;
    ESP_LOGI(TAG, "perf: frame kind=home ms=%u", (unsigned)ms);
    if (s_anim_window) {
        s_anim_window = false;
        ESP_LOGI(TAG, "heap: stage=before_switch free=%u",
                 (unsigned)s_heap_before_switch);
        ESP_LOGI(TAG, "heap: stage=anim_min free=%u",
                 (unsigned)s_heap_anim_min);
        ESP_LOGI(TAG, "heap: stage=after_anim free=%u",
                 (unsigned)s_heap_after_anim);
    }
}

/* Home frame paint with the battery level.  Release variant times it, but
 * only when the state machine flags the frame `measure` (SPEC §7.4); anim
 * frames and the commit terminal frame paint through the band-compose
 * partial path (§7.8 ④) and sample `anim_min` / `after_anim`. */
static void render_home_batt(const ch_render_t *r)
{
    bool anim = (r->from != r->to && r->e < V1_ANIM_T_MS);
    if (!r->measure) {
        if (r->partial) {
            render_home_partial(r->from, r->to, r->e, s_battery_pct);
        } else {
            render_home(r->from, r->to, r->e, s_battery_pct);
        }
        return;
    }
    if (anim) {
        /* AC-08 anim_min: before render_home() of each intermediate frame */
        uint32_t h = (uint32_t)esp_get_free_heap_size();
        if (h < s_heap_anim_min) {
            s_heap_anim_min = h;
        }
    }
    int64_t t0 = esp_timer_get_time();
    if (r->partial) {
        render_home_partial(r->from, r->to, r->e, s_battery_pct);
    } else {
        render_home(r->from, r->to, r->e, s_battery_pct);
    }
    int64_t t1 = esp_timer_get_time();
    if (!anim && s_anim_window) {
        /* AC-08 after_anim: terminal frame returned, before any log line */
        s_heap_after_anim = (uint32_t)esp_get_free_heap_size();
    }
    perf_frame_home(r->from, r->to, r->e, perf_us_to_ms(t1 - t0), r->t_ms);
}
#else
/* debug variant: no perf/heap lines; partial path still used (AC-17 ②) */
static void render_home_batt(const ch_render_t *r)
{
    if (r->partial) {
        render_home_partial(r->from, r->to, r->e, s_battery_pct);
    } else {
        render_home(r->from, r->to, r->e, s_battery_pct);
    }
}
#endif /* !CONFIG_MOCHI_DEBUG_DUMP */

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
    case CH_RENDER_HOME:
        render_home_batt(&out->render);
        break;
    case CH_RENDER_FACE_CARD:
        render_face_card();
        break;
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
/* WIFISET-V1 §3 manifest scene_order (29 scenes: 11 static + 18 animation).
 * The boot frame (scene 1 of the dump, compared against ws_home_face like
 * RAK-4's v11_boot_home) was already closed before this table runs.
 * Static: 3 settled Home frames + 8 WiFi Setting scenes; animation: the 6
 * directed 3-card transitions (0->1, 1->2, 2->0, 1->0, 2->1, 0->2) x
 * e = 45/90/135.  Every animation scene is the full `from` frame followed
 * by the band-compose partial frame (same self-contained pattern as RAK-4).
 * The WiFi scenes use the fixed golden parameter set (wifiset_golden.h) so
 * the device dump and the host golden match pixel for pixel. */
static const struct {
    uint8_t kind;       /* 0 home full, 3 home anim, 4 wifi scene           */
    uint8_t from, to;
    int16_t e;
    uint8_t wifi_scene;
} s_ws_scenes[29] = {
    { 0, 0, 0, 180, 0 },   /* ws_home_face        */
    { 0, 1, 1, 180, 0 },   /* ws_home_poke        */
    { 0, 2, 2, 180, 0 },   /* ws_home_wifi        */
    { 4, 0, 0,   0, WIFI_SCENE_QR },            /* ws_qr             */
    { 4, 0, 0,   0, WIFI_SCENE_WAIT },          /* ws_wait           */
    { 4, 0, 0,   0, WIFI_SCENE_JOIN },          /* ws_join           */
    { 4, 0, 0,   0, WIFI_SCENE_DONE },          /* ws_ok (WF_DONE)   */
    { 4, 0, 0,   0, WIFI_SCENE_FAIL_PASS },     /* ws_fail_pass      */
    { 4, 0, 0,   0, WIFI_SCENE_FAIL_NOTFOUND }, /* ws_fail_notfound  */
    { 4, 0, 0,   0, WIFI_SCENE_FAIL_OTHER },    /* ws_fail_other     */
    { 4, 0, 0,   0, WIFI_SCENE_TIMEOUT },       /* ws_timeout        */
    { 3, 0, 1,  45, 0 }, { 3, 0, 1,  90, 0 }, { 3, 0, 1, 135, 0 },
    { 3, 1, 2,  45, 0 }, { 3, 1, 2,  90, 0 }, { 3, 1, 2, 135, 0 },
    { 3, 2, 0,  45, 0 }, { 3, 2, 0,  90, 0 }, { 3, 2, 0, 135, 0 },
    { 3, 1, 0,  45, 0 }, { 3, 1, 0,  90, 0 }, { 3, 1, 0, 135, 0 },
    { 3, 2, 1,  45, 0 }, { 3, 2, 1,  90, 0 }, { 3, 2, 1, 135, 0 },
    { 3, 0, 2,  45, 0 }, { 3, 0, 2,  90, 0 }, { 3, 0, 2, 135, 0 },
};

static void capture_wifiset_scenes(void)
{
    for (int i = 0; i < 29; i++) {
        uint8_t kind = s_ws_scenes[i].kind;
        uint8_t from = s_ws_scenes[i].from;
        uint8_t to = s_ws_scenes[i].to;
        int16_t e = s_ws_scenes[i].e;
        if (kind == 0) {
            render_home(from, to, e, s_battery_pct);
        } else if (kind == 4) {
            wifi_view_t v;
            v.scene = (wifi_scene_t)s_ws_scenes[i].wifi_scene;
            v.ap_ssid = WIFISET_GOLDEN_AP_SSID;
            v.ap_pass = WIFISET_GOLDEN_AP_PASS;
            v.ssid = WIFISET_GOLDEN_SSID;
            v.ip = WIFISET_GOLDEN_IP;
            render_wifi(&v);
        } else {
            /* self-contained animation scene: settled `from` frame in
             * full, then the band-compose partial frame `e` */
            render_home(from, from, V1_ANIM_T_MS, s_battery_pct);
            render_home_partial(from, to, e, s_battery_pct);
        }
        capture_end_scene();
    }
}
#endif /* CONFIG_MOCHI_DEBUG_DUMP && CONFIG_MOCHI_DUMP_ON_BOOT */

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
#if !CONFIG_MOCHI_DEBUG_DUMP
        if (s_ctx.state == CH_ST_HOME_ANIM && !s_anim_window) {
            /* AC-08 before_switch: sampled when the window opens, in the
             * same BLE state as the animation; anim_min starts here and
             * only the 3 intermediate frames may lower it. */
            s_heap_before_switch = (uint32_t)esp_get_free_heap_size();
            s_heap_anim_min = s_heap_before_switch;
            s_anim_window = true;
        }
#endif
        apply_out(&out);
        if (s_ctx.state == CH_ST_CARD_WIFI && wf_take_dirty(&s_wf)) {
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
                if (s_ctx.state == CH_ST_HOME_FACE ||
                    s_ctx.state == CH_ST_HOME_POKEMCP ||
                    s_ctx.state == CH_ST_HOME_WIFISET) {
                    /* battery redraw: render only, never a measured frame
                     * (SPEC §7.4: no perf line); full frame (§7.8 ④) */
                    render_home(s_ctx.sel, s_ctx.sel, V1_ANIM_T_MS,
                                s_battery_pct);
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
    uint8_t sel = 0;
    ch_restore_t reason = read_last_card(&sel);
    ch_out_t boot_out;
    ch_boot(&s_ctx, reason, sel, now_ms(), &boot_out);
    apply_out(&boot_out);            /* first Home render = v1_boot_home */
#if !CONFIG_MOCHI_DEBUG_DUMP
    /* SPEC §7.4: both heap lines after the boot first HOME frame (pre first) */
    ESP_LOGI(TAG, "heap: stage=pre_ui free=%u", (unsigned)s_heap_pre_ui);
    ESP_LOGI(TAG, "heap: stage=post_ui free=%u", (unsigned)s_heap_post_ui);
#endif

#if CONFIG_MOCHI_DEBUG_DUMP && CONFIG_MOCHI_DUMP_ON_BOOT
    capture_end_scene();             /* close the boot home frame */
    capture_wifiset_scenes();        /* 29 scenes in manifest scene_order */
    capture_disarm();
    /* the console dump is done; show the real screen again */
    render_home(s_ctx.sel, s_ctx.sel, V1_ANIM_T_MS, s_battery_pct);
#endif

    if (xTaskCreate(app_task, "mochi_app", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "app task creation failed");
    }
}
