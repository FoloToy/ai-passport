/* test_modp_framing.c - host regression for the MODP v1 wire format.
 *
 * Visual loop L1 protocol guard (shared/qa/evidence/2026-12-23/
 * visual-loop-spec.md): the device capture port, the host decoder
 * (tools/dump_decode.py) and this test must agree byte-for-byte.
 *
 *   TC-LOOP-101  CRC-16/CCITT-FALSE check value ("123456789" -> 0x29B1)
 *   TC-LOOP-102  golden BAND frame (header layout + payload, little-endian
 *                fields, exclusive ends, CRC over bytes 4..17 + payload)
 *   TC-LOOP-103  golden END-of-scene marker
 *   TC-LOOP-104  geometry guards: payload must match w*h*2, bands above
 *                MODP_MAX_PAYLOAD are refused, 1-px spans still pack
 */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "modp_framing.h"

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

int main(void)
{
    /* ---- TC-LOOP-101: CRC check value ------------------------------- */
    assert(modp_crc16((const uint8_t *)"123456789", 9) == 0x29B1u);

    /* ---- TC-LOOP-102: golden BAND frame ----------------------------- */
    static const uint8_t golden_band[] = {
        /* magic, ver, flags(BAND), seq=0x1234, x0=0, y0=8, x1=4, y1=16
         * (exclusive), nbytes=64, crc, payload 0x00..0x3F */
        0x4d,0x4f,0x44,0x50, 0x01,0x01, 0x34,0x12,
        0x00,0x00, 0x08,0x00, 0x04,0x00, 0x10,0x00, 0x40,0x00,
        0x80,0x3c,
        0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,
        0x0c,0x0d,0x0e,0x0f,0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,
        0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f,0x20,0x21,0x22,0x23,
        0x24,0x25,0x26,0x27,0x28,0x29,0x2a,0x2b,0x2c,0x2d,0x2e,0x2f,
        0x30,0x31,0x32,0x33,0x34,0x35,0x36,0x37,0x38,0x39,0x3a,0x3b,
        0x3c,0x3d,0x3e,0x3f,
    };
    uint8_t out[MODP_FRAME_MAX];
    uint16_t wire[32];
    for (size_t i = 0; i < sizeof(wire) / sizeof(wire[0]); i++) {
        /* payload bytes 0x00..0x3F seen as on-device little-endian uint16 */
        wire[i] = (uint16_t)((uint16_t)(2 * i) | ((uint16_t)(2 * i + 1) << 8));
    }
    size_t n = modp_pack_band(out, sizeof(out), 0x1234, 0, 8, 4, 16,
                              wire, 64);
    assert(n == sizeof(golden_band));
    assert(memcmp(out, golden_band, n) == 0);
    assert(le16(&out[6]) == 0x1234);          /* seq      */
    assert(le16(&out[16]) == 64);             /* nbytes   */
    assert(le16(&out[18]) == 0x3c80);        /* crc      */

    /* ---- TC-LOOP-103: golden END marker ----------------------------- */
    static const uint8_t golden_end[] = {
        0x4d,0x4f,0x44,0x50, 0x01,0x02, 0x35,0x12,
        0x00,0x00, 0x00,0x00, 0x00,0x00, 0x00,0x00, 0x00,0x00,
        0x12,0xfa,
    };
    n = modp_pack_end(out, sizeof(out), 0x1235);
    assert(n == sizeof(golden_end));
    assert(memcmp(out, golden_end, n) == 0);
    assert(le16(&out[16]) == 0);              /* END carries no payload */

    /* ---- TC-LOOP-104: geometry guards ------------------------------ */
    uint16_t small = 0xABCDu;
    assert(modp_pack_band(out, sizeof(out), 1, 0, 0, 1, 1,
                          &small, 2) == MODP_HDR_SIZE + 2);  /* 1 px span */
    assert(modp_pack_band(out, sizeof(out), 1, 4, 8, 4, 16,
                          wire, 64) == 0);    /* x1 <= x0 refused       */
    assert(modp_pack_band(out, sizeof(out), 1, 0, 8, 4, 16,
                          wire, 62) == 0);    /* payload != w*h*2       */
    static uint16_t big[MODP_MAX_PAYLOAD / 2 + 1];
    assert(modp_pack_band(out, sizeof(out), 1, 0, 0, 241, 8,
                          big, (uint16_t)sizeof(big)) == 0); /* > cap   */
    assert(modp_pack_band(out, 16, 1, 0, 0, 1, 1, &small, 2) == 0);

    printf("test_modp_framing: PASS (MODP v1 golden vectors)\n");
    return 0;
}
