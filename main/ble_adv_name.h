/* ble_adv_name.h - Card Sync advertising name (pure, host-testable).
 *
 * Contract (shared/sprint1_ble_card_sync.md section 1, TC-S1BLE-010):
 * the device advertises as "Mochi-XXXX" with XXXX = the last two octets
 * of its BLE MAC in DISPLAY order, upper-case hex.
 *
 * Kept free of ESP-IDF/NimBLE headers so the byte-order rule can be
 * pinned by a host test (tests/test_ble_adv_name.c, DEF-20261223-BLE-02).
 */
#ifndef MOCHI_BLE_ADV_NAME_H
#define MOCHI_BLE_ADV_NAME_H

#include <stddef.h>
#include <stdint.h>

/* "Mochi-" + 4 hex digits + NUL */
#define MOCHI_ADV_NAME_LEN 11

/* Write the advertising name for `addr` into `out`.
 *
 * addr    NimBLE identity address in little-endian octet order, exactly
 *         as ble_hs_id_copy_addr() returns it: addr[0] is the LAST octet
 *         of the printed MAC (ac:a2:6a:ff:74:5e -> {5e,74,ff,6a,a2,ac}),
 *         so the display-order tail is addr[1], addr[0].
 * out     destination buffer, NUL-terminated on every path that returns
 *         with out_len > 0.
 * out_len size of `out`; MOCHI_ADV_NAME_LEN is the exact fit.
 *
 * Returns the number of characters written excluding the NUL (10), or -1
 * when out is NULL, out_len is 0, addr is NULL, or the name would be
 * truncated - a partial name is never handed to GAP. On -1 with
 * out_len > 0, out[0] is set to '\0'.
 */
int mochi_ble_format_adv_name(const uint8_t addr[6], char *out,
                              size_t out_len);

#endif /* MOCHI_BLE_ADV_NAME_H */
