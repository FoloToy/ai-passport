/* clk_port.c - RAK-15 FACECLOCK-V1 device port (ESP-IDF side).
 *
 * Owns: the read-only NVS credential load, the raw bsp_battery_soc() read,
 * the STA + SNTP attempt radio (same minimal STA flow the WIFI-SETTING card
 * uses in wifi_port.c, but with its own event handlers and a full teardown
 * after every attempt - SPEC §5.3/§5.5) and the clk: heap stage lines.
 */
#include "clk_port.h"

#include "sdkconfig.h"

#include <stdio.h>
#include <string.h>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"

#if CONFIG_LWIP_SNTP_MAX_SERVERS > 0
#include "esp_sntp.h"
#endif

#include "bsp_battery.h"     /* bsp_battery_soc() - raw, -1 on failure */
#include "wifi_sm.h"         /* WF_SSID_MAX / WF_PASS_MAX                */

static const char *TAG = "mochi";

#define CLK_NVS_NS      "wifi"
#define CLK_NVS_SSID    "ssid"
#define CLK_NVS_PASS    "pass"
#define CLK_NTP_SERVER  "tw.pool.ntp.org"   /* U3 locked (SPEC §10) */

static esp_netif_t *s_sta_netif;
static esp_event_handler_instance_t s_h_wifi;
static esp_event_handler_instance_t s_h_ip;
static bool s_inited;        /* netif + esp_wifi_init done              */
static bool s_started;       /* esp_wifi_start done, not stopped        */
static bool s_handlers;
static bool s_sntp_up;
static bool s_radio_up;      /* an attempt is allowed to deliver events */

/* event mailbox: written by the Wi-Fi event task / SNTP callback, drained
 * by clk_port_poll on the app task */
static volatile bool s_got_ip;
static volatile bool s_disc;
static volatile int  s_disc_reason;
static volatile bool s_got_time;
static volatile uint32_t s_tv_sec;
static volatile uint32_t s_tv_usec;
static volatile int64_t  s_mono_at_us;

/* ------------------------------ logging ---------------------------------- */

