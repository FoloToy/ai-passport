// modp_framing.c - MODP v1 frame packer (visual regression loop L1).
// Pure C, host-testable; see modp_framing.h for the wire layout.
#include "modp_framing.h"

#include <string.h>

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

uint16_t modp_crc16_update(uint16_t crc, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        crc = (uint16_t)(crc ^ ((uint16_t)data[i] << 8));
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

uint16_t modp_crc16(const uint8_t *data, size_t len)
{
    return modp_crc16_update(0xFFFFu, data, len);
}

static size_t pack_header(uint8_t *out, size_t cap, uint8_t flags,
                          uint16_t seq, int16_t x0, int16_t y0,
                          int16_t x1, int16_t y1, uint16_t nbytes,
                          const uint8_t *payload)
{
    if (cap < MODP_HDR_SIZE + (size_t)nbytes) {
        return 0;
    }
    out[0] = 'M';
    out[1] = 'O';
    out[2] = 'D';
    out[3] = 'P';
    out[4] = (uint8_t)MODP_VER;
    out[5] = flags;
    put_le16(&out[6], seq);
    put_le16(&out[8], (uint16_t)x0);
    put_le16(&out[10], (uint16_t)y0);
    put_le16(&out[12], (uint16_t)x1);
    put_le16(&out[14], (uint16_t)y1);
    put_le16(&out[16], nbytes);

    /* CRC covers the header from ver (offset 4) through nbytes (14
     * bytes) plus the payload, so a torn or log-corrupted frame never
     * validates. NOT the full 16-byte span: out[18..19] is the CRC field
     * itself and is still uninitialised here. */
    uint16_t crc = modp_crc16_update(0xFFFFu, &out[4], MODP_HDR_SIZE - 6u);
    if (nbytes != 0u && payload != NULL) {
        crc = modp_crc16_update(crc, payload, nbytes);
    }
    put_le16(&out[18], crc);

    if (nbytes != 0u && payload != NULL) {
        memcpy(&out[MODP_HDR_SIZE], payload, nbytes);
    }
    return MODP_HDR_SIZE + (size_t)nbytes;
}

size_t modp_pack_band(uint8_t *out, size_t cap,
                      uint16_t seq, int16_t x0, int16_t y0,
                      int16_t x1, int16_t y1,
                      const uint16_t *wire, uint16_t nbytes)
{
    if (wire == NULL || out == NULL) {
        return 0;
    }
    if (x1 <= x0 || y1 <= y0) {
        return 0;    /* exclusive ends: a 1-px span is x1 = x0 + 1 */
    }
    if (nbytes != (uint16_t)((int32_t)(x1 - x0) * (y1 - y0) * 2)) {
        return 0;    /* payload must match the declared geometry */
    }
    if (nbytes > MODP_MAX_PAYLOAD) {
        return 0;    /* fill_rows caps bands at 240x8 px; refuse more */
    }
    return pack_header(out, cap, (uint8_t)MODP_FLAG_BAND, seq,
                       x0, y0, x1, y1, nbytes, (const uint8_t *)wire);
}

size_t modp_pack_end(uint8_t *out, size_t cap, uint16_t seq)
{
    if (out == NULL) {
        return 0;
    }
    return pack_header(out, cap, (uint8_t)MODP_FLAG_END, seq,
                       0, 0, 0, 0, 0, NULL);
}
