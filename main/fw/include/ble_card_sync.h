/* ble_card_sync.h - device-side Card Sync v1.1 logic (BLE peripheral role).
 *
 * Platform-neutral logic layer: all NimBLE / flash / notify actions go
 * through the sync_io_t vtable. The thin NimBLE port lives in hal/ on the
 * target (ESP32-C3, ESP-IDF 5.5.3 + NimBLE).
 *
 * Contract: shared/sprint1_ble_card_sync.md v1.1. Decisions frozen by
 * Teddy on 2026-12-21 (#02-裝置與互動組, "四項全部照建議定案"):
 *   G-01  write 0x0002 with len > 160B (or len < header)
 *         -> notify ACK(1) (format error), payload DISCARDED, link KEPT;
 *            phone may resend the whole card (v1 has no chunking).
 *         (ATT-level: if MTU < 247 the write fails before reaching this
 *          module; phone must request MTU 247 first - contract section 2.)
 *   G-02  Device-side peripheral module is owned and delivered by #02:
 *         this module (logic, host-testable) + hal port.
 *   G-03  ACK byte2 battery 0..100 comes from bsp_battery_pct() (bsp.h).
 *   G-04  ACK(2) busy has exactly ONE cause in v1: a previous card's
 *         flash commit is still pending when a new write arrives.
 *         v1 serves a single central. Flash commit failure also maps to
 *         ACK(2) (phone may resend); seq is NOT incremented on failure.
 *
 * Error ACKs (1/2/3) carry the CURRENT state / battery / card seq
 * (unchanged) so the phone can never mistake a reject for a new card.
 */
#ifndef BLE_CARD_SYNC_H
#define BLE_CARD_SYNC_H

#include "fw_types.h"
#include "card_format.h"
#include "state_machine.h"

#define SYNC_CARD_MAX     160u    /* single write, no chunking in v1   */
#define SYNC_ADV_WINDOW_MS 60000u /* advertising window after wake    */
#define SYNC_ACK_LEN      8u
#define SYNC_INFO_LEN     8u

/* firmware version reported on characteristic 0x0004 */
#define SYNC_FW_MAJOR 1
#define SYNC_FW_MINOR 1
#define SYNC_FW_PATCH 0

typedef enum {
    SYNC_ACK_OK  = 0,   /* card accepted, stored, displayed           */
    SYNC_ACK_FMT = 1,   /* malformed card (or >160B, G-01)            */
    SYNC_ACK_BUSY = 2,  /* flash commit pending / failed (G-04)       */
    SYNC_ACK_VER = 3    /* card format version not supported          */
} sync_ack_t;

/* port vtable: platform actions the logic layer needs */
typedef struct {
    void (*adv_start)(void);   /* NimBLE: start advertising Mochi-XXXX */
    void (*adv_stop)(void);    /* stop advertising                     */
    void (*notify)(const uint8_t *payload, size_t len); /* 0x0003      */
    /* stage card blob for the "latest postcard" flash slot. The port
     * MUST call sync_flash_commit() when the write completes (async on
     * target; host tests drive it explicitly). */
    void (*flash_store)(const uint8_t *blob, size_t len, uint32_t seq);
} sync_io_t;

typedef struct {
    sync_io_t  io;
    bool       advertising;      /* inside the 60s window             */
    uint32_t   window_left_ms;
    uint32_t   card_seq;         /* seq of the STORED postcard        */
    bool       flash_pending;    /* G-04 busy flag                    */
    uint8_t    pending_blob[SYNC_CARD_MAX];
    size_t     pending_len;
    uint32_t   pending_seq;      /* card_seq + 1 for the pending card */
    fw_state_t ui_state;         /* app keeps in sync (ACK byte1)     */
} sync_ctx_t;

void sync_init(sync_ctx_t *s, const sync_io_t *io, uint32_t stored_seq);
void sync_set_state(sync_ctx_t *s, fw_state_t st);

/* wake-from-A: open the advertising window (contract section 6) */
void sync_start_window(sync_ctx_t *s, uint32_t window_ms);
void sync_tick(sync_ctx_t *s, uint32_t dt_ms);
bool sync_advertising(const sync_ctx_t *s);

/* GATT write handler for 0x0002.
 * Returns the ack code; for a valid card returns SYNC_ACK_OK meaning
 * "accepted & staged" - the actual notify ACK(0) fires from
 * sync_flash_commit(), per contract section 6 (verify -> store -> ack). */
sync_ack_t sync_write_card(sync_ctx_t *s, const uint8_t *buf, size_t len);

/* flash commit completion callback from the port layer */
void sync_flash_commit(sync_ctx_t *s, bool ok);

/* read handler for 0x0004: builds the 8B device info payload */
size_t sync_read_info(const sync_ctx_t *s, uint8_t *out, size_t cap);

#endif
