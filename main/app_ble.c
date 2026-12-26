// app_ble.c - NimBLE port for Card Sync v1.1 (peripheral).
//
// Implements the sync_io_t vtable for the host-testable logic layer
// (fw/src/ble_card_sync.c) against ESP-IDF NimBLE, exactly per the frozen
// contract shared/sprint1_ble_card_sync.md:
//   service 5F6B0001-6D4A-4B2E-8C7F-3E9A1B0D5C42
//   0x0002 write  card blob (<=160 B, single write, no chunking)
//   0x0003 notify 8B ACK/state/battery/seq
//   0x0004 read   8B device info (fw 1.1.0, card fmt v1)
//   advertising name Mochi-XXXX (last two public-address bytes in
//   display order, hex);
//   advertising only inside the sync logic's 60 s window (sync_tick owns
//   the timing; this port is a dumb relay).
//
// NVS "latest postcard" slot: namespace "mochi", keys "card" (blob) +
// "seq" (u32). flash_store runs synchronously in the NimBLE host task and
// then reports via sync_flash_commit() (the async completion the logic
// layer expects).
//
// TC-S1BLE-023 fault injection (Kconfig MOCHI_FAULT_NVS_ONCE, default n):
// the FIRST flash_store after boot reports failure once -> ACK(2), seq
// unchanged; the next write commits normally. Never in release images.
#include "ble_adv_name.h"
#include "ble_card_sync.h"

#include <stdio.h>
#include <string.h>

#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_hs_id.h"
#include "host/ble_hs_mbuf.h"
#include "host/util/util.h"
#include "os/os_mbuf.h"
#include "services/gap/ble_svc_gap.h"

static const char *TAG = "mochi_ble";

/* ---- UUIDs: base 5F6Bxxxx-6D4A-4B2E-8C7F-3E9A1B0D5C42 (wire-reversed
 * byte order for NimBLE's 128-bit initializer). ------------------------
 * ble_uuid128_t is { ble_uuid_t u; uint8_t value[16]; }: the type byte and
 * the 16 value bytes are SEPARATE members. The old macro nested one brace
 * level too few, so the 16 bytes initialised u.type (first byte 0x42) and
 * left value all-zero - every UUID went out as type 0x42 / 0000...0000
 * (VISLOOP round 1 never got this far: the panic hit earlier in
 * mochi_ble_start). Same shape as NimBLE's own BLE_UUID128_INIT(). */
#define MOCHI_UUID128(bytes_mid) \
    { .u = { .type = BLE_UUID_TYPE_128 }, \
      .value = { 0x42, 0x5c, 0x0d, 0x1b, 0x9a, 0x3e, 0x7f, 0x8c, \
                 0x2e, 0x4b, 0x4a, 0x6d, (bytes_mid), 0x00, 0x6b, 0x5f } }

static const ble_uuid128_t g_svc_uuid  = MOCHI_UUID128(0x01);
static const ble_uuid128_t g_card_uuid = MOCHI_UUID128(0x02);
static const ble_uuid128_t g_ack_uuid   = MOCHI_UUID128(0x03);
static const ble_uuid128_t g_info_uuid  = MOCHI_UUID128(0x04);

static sync_ctx_t *s_sync;
static char s_adv_name[16];
static bool s_fault_done;                /* MOCHI_FAULT_NVS_ONCE latch  */
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t s_card_val_handle;
static uint16_t s_ack_val_handle;
static bool s_notify_enabled;
static volatile bool s_hs_synced;   /* on_hs_sync() ran: host ready  */
static uint8_t s_own_addr_type = BLE_OWN_ADDR_PUBLIC;

static int gap_event_cb(struct ble_gap_event *event, void *arg);

/* ---- sync_io_t: advertising relay --------------------------------------- */

static void port_adv_start(void)
{
    if (s_conn != BLE_HS_CONN_HANDLE_NONE) {
        return;                          /* central still connected */
    }
    if (!s_hs_synced) {
        /* NimBLE host not synced yet: ble_gap_adv_start() would fail and the
         * identity-address query behind it faults before sync (see
         * on_hs_sync). The logic layer keeps its window open; on_hs_sync()
         * starts advertising if the window is still open when the host
         * comes up, so nothing is lost. */
        ESP_LOGW(TAG, "adv_start deferred: host not synced yet");
        return;
    }
    struct ble_gap_adv_params params;
    memset(&params, 0, sizeof(params));
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    int rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                               &params, gap_event_cb, NULL);
    if (rc == 0) {
        ESP_LOGI(TAG, "advertising as %s", s_adv_name);
    } else {
        ESP_LOGE(TAG, "adv_start failed rc=%d", rc);
    }
}

