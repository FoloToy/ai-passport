/* wifi_qr.c - WiFi Setting QR payload + encoder wrapper (WIFISET-V1).
 *
 * Wrapper file of SPEC §4.2 / AC-5: this translation unit carries zero
 * log or console-output statements (checked by the AC-5 static grep), so
 * the WIFI: payload with the AP password can never leave the device over
 * the serial console.  Only the bounded string builder snprintf() is used
 * to assemble the payload text.
 *
 * The encoder is the vendored Project Nayuki qrcodegen (MIT, qrcodegen.c /
 * qrcodegen.h, verbatim from the Espressif qrcode component 0.2.0).  The
 * IDF built-in QR helper is not used: it is not part of ESP-IDF 5.5.3 and
 * its implementation logs the payload text (WIFISET-V1 §4.2).
 * Parameters are locked (SPEC §4.2): ECC MEDIUM, min = 1, max = 3,
 * boostEcl = true; buffers: static (0 B heap), 2 x 107 B.
 */
#include "wifi_qr.h"

#include <stdio.h>
#include <string.h>

#include "qrcodegen.h"

#define QR_BUF_LEN  qrcodegen_BUFFER_LEN_FOR_VERSION(WIFI_QR_VERSION) /* 107 */

/* static encode buffers: 0 B heap, 2 x 107 B in .bss (SPEC §4.2) */
static uint8_t s_qr_temp[QR_BUF_LEN];
static uint8_t s_qr_code[QR_BUF_LEN];

int wifi_qr_payload(const char *ap_ssid, const char *ap_pass, char *out,
                    size_t cap)
{
    if (ap_ssid == NULL || ap_pass == NULL || out == NULL || cap == 0) {
        return -1;
    }
    /* WIFI:T:WPA;S:<ssid>;P:<pass>;;   (SPEC §4.2).  The AP SSID/pass
     * character set [A-Za-z0-9-] needs no escaping; payload length is
     * 26 + strlen(ssid) + strlen(pass). */
    const char *pre = "WIFI:T:WPA;S:";
    const char *mid = ";P:";
    const char *post = ";;";
    size_t sl = strlen(ap_ssid);
    size_t pl = strlen(ap_pass);
    size_t total = strlen(pre) + sl + strlen(mid) + pl + strlen(post);
    if (total > WIFI_QR_MAX_PAYLOAD || total + 1 > cap) {
        return -1;
    }
    int n = snprintf(out, cap, "%s%s%s%s%s", pre, ap_ssid, mid, ap_pass, post);
    if (n < 0 || (size_t)n != total) {
        return -1;
    }
    return (int)total;
}

bool wifi_qr_encode(const char *payload, wifi_qr_t *out)
{
    if (payload == NULL || out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    /* ECC MEDIUM (ecc = 1), min version 1, max version 3, auto mask,
     * boostEcl = true - the exact locked parameter set (SPEC §4.2). */
    bool ok = qrcodegen_encodeText(payload, s_qr_temp, s_qr_code,
                                   qrcodegen_Ecc_MEDIUM, 1, WIFI_QR_VERSION,
                                   qrcodegen_Mask_AUTO, true);
    if (!ok) {
        return false;
    }
    int n = qrcodegen_getSize(s_qr_code);
    if (n != WIFI_QR_SIZE) {
        return false;               /* never resize the symbol (SPEC §4.2) */
    }
    out->size = (uint8_t)n;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            if (qrcodegen_getModule(s_qr_code, x, y)) {
                out->row[y][x >> 3] |= (uint8_t)(1u << (7 - (x & 7)));
            }
        }
    }
    return true;
}

bool wifi_qr_module(const wifi_qr_t *qr, int x, int y)
{
    if (qr == NULL || x < 0 || y < 0 || x >= qr->size || y >= qr->size) {
        return false;
    }
    return (qr->row[y][x >> 3] >> (7 - (x & 7))) & 1u;
}