void clk_port_heap(const char *stage)
{
    uint32_t freeb = (uint32_t)esp_get_free_heap_size();
    uint32_t largest = (uint32_t)heap_caps_get_largest_free_block(
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    ESP_LOGI(TAG, "clk: heap stage=%s free=%u largest=%u", stage,
             (unsigned)freeb, (unsigned)largest);
}

/* ------------------------------ NVS wifi --------------------------------- */

bool clk_port_creds(char *ssid, size_t ssid_cap, char *pass, size_t pass_cap)
{
    char sb[WF_SSID_MAX + 1];
    char pb[WF_PASS_MAX + 1];
    memset(sb, 0, sizeof sb);
    memset(pb, 0, sizeof pb);
    nvs_handle_t h;
    if (nvs_open(CLK_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t sl = sizeof sb;
    size_t pl = sizeof pb;
    esp_err_t e1 = nvs_get_str(h, CLK_NVS_SSID, sb, &sl);
    esp_err_t e2 = nvs_get_str(h, CLK_NVS_PASS, pb, &pl);
    nvs_close(h);
    if (e1 != ESP_OK || e2 != ESP_OK || sl < 1 || (sl - 1) == 0 ||
        (sl - 1) > WF_SSID_MAX || pl < 1) {
        return false;
    }
    if (ssid != NULL && ssid_cap > 0) {
        snprintf(ssid, ssid_cap, "%s", sb);
    }
    if (pass != NULL && pass_cap > 0) {
        snprintf(pass, pass_cap, "%s", pb);
    }
    return true;
}

/* ------------------------------ battery ---------------------------------- */

int clk_port_batt_soc(void)
{
    return (int)bsp_battery_soc();   /* raw: 0..100, -1 on failure */
}

/* ------------------------------ Wi-Fi stack ------------------------------ */

static void clk_wifi_evt(void *arg, esp_event_base_t base, int32_t id,
                         void *data)
{
    (void)arg;
    if (!s_radio_up) {
        return;                      /* stopping: ignore self-made events */
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d =
            (const wifi_event_sta_disconnected_t *)data;
        s_disc_reason = (d != NULL) ? (int)d->reason : -1;
        __sync_synchronize();
        s_disc = true;
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        __sync_synchronize();
        s_got_ip = true;
    }
}

#if CONFIG_LWIP_SNTP_MAX_SERVERS > 0
/* SNTP notification callback: runs on the lwIP tcpip thread. It only
 * latches (no log, no draw) - SPEC §9 2.1. */
static void clk_sntp_cb(struct timeval *tv)
{
    if (tv == NULL) {
        return;
    }
    s_tv_sec = (uint32_t)tv->tv_sec;
    s_tv_usec = (uint32_t)tv->tv_usec;
    s_mono_at_us = esp_timer_get_time();
    __sync_synchronize();
    s_got_time = true;
}
#endif

static void clk_sntp_start(void)
{
#if CONFIG_LWIP_SNTP_MAX_SERVERS > 0
    esp_sntp_setservername(0, CLK_NTP_SERVER);   /* static literal */
    esp_sntp_set_time_sync_notification_cb(clk_sntp_cb);
    esp_sntp_init();
    s_sntp_up = true;
#endif
}

void clk_port_radio_start(const char *ssid, const char *pass)
{
    s_got_ip = false;
    s_disc = false;
    s_got_time = false;
    s_disc_reason = -1;

    if (esp_netif_init() != ESP_OK) {
        ESP_LOGE(TAG, "clk: netif init failed");   /* not a clk: line */
        return;
    }
    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "clk: event loop failed");
        return;
    }
    if (!s_inited) {
        s_sta_netif = esp_netif_create_default_wifi_sta();
        wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
        if (esp_wifi_init(&ic) != ESP_OK) {
            ESP_LOGE(TAG, "clk: wifi init failed");
            return;
        }
        e = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                clk_wifi_evt, NULL, &s_h_wifi);
        if (e == ESP_OK) {
            e = esp_event_handler_instance_register(IP_EVENT,
                                                    IP_EVENT_STA_GOT_IP,
                                                    clk_wifi_evt, NULL,
                                                    &s_h_ip);
        }
        s_handlers = (e == ESP_OK);
        s_inited = true;
    }
    if (s_started) {
        esp_wifi_stop();
        s_started = false;
    }
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) {
        ESP_LOGE(TAG, "clk: set_mode STA failed");
        return;
    }
    wifi_config_t sta;
    memset(&sta, 0, sizeof sta);
    if (ssid != NULL) {
        memcpy(sta.sta.ssid, ssid,
               strlen(ssid) > WF_SSID_MAX ? WF_SSID_MAX : strlen(ssid));
    }
    if (pass != NULL) {
        memcpy(sta.sta.password, pass,
               strlen(pass) > WF_PASS_MAX ? WF_PASS_MAX : strlen(pass));
    }
    if (esp_wifi_set_config(WIFI_IF_STA, &sta) != ESP_OK) {
        ESP_LOGE(TAG, "clk: sta config failed");
        return;
    }
    if (esp_wifi_start() != ESP_OK) {
        ESP_LOGE(TAG, "clk: sta start failed");
        return;
    }
    s_started = true;
    s_radio_up = true;
    esp_wifi_connect();
}

void clk_port_radio_stop(void)
{
    s_radio_up = false;
#if CONFIG_LWIP_SNTP_MAX_SERVERS > 0
    if (s_sntp_up) {
        esp_sntp_stop();
        s_sntp_up = false;
    }
#endif
    if (s_started) {
        esp_wifi_stop();
        s_started = false;
    }
    if (s_inited) {
        if (s_sta_netif != NULL) {
            esp_netif_destroy_default_wifi(s_sta_netif);
            s_sta_netif = NULL;
        }
        esp_wifi_deinit();
        s_inited = false;
    }
    if (s_handlers) {
        esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                              s_h_wifi);
        esp_event_handler_instance_unregister(IP_EVENT,
                                              IP_EVENT_STA_GOT_IP, s_h_ip);
        s_handlers = false;
    }
    s_got_ip = false;
    s_disc = false;
    s_got_time = false;
}

void clk_port_poll(clk_events_t *ev)
{
    memset(ev, 0, sizeof(*ev));
    if (!s_radio_up) {
        return;
    }
    if (s_got_ip) {
        s_got_ip = false;
        if (!s_sntp_up) {
            clk_sntp_start();
            clk_port_heap("sta_up");       /* §5.5: once per STA up */
        }
    }
    __sync_synchronize();
    if (s_got_time) {
        s_got_time = false;
        ev->got_time = true;
        ev->tv_sec = s_tv_sec;
        ev->tv_usec = s_tv_usec;
        ev->mono_at_us = s_mono_at_us;
    } else if (s_disc) {
        s_disc = false;
        ev->disc = true;
        ev->disc_reason = s_disc_reason;
    }
}