static void port_adv_stop(void)
{
    int rc = ble_gap_adv_stop();
    if (rc != 0 && rc != BLE_HS_EALREADY && rc != BLE_HS_ENOADDR) {
        ESP_LOGE(TAG, "adv_stop rc=%d", rc);
    }
}

/* ---- sync_io_t: ACK notify on 0x0003 ------------------------------------ */

static void port_notify(const uint8_t *payload, size_t len)
{
    if (s_conn == BLE_HS_CONN_HANDLE_NONE || !s_notify_enabled) {
        return;                          /* nobody subscribed: drop   */
    }
    struct os_mbuf *om = ble_hs_mbuf_from_flat(payload, len);
    if (om == NULL) {
        ESP_LOGE(TAG, "notify: no mbuf");
        return;
    }
    ble_gatts_notify_custom(s_conn, s_ack_val_handle, om);
}

/* ---- sync_io_t: flash "latest postcard" slot ---------------------------- */

static bool nvs_store(const uint8_t *blob, size_t len, uint32_t seq)
{
    nvs_handle_t h;
    if (nvs_open("mochi", NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    bool ok = nvs_set_blob(h, "card", blob, len) == ESP_OK &&
              nvs_set_u32(h, "seq", seq) == ESP_OK &&
              nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

static void port_flash_store(const uint8_t *blob, size_t len, uint32_t seq)
{
#if CONFIG_MOCHI_FAULT_NVS_ONCE
    if (!s_fault_done) {
        s_fault_done = true;
        ESP_LOGW(TAG, "FAULT-TC023: first flash_store after boot fails");
        sync_flash_commit(s_sync, false);
        return;
    }
#endif
    bool ok = nvs_store(blob, len, seq);
    if (!ok) {
        ESP_LOGE(TAG, "flash_store failed (len=%u seq=%lu)",
                 (unsigned)len, (unsigned long)seq);
    }
    sync_flash_commit(s_sync, ok);
}

bool mochi_ble_load_stored(uint8_t *buf, size_t *len, uint32_t *seq)
{
    if (buf == NULL || len == NULL || seq == NULL) {
        return false;
    }
    nvs_handle_t h;
    if (nvs_open("mochi", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    bool ok = nvs_get_blob(h, "card", buf, len) == ESP_OK &&
              nvs_get_u32(h, "seq", seq) == ESP_OK;
    nvs_close(h);
    if (ok && *len <= SYNC_CARD_MAX) {
        return true;
    }
    return false;
}

/* ---- GATT access callbacks ----------------------------------------------- */

static int chr_card_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (s_sync == NULL) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }
    uint16_t om_len = OS_MBUF_PKTLEN(ctxt->om);
    struct os_mbuf *om = os_mbuf_pullup(ctxt->om, om_len);
    if (om == NULL) {
        return BLE_ATT_ERR_INSUFFICIENT_RES;
    }
    /* logic layer validates (G-01/G-04/ver) and notifies the ACK itself */
    sync_write_card(s_sync, om->om_data, om_len);
    return 0;
}

static int chr_ack_access(uint16_t conn_handle, uint16_t attr_handle,
                          struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    (void)ctxt;
    return BLE_ATT_ERR_READ_NOT_PERMITTED;   /* notify only */
}

static int chr_info_access(uint16_t conn_handle, uint16_t attr_handle,
                           struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;
    if (s_sync == NULL || ctxt->op != BLE_GATT_ACCESS_OP_READ_CHR) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }
    uint8_t info[SYNC_INFO_LEN];
    size_t n = sync_read_info(s_sync, info, sizeof(info));
    return os_mbuf_append(ctxt->om, info, n) == 0 ? 0
                                                  : BLE_ATT_ERR_INSUFFICIENT_RES;
}

/* NimBLE allows designated initializers inside a const array literal
 * (the canonical gatt_svr example pattern). */
static const struct ble_gatt_svc_def g_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &g_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &g_card_uuid.u,
                .access_cb = chr_card_access,
                .flags = BLE_GATT_CHR_F_WRITE,
                .val_handle = &s_card_val_handle,
            },
            {
                .uuid = &g_ack_uuid.u,
                .access_cb = chr_ack_access,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_ack_val_handle,
            },
            {
                .uuid = &g_info_uuid.u,
                .access_cb = chr_info_access,
                .flags = BLE_GATT_CHR_F_READ,
            },
            { 0 }, /* no more characteristics */
        },
    },
    { 0 },    /* no more services */
};

