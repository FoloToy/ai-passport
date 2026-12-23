/* ble_card_sync.c - Card Sync v1.1 device-side logic (see ble_card_sync.h
 * for the frozen G-01..G-04 decisions and the io contract).
 *
 * Sequence (contract section 6): verify -> store flash -> notify ACK(0)
 * -> stop advertising. Error acks are sent immediately and never change
 * stored state.
 */
#include "ble_card_sync.h"
#include "bsp.h"
#include <string.h>

static void send_ack(sync_ctx_t *s, sync_ack_t code)
{
    uint8_t p[SYNC_ACK_LEN];
    memset(p, 0, sizeof(p));
    p[0] = (uint8_t)code;
    p[1] = (uint8_t)s->ui_state;
    p[2] = bsp_battery_pct();
    /* p[3] reserved = 0 */
    p[4] = (uint8_t)(s->card_seq >> 0);   /* uint32 little-endian */
    p[5] = (uint8_t)(s->card_seq >> 8);
    p[6] = (uint8_t)(s->card_seq >> 16);
    p[7] = (uint8_t)(s->card_seq >> 24);
    s->io.notify(p, SYNC_ACK_LEN);
}

static void stop_advertising(sync_ctx_t *s)
{
    if (s->advertising) {
        s->advertising = false;
        s->window_left_ms = 0;
        s->io.adv_stop();
    }
}

void sync_init(sync_ctx_t *s, const sync_io_t *io, uint32_t stored_seq)
{
    if (s == NULL || io == NULL) { return; }
    memset(s, 0, sizeof(*s));
    s->io = *io;
    s->card_seq = stored_seq;
    s->ui_state = ST_C_BRIGHT;
}

void sync_set_state(sync_ctx_t *s, fw_state_t st)
{
    if (s != NULL) { s->ui_state = st; }
}

void sync_start_window(sync_ctx_t *s, uint32_t window_ms)
{
    if (s == NULL) { return; }
    s->window_left_ms = window_ms;
    if (!s->advertising) {
        s->advertising = true;
        s->io.adv_start();
    }
}

void sync_tick(sync_ctx_t *s, uint32_t dt_ms)
{
    if (s == NULL || !s->advertising) { return; }
    if (s->window_left_ms <= dt_ms) {
        stop_advertising(s);   /* 60s timeout: no connection made */
    } else {
        s->window_left_ms -= dt_ms;
    }
}

bool sync_advertising(const sync_ctx_t *s)
{
    return s != NULL && s->advertising;
}

sync_ack_t sync_write_card(sync_ctx_t *s, const uint8_t *buf, size_t len)
{
    if (s == NULL || buf == NULL) { return SYNC_ACK_FMT; }

    /* G-04: previous card still being committed -> busy, discard new one */
    if (s->flash_pending) {
        send_ack(s, SYNC_ACK_BUSY);
        return SYNC_ACK_BUSY;
    }

    /* G-01: single write of at most 160B; oversized/short -> ACK(1),
     * link kept, phone may resend the whole card. */
    if (len < 2 || len > SYNC_CARD_MAX) {
        send_ack(s, SYNC_ACK_FMT);
        return SYNC_ACK_FMT;
    }

    card_t c;
    int rc = cf_unpack(buf, len, &c);
    if (rc == -3) {            /* format version not supported */
        send_ack(s, SYNC_ACK_VER);
        return SYNC_ACK_VER;
    }
    if (rc != 0) {             /* bad magic / truncation / NUL / bounds */
        send_ack(s, SYNC_ACK_FMT);
        return SYNC_ACK_FMT;
    }

    /* Valid card: stage for the flash slot. ACK(0) is notified only
     * after sync_flash_commit() reports success (contract section 6). */
    memcpy(s->pending_blob, buf, len);
    s->pending_len = len;
    s->pending_seq = s->card_seq + 1;
    s->flash_pending = true;
    s->io.flash_store(s->pending_blob, s->pending_len, s->pending_seq);
    return SYNC_ACK_OK; /* accepted & staged; ack fires on commit */
}

void sync_flash_commit(sync_ctx_t *s, bool ok)
{
    if (s == NULL || !s->flash_pending) { return; }
    s->flash_pending = false;

    if (ok) {
        s->card_seq = s->pending_seq;
        send_ack(s, SYNC_ACK_OK);
        stop_advertising(s);   /* contract section 6: stop adv after ACK(0) */
    } else {
        /* v1.1: flash failure -> ACK(2); phone may resend, seq unchanged */
        send_ack(s, SYNC_ACK_BUSY);
    }
}

size_t sync_read_info(const sync_ctx_t *s, uint8_t *out, size_t cap)
{
    if (s == NULL || out == NULL || cap < SYNC_INFO_LEN) { return 0; }
    memset(out, 0, SYNC_INFO_LEN);
    out[0] = SYNC_FW_MAJOR;
    out[1] = SYNC_FW_MINOR;
    out[2] = SYNC_FW_PATCH;
    out[3] = CF_VER;           /* card format version = 1 */
    out[4] = 0x01;             /* capability bit0: postcard sync */
    /* out[5..7] reserved = 0 */
    return SYNC_INFO_LEN;
}
