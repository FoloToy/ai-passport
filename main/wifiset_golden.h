/* wifiset_golden.h - fixed parameter set for the 29 WIFISET-V1 golden
 * scenes (host render and the debug-variant device dump must agree).
 *
 * These are example / test values only (SPEC §6): the AP SSID is the
 * `AIPassport-XXXX` example used in the §11 host render (1A2B), the AP
 * password is the §11 example, the home SSID is the SPEC test AP
 * `test-ssid` and the address is the DESIGN §3.5 example.
 */
#ifndef WIFISET_GOLDEN_H
#define WIFISET_GOLDEN_H

#define WIFISET_GOLDEN_AP_SSID   "AIPassport-1A2B"
#define WIFISET_GOLDEN_AP_PASS   "Ab3dE9f2"
#define WIFISET_GOLDEN_SSID      "test-ssid"
#define WIFISET_GOLDEN_IP        "192.168.1.23"
#define WIFISET_GOLDEN_BATTERY   98

#endif /* WIFISET_GOLDEN_H */
