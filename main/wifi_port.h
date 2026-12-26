/* wifi_port.h - WIFISET-V1 device runtime (ESP-IDF side).
 *
 * Implements the actions the pure state machine (wifi_sm.c) asks for:
 * SoftAP (AIPassport-XXXX, WPA2, one client, channel 1), the httpd
 * configuration page + captive portal (wildcard httpd + lwIP raw UDP DNS),
 * the STA join, the NVS `wifi` namespace credentials and the heap samples
 * of SPEC §4.5.  All wf: log lines still come from wifi_sm.c.
 */
#ifndef WIFI_PORT_H
#define WIFI_PORT_H

#include <stdbool.h>
#include <stdint.h>

#include "wifi_sm.h"

/* Boot: read NVS `wifi` (ssid + pass), fill the context and log
 * `wf: nvs load has=<0|1>`.  Returns true when both keys are present. */
bool wifiset_boot(wf_ctx_t *c);

/* Pre heap sample after ble_stop / before esp_wifi_init (SPEC §4.5). */
void wifiset_on_enter(wf_ctx_t *c);

/* Perform the device actions flagged by the state machine. */
void wifiset_apply_acts(wf_ctx_t *c, uint32_t now_ms);

/* Drain Wi-Fi events and the pending POST mailbox into the state machine. */
void wifiset_poll(wf_ctx_t *c, uint32_t now_ms);

/* Paint the current scene; ws_qr / ws_wait time the QR paint and log
 * `wf: qr draw ms=` + the QR-stage heap line. */
void wifiset_paint(wf_ctx_t *c);

/* AP SSID from the STA MAC tail: AIPassport-XXXX (SPEC U2). */
bool wifiset_make_ap_ssid(char out[WF_AP_SSID_MAX + 1]);

#endif /* WIFI_PORT_H */