/* ---- GAP events --------------------------------------------------------- */

static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn = event->connect.conn_handle;
            s_notify_enabled = false;
            ESP_LOGI(TAG, "central connected (conn=%u)",
                     (unsigned)s_conn);
        } else {
            ESP_LOGW(TAG, "connect failed status=%d",
                     event->connect.status);
            s_conn = BLE_HS_CONN_HANDLE_NONE;
            if (s_sync != NULL && s_sync->advertising) {
                port_adv_start();      /* window still open: re-advertise */
            }
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "central disconnected (conn=%u reason=%d)",
                 (unsigned)event->disconnect.conn.conn_handle,
                 event->disconnect.reason);
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        s_notify_enabled = false;
        if (s_sync != NULL && s_sync->advertising) {
            port_adv_start();          /* window still open: re-advertise */
        }
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_ack_val_handle) {
            s_notify_enabled = event->subscribe.cur_notify != 0;
            ESP_LOGI(TAG, "ACK notify %s",
                     s_notify_enabled ? "subscribed" : "unsubscribed");
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        ESP_LOGI(TAG, "MTU updated: %u",
                 (unsigned)event->mtu.value);
        return 0;

    default:
        return 0;
    }
}

/* ---- host lifecycle ------------------------------------------------------- */

/* Everything that touches the NimBLE identity address MUST run here, not in
 * mochi_ble_start(): with BLE_STATIC_TO_DYNAMIC the host id context is
 * allocated by the host task, so before sync ble_hs_id_pub expands to
 * ble_hs_id_ctx->... with ble_hs_id_ctx == NULL and ble_hs_id_addr()'s
 * memcmp() reads address 0 -> Load access fault (VISLOOP round 1: MEPC
 * 0x40058ba4 ROM memcmp, RA chain ... -> mochi_ble_start app_ble.c:338). */
static void on_hs_sync(void)
{
    /* Boot does NOT advertise by design: the sync window opens only when
     * the device is woken from A (sync_start_window from main.c). The
     * "controller reset / stop advertising" log around this point is
     * normal NimBLE host-reset noise, not an error. */
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        ESP_LOGE(TAG, "ensure_addr rc=%d", rc);
    }
    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        ESP_LOGW(TAG, "id_infer_auto rc=%d; keeping public addr type", rc);
        s_own_addr_type = BLE_OWN_ADDR_PUBLIC;
    }

    /* advertising name: Mochi-XXXX, XXXX = last two bytes of the BLE
     * identity address in DISPLAY order, hex (contract:
     * shared/sprint1_ble_card_sync.md section 1 and TC-S1BLE-010,
     * "MAC last 2 bytes hex"; the inferred type is only a fallback for a
     * chip without a public identity).
     * NimBLE hands the address over little-endian: addr[0] is the LAST
     * octet of the printed MAC and addr[5] the first, so the display-order
     * tail is addr[1], addr[0]. VISLOOP round 2 used addr[4], addr[5] and
     * advertised Mochi-A2AC, i.e. the display-order HEAD (and swapped).
     * NOTE for SDET/MobileRD: on ESP32-C3 with four universal MAC
     * addresses the BT address is the base (Wi-Fi STA) MAC + 2 in the last
     * octet, so the tail esptool prints (e.g. ...:74:5c) reads 2 lower than
     * the advertised name (...:74:5e). The name follows the on-air BT
     * address, which is what a phone scan shows.
     * The formatting itself is the pure, host-tested
     * mochi_ble_format_adv_name() (main/ble_adv_name.c,
     * tests/test_ble_adv_name.c; DEF-20261223-BLE-02). */
    uint8_t addr[6] = { 0 };
    if (ble_hs_id_copy_addr(BLE_ADDR_PUBLIC, addr, NULL) != 0 &&
        ble_hs_id_copy_addr(s_own_addr_type, addr, NULL) != 0) {
        memset(addr, 0, sizeof(addr));
        ESP_LOGW(TAG, "no identity address; advertising as Mochi-0000");
    }
    if (mochi_ble_format_adv_name(addr, s_adv_name,
                                  sizeof(s_adv_name)) < 0) {
        /* cannot happen with a 16-byte buffer; never hand GAP a
         * partial name */
        static const uint8_t no_addr[6] = { 0 };
        ESP_LOGE(TAG, "adv name does not fit (%u B); using Mochi-0000",
                 (unsigned)sizeof(s_adv_name));
        (void)mochi_ble_format_adv_name(no_addr, s_adv_name,
                                        sizeof(s_adv_name));
    }
    ble_svc_gap_device_name_set(s_adv_name);

    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "adv_set_fields rc=%d", rc);
    }
    /* name goes in the scan response so adv payload stays small */
    struct ble_hs_adv_fields rsp;
    memset(&rsp, 0, sizeof(rsp));
    rsp.name = (const uint8_t *)s_adv_name;
    rsp.name_len = (uint8_t)strlen(s_adv_name);
    rsp.name_is_complete = 1;
    rc = ble_gap_adv_set_fields(&rsp);
    if (rc != 0) {
        ESP_LOGE(TAG, "scan rsp fields rc=%d", rc);
    }

    rc = ble_att_set_preferred_mtu(247);
    if (rc != 0) {
        ESP_LOGW(TAG, "preferred MTU set rc=%d", rc);
    }

    s_hs_synced = true;
    ESP_LOGI(TAG, "host synced: %s (%02x:%02x:%02x:%02x:%02x:%02x) "
             "own_addr_type=%u", s_adv_name, addr[5], addr[4], addr[3],
             addr[2], addr[1], addr[0], (unsigned)s_own_addr_type);

    /* a sync window opened while the host was still coming up */
    if (s_sync != NULL && s_sync->advertising) {
        port_adv_start();
    }
}

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();                 /* returns on nimble_port_stop   */
    nimble_port_freertos_deinit();
}

