// modp_framing.h - MODP v1 wire format for the visual regression loop (L1).
//
// Pure C, no IDF/ESP includes: the same bytes are produced by the device
// capture port (main/capture_port.c, Kconfig MOCHI_DEBUG_DUMP) and verified
// byte-for-byte by the host framing test (tests/test_modp_framing.c) and
// the reference decoder (tools/dump_decode.py).
//
// Frame layout (all multi-byte fields LITTLE-ENDIAN except the payload,
// which is the raw big-endian RGB565 band already queued for the panel):
//
//   off  0  magic 'M','O','D','P'
//   off  4  ver    u8   = MODP_VER (1)
//   off  5  flags  u8   = MODP_FLAG_BAND or MODP_FLAG_END
//   off  6  seq    u16  LE, wraps, per-boot frame counter
//   off  8  x0     s16  LE
//   off 10  y0     s16  LE
//   off 12  x1     s16  LE   (EXCLUSIVE, same convention as draw_bitmap)
//   off 14  y1     s16  LE   (EXCLUSIVE)
//   off 16  nbytes u16  LE   (w*h*2 for bands, 0 for the END marker)
//   off 18  crc16  u16  LE   CRC-16/CCITT-FALSE over bytes 4..17 + payload
//   off 20  payload (nbytes raw wire bytes)
//
// End coordinates being exclusive lets the decoder replay spans onto the
// canvas with the exact same arithmetic the panel driver uses.
//
// Robustness rule for the decoder: the stream shares the console with log
// lines, so never assume frame alignment - rescan for the magic, validate
// the CRC, and drop anything that fails. Device frames are written with a
// single driver call each, so log noise only lands BETWEEN frames.
#ifndef MODP_FRAMING_H
#define MODP_FRAMING_H

#include <stddef.h>
#include <stdint.h>

#define MODP_HDR_SIZE      20u
#define MODP_VER           1u
#define MODP_FLAG_BAND     0x01u
#define MODP_FLAG_END      0x02u
/* 240 px * 8 rows * 2 B, the largest band fill_rows can ever queue */
#define MODP_MAX_PAYLOAD   3840u
#define MODP_FRAME_MAX     (MODP_HDR_SIZE + MODP_MAX_PAYLOAD)

/* CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no xorout.
 * check value: crc16("123456789") == 0x29B1 */
uint16_t modp_crc16_update(uint16_t crc, const uint8_t *data, size_t len);
uint16_t modp_crc16(const uint8_t *data, size_t len);

/* Pack one BAND frame into out (header + payload copied in, one contiguous
 * buffer so the caller can hand it to a single atomic driver write).
 * wire = the exact bytes queued to the panel (big-endian RGB565 in memory
 * order). nbytes must equal (x1-x0)*(y1-y0)*2 and fit MODP_MAX_PAYLOAD.
 * Returns the packed size, or 0 on bad geometry (caller drops the frame). */
size_t modp_pack_band(uint8_t *out, size_t cap,
                      uint16_t seq, int16_t x0, int16_t y0,
                      int16_t x1, int16_t y1,
                      const uint16_t *wire, uint16_t nbytes);

/* Pack the END-of-scene marker (nbytes = 0, coords 0). */
size_t modp_pack_end(uint8_t *out, size_t cap, uint16_t seq);

#endif
