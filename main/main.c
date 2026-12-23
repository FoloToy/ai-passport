// main.c - Mochi companion: card shell + face + BLE card sync.
//
// Derivative application for the FoloToy AI Passport (ESP32-C3, ESP-IDF
// 5.5.3). All UI screens, navigation and interactions are original to this
// app (per the mandatory UI redesign rule); the baseline demo test shell was
// removed with main/demo.h.
//
// Architecture (sprint1_firmware logic layer, host-tested):
//   power.c        backlight/panel policy (wake: panel first, then light)
//   state_machine  C face -> B cards -> A away, timers from last keypress
//   card_shell     card stack, edge reveal, no rotation
//   face_anim      NORMAL/BLINK/HAPPY with deterministic blink schedule
//   card_format    card v1 TLV codec (BLE + flash)
//   ble_card_sync  Card Sync v1.1 peripheral logic (NimBLE port: app_ble.c)
//
// CONFIG_* gates below need the generated Kconfig header.
#include "sdkconfig.h"

// FreeRTOS layout: one 50 ms app task owns all logic-layer contexts; the BSP
// button callback and NimBLE GATT callbacks only enqueue events.
#include "app_render.h"
#if CONFIG_MOCHI_DEBUG_DUMP
#include "capture_port.h"   /* visual loop L1: MODP streaming port */
#endif
#include "ble_card_sync.h"
#include "bsp.h"                 /* fw logic layer (main/fw/include)      */
#include "bsp_battery.h"         /* repo BSP: CW2017 fuel gauge           */
#include "app_button.h"         /* repo key adapter, fw types only      */
#include "bsp_display.h"        /* repo BSP: ST7789 + backlight          */
#include "card_format.h"
#include "card_shell.h"
#include "face_anim.h"
#include "power.h"
#include "state_machine.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* app_ble.c */
const sync_io_t *mochi_ble_io(void);
esp_err_t mochi_ble_start(sync_ctx_t *sync);
void mochi_ble_pump(void);
bool mochi_ble_connected(void);
bool mochi_ble_load_stored(uint8_t *buf, size_t *len, uint32_t *seq);

static const char *TAG = "mochi";

/* app_button.h plain ids must match the frozen fw bsp_btn_t enum */
_Static_assert((int)BSP_BTN_NONE  == PORT_BTN_NONE,  "btn id drift");
_Static_assert((int)BSP_BTN_LEFT  == PORT_BTN_LEFT,  "btn id drift");
_Static_assert((int)BSP_BTN_RIGHT == PORT_BTN_RIGHT, "btn id drift");
_Static_assert((int)BSP_BTN_OK   == PORT_BTN_OK,    "btn id drift");
_Static_assert((int)BSP_BTN_BACK == PORT_BTN_BACK,  "btn id drift");

#define LOOP_MS       50u
#define BATTERY_EVERY_MS 1000u

static sm_ctx_t    s_sm;
static face_ctx_t  s_face;
static card_shell_t s_cs;
static sync_ctx_t  s_sync;
static shell_content_t s_content;
static bool s_cs_inited;
static fw_state_t s_last_state = ST_C_BRIGHT;
static bool s_face_dirty = true;
static bool s_shell_dirty = true;
static bool s_last_entered;

static void handle_button(bsp_btn_t fwbtn)
{
    if (fwbtn == BSP_BTN_NONE) {
        return;
    }
    fw_state_t before = sm_state(&s_sm);

    if (before == ST_A_OUT) {
        /* wake: postcard card first, open the 60 s sync window */
        sync_start_window(&s_sync, SYNC_ADV_WINDOW_MS);
    }
    if (before == ST_C_BRIGHT || before == ST_C_DIM) {
        face_button(&s_face);          /* any key in C -> HAPPY burst */
    }

    sm_button(&s_sm, fwbtn);

    fw_state_t after = sm_state(&s_sm);
    if (after == ST_B_SHELL && before != ST_B_SHELL) {
        if (s_sm.from_a) {
            cs_init(&s_cs, CARD_POSTCARD);
        } else if (!s_cs_inited) {
            cs_init(&s_cs, CARD_PREP);
        }
        s_cs_inited = true;
        s_shell_dirty = true;
    }
    if (after == ST_C_BRIGHT || after == ST_C_DIM) {
        s_face_dirty = true;
    }
    if (after == ST_B_SHELL) {
        cs_button(&s_cs, fwbtn);
        s_shell_dirty = true;
    }
}