const sync_io_t *mochi_ble_io(void)
{
    static const sync_io_t io = {
        .adv_start = port_adv_start,
        .adv_stop = port_adv_stop,
        .notify = port_notify,
        .flash_store = port_flash_store,
    };
    return &io;
}

esp_err_t mochi_ble_start(sync_ctx_t *sync)
{
    if (sync == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    s_sync = sync;
    s_fault_done = false;
    s_conn = BLE_HS_CONN_HANDLE_NONE;
    s_notify_enabled = false;

    s_hs_synced = false;
    s_own_addr_type = BLE_OWN_ADDR_PUBLIC;
    /* provisional until on_hs_sync() reads the real identity address */
    static const uint8_t no_addr[6] = { 0 };
    (void)mochi_ble_format_adv_name(no_addr, s_adv_name,
                                    sizeof(s_adv_name));

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nimble_port_init failed: %s", esp_err_to_name(err));
        return err;
    }

    /* NO ble_hs_util_ensure_addr / ble_hs_id_copy_addr / ble_gap_adv_set_fields
     * here: the NimBLE host is not initialised until on_hs_sync() runs. */

    /* Cheap self-check: a mis-nested initializer is silent at compile time
     * and only shows up as a phone that cannot find the service. */
    if (g_svc_uuid.u.type != BLE_UUID_TYPE_128 ||
        g_svc_uuid.value[15] != 0x5f || g_svc_uuid.value[0] != 0x42) {
        ESP_LOGE(TAG, "UUID table corrupt (type=%u) - refusing to register",
                 (unsigned)g_svc_uuid.u.type);
        return ESP_FAIL;
    }

    int rc = ble_gatts_count_cfg(g_svcs);
    if (rc == 0) {
        rc = ble_gatts_add_svcs(g_svcs);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "gatt svc register rc=%d", rc);
        return ESP_FAIL;
    }

    ble_hs_cfg.sync_cb = on_hs_sync;
    ble_svc_gap_device_name_set(s_adv_name);

    nimble_port_freertos_init(host_task);
    ESP_LOGI(TAG, "Card Sync v1.1 GATT registered; waiting for host sync");
    return ESP_OK;
}

bool mochi_ble_connected(void)
{
    return s_conn != BLE_HS_CONN_HANDLE_NONE;
}

void mochi_ble_pump(void)
{
    /* Nothing to pump: NimBLE runs on its own host task; the sync logic
     * is driven from the app task via sync_tick. Kept for the app-task
     * call site so future deferred work has a landing place. */
}

/* WIFISET-V1 §5 / AC-10: entering the WiFi Setting card must stop BLE
 * (NimBLE holds 61.8-68.8 KB on this no-PSRAM part); BLE is NOT restarted
 * when the card is left.  Idempotent: the second call is a no-op. */
static bool s_ble_stopped;

void mochi_ble_stop(void)
{
    if (s_ble_stopped) {
        return;
    }
    s_ble_stopped = true;
    s_conn = BLE_HS_CONN_HANDLE_NONE;
    s_notify_enabled = false;
    (void)nimble_port_stop();
    (void)nimble_port_deinit();
}

bool mochi_ble_is_stopped(void)
{
    return s_ble_stopped;
}
