/* wifi_qr.h - WiFi Setting QR payload builder + encoder wrapper (WIFISET-V1).
 *
 * AC-5 / SPEC §4.2: the wrapper file (wifi_qr.c) must never log or print a
 * single byte of the payload - the payload carries the AP password.  The
 * payload string is only ever handed to the vendored Nayuki qrcodegen
 * encoder (main/qrcodegen.c, MIT, copied verbatim from the Espressif
 * qrcode component 0.2.0) and turned into module bits.
 *
 * Geometry is pinned by SPEC v0.5.3 §4.2 (v0.2 MJ-2): ECC M, version 3
 * (29x29 modules), s = 5 px, quiet zone 4 modules = 20 px, white box
 * 185x185 at [28,213) x [40,225).
 */
#ifndef WIFI_QR_H
#define WIFI_QR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WIFI_QR_VERSION        3
#define WIFI_QR_ECC            1          /* qrcodegen_Ecc_MEDIUM */
#define WIFI_QR_SIZE           29         /* modules per side (v3) */
#define WIFI_QR_MODULE_PX      5
#define WIFI_QR_QUIET_MOD      4
#define WIFI_QR_QUIET_PX       (WIFI_QR_QUIET_MOD * WIFI_QR_MODULE_PX) /* 20 */
#define WIFI_QR_SYMBOL_PX      (WIFI_QR_SIZE * WIFI_QR_MODULE_PX)      /* 145 */
#define WIFI_QR_BOX_PX         ((WIFI_QR_SIZE + 2 * WIFI_QR_QUIET_MOD) * WIFI_QR_MODULE_PX) /* 185 */
#define WIFI_QR_BOX_X          28
#define WIFI_QR_BOX_Y          40
#define WIFI_QR_SYM_X          (WIFI_QR_BOX_X + WIFI_QR_QUIET_PX)      /* 48 */
#define WIFI_QR_SYM_Y          (WIFI_QR_BOX_Y + WIFI_QR_QUIET_PX)      /* 60 */
#define WIFI_QR_MAX_PAYLOAD    42         /* v3-M byte-mode capacity (SPEC §4.2) */
#define WIFI_QR_BUFFER_LEN     (((WIFI_QR_SIZE * WIFI_QR_SIZE) + 7) / 8 + 1) /* 107 */
#define WIFI_QR_AP_SSID_MAX    16         /* U2 hard limit: payload = 26 + len(ssid) */

/* One encoded QR symbol: 29 rows x 29 module bits, MSB-first per row byte
 * (row[y][x >> 3], bit 7 - (x & 7); set = dark module). */
typedef struct {
    uint8_t size;                          /* always WIFI_QR_SIZE when valid */
    uint8_t row[WIFI_QR_SIZE][4];          /* 29 bits used of 32 per row      */
} wifi_qr_t;

/* Build `WIFI:T:WPA;S:<ap_ssid>;P:<ap_pass>;;` into out (NUL terminated).
 * Returns the payload length in bytes, or -1 when it would exceed
 * WIFI_QR_MAX_PAYLOAD (or a buffer is too small).  SPEC §4.2: over the v3-M
 * ceiling the card must stop and report - never resize the symbol. */
int wifi_qr_payload(const char *ap_ssid, const char *ap_pass, char *out,
                    size_t cap);

/* Encode payload into *out with ECC M, min version 1, max version 3,
 * boostEcl = true (SPEC §4.2).  Returns false when the payload does not fit
 * version 3 / ECC M.  Uses static buffers (no heap). */
bool wifi_qr_encode(const char *payload, wifi_qr_t *out);

/* True when module (x, y) is dark (in range only). */
bool wifi_qr_module(const wifi_qr_t *qr, int x, int y);

#endif /* WIFI_QR_H */