static void update_postcard_view(void)
{
    /* seq moved -> a new card was accepted and committed to NVS */
    if (s_sync.card_seq != s_content.seq) {
        card_t c;
        if (cf_unpack(s_sync.pending_blob, s_sync.pending_len, &c) == 0) {
            s_content.post = c;
            s_content.has_postcard = true;
            s_content.seq = s_sync.card_seq;
            ESP_LOGI(TAG, "new postcard seq=%lu title=%.16s",
                     (unsigned long)s_content.seq, c.title);
        }
        s_shell_dirty = true;
    }
}

static void app_task(void *arg)
{
    (void)arg;
    uint32_t battery_timer = 0;

    for (;;) {
        int key;
        while (mochi_button_poll(&key)) {
            handle_button((bsp_btn_t)key);
        }

        mochi_ble_pump();
        update_postcard_view();

        sm_tick(&s_sm, LOOP_MS);
        sync_set_state(&s_sync, sm_state(&s_sm));
        sync_tick(&s_sync, LOOP_MS);

        battery_timer += LOOP_MS;
        if (battery_timer >= BATTERY_EVERY_MS) {
            battery_timer = 0;
            uint8_t b = bsp_battery_pct();
            if (b != s_content.battery) {
                s_content.battery = b;
                s_shell_dirty = true;   /* status card battery line */
            }
        }
        bool conn = mochi_ble_connected();
        if (conn != s_content.ble_connected) {
            s_content.ble_connected = conn;
            s_shell_dirty = true;
        }
        bool syncing = sync_advertising(&s_sync);
        if (syncing != s_content.syncing) {
            s_content.syncing = syncing;
            s_shell_dirty = true;
        }

        switch (sm_state(&s_sm)) {
        case ST_C_BRIGHT:
        case ST_C_DIM:
            face_tick(&s_face, LOOP_MS);
            if (s_face_dirty) {
                render_face(&s_face);
                s_face_dirty = false;
            }
            break;
        case ST_B_SHELL:
            cs_tick(&s_cs, LOOP_MS);
            if (s_shell_dirty || cs_switching(&s_cs) ||
                s_cs.entered != s_last_entered) {
                s_content.out = false;
                render_shell(&s_cs, &s_content);
                s_last_entered = s_cs.entered;
                s_shell_dirty = false;
            }
            break;
        case ST_A_OUT:
            /* screen is DISPOFF; nothing to paint */
            break;
        }
        s_last_state = sm_state(&s_sm);

        vTaskDelay(pdMS_TO_TICKS(LOOP_MS));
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

    ESP_ERROR_CHECK(bsp_display_init());
#if CONFIG_MOCHI_DEBUG_DUMP
    /* visual loop: wrap the esp_lcd port with the MODP streaming port so
     * every boot-scene band is captured (armed; auto-disarms after the
     * boot scenes when MOCHI_DUMP_ON_BOOT).
     * MUST come after bsp_display_init(): render_port_capture() resolves
     * render_port_esp_lcd(), which registers the SPI color-trans-done
     * callback on bsp_display_io(). Attached before the panel existed it
     * got a NULL io handle, never retried, and every flush_wait degraded
     * to a 2 ms guess (VISLOOP round 1, 171 ms). render_init() only
     * attaches its own default port when none is attached yet. */
    render_attach_port(render_port_capture());
#endif
    render_init();

    /* CW2017 fuel gauge; a missing chip only degrades the battery readout */
    if (bsp_battery_init() != ESP_OK) {
        ESP_LOGW(TAG, "fuel gauge init failed; battery readout disabled");
    }

    if (!mochi_button_init()) {
        ESP_LOGE(TAG, "button init failed; navigation disabled");
    }

    /* restore the latest postcard from NVS (validated; bad blob ignored) */
    uint8_t blob[SYNC_CARD_MAX];
    size_t len = sizeof(blob);
    uint32_t stored_seq = 0;
    s_content.has_postcard =
        mochi_ble_load_stored(blob, &len, &stored_seq) &&
        cf_unpack(blob, len, &s_content.post) == 0;
    s_content.seq = stored_seq;
    s_content.battery = bsp_battery_pct();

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
    sm_reset(&s_sm);           /* boot -> C face, lit */
    face_init(&s_face);
    s_cs_inited = false;
    s_face_dirty = true;

#if CONFIG_MOCHI_DEBUG_COLORPAGE
    /* scene 1: 5-color self-test page (host decoder judges byte swap from
     * the dump; a photo of the same page judges panel polarity). */
    render_colorpage();
#if CONFIG_MOCHI_DEBUG_DUMP
    capture_end_scene();
#endif
#endif

    render_face(&s_face);

#if CONFIG_MOCHI_DUMP_ON_BOOT
    /* scene 2 closed; boot dump complete, console back to logs only */
    capture_end_scene();
    capture_disarm();
#endif

    if (xTaskCreate(app_task, "mochi_app", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "app task creation failed");
    }
}
