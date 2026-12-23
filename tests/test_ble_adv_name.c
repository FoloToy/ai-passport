/* test_ble_adv_name.c - host regression for the Card Sync advertising name.
 *
 * DEF-20261223-BLE-02 (High): VISLOOP round 2 advertised "Mochi-A2AC" for
 * BLE address ac:a2:6a:ff:74:5e because the formatter took addr[4],
 * addr[5] (NimBLE little-endian) = the display-order HEAD, swapped. The
 * contract (shared/sprint1_ble_card_sync.md section 1, TC-S1BLE-010) is
 * "Mochi-XXXX", XXXX = MAC last 2 bytes hex in display order.
 *
 *   TC-BLE-010-1  SDET fixed vector {5e,74,02,00,00,00} -> Mochi-745E
 *   TC-BLE-010-2  round-2 unit vector (ac:a2:6a:ff:74:5e) -> Mochi-745E
 *   TC-BLE-010-3  head/tail discriminator: display 66:55:44:33:22:11
 *                 -> Mochi-2211, never Mochi-6655
 *   TC-BLE-010-4  extremes: all-zero -> Mochi-0000, all-FF -> Mochi-FFFF
 *   TC-BLE-010-5  guards: exact fit, truncation, NULL addr/out, out_len 0
 */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "ble_adv_name.h"

static void expect(const uint8_t addr[6], const char *want)
{
    char got[16];
    memset(got, 0x7f, sizeof(got));           /* poison: NUL must be ours */
    int n = mochi_ble_format_adv_name(addr, got, sizeof(got));
    assert(n == (int)strlen(want));
    assert(strcmp(got, want) == 0);
    assert(got[MOCHI_ADV_NAME_LEN - 1] == '\0');
}

int main(void)
{
    static_assert(sizeof("Mochi-0000") == MOCHI_ADV_NAME_LEN,
                  "MOCHI_ADV_NAME_LEN must be the exact fit");

    /* ---- TC-BLE-010-1: SDET fixed vector --------------------------- */
    static const uint8_t sdet_vec[6] = { 0x5e, 0x74, 0x02, 0x00, 0x00, 0x00 };
    expect(sdet_vec, "Mochi-745E");

    /* ---- TC-BLE-010-2: the round-2 unit, NimBLE order --------------- */
    static const uint8_t unit[6] = { 0x5e, 0x74, 0xff, 0x6a, 0xa2, 0xac };
    expect(unit, "Mochi-745E");              /* was Mochi-A2AC in round 2 */

    /* ---- TC-BLE-010-3: head vs tail -------------------------------- */
    static const uint8_t head_tail[6] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 };
    expect(head_tail, "Mochi-2211");         /* display 66:55:44:33:22:11 */

    /* ---- TC-BLE-010-4: extremes ------------------------------------ */
    static const uint8_t zeros[6] = { 0, 0, 0, 0, 0, 0 };
    static const uint8_t ones[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    expect(zeros, "Mochi-0000");
    expect(ones, "Mochi-FFFF");

    /* hex digits are upper case, one nibble per octet (0x0a -> "0A") */
    static const uint8_t nibble[6] = { 0x0a, 0x01, 0, 0, 0, 0 };
    expect(nibble, "Mochi-010A");

    /* ---- TC-BLE-010-5: guards -------------------------------------- */
    char exact[MOCHI_ADV_NAME_LEN];
    assert(mochi_ble_format_adv_name(unit, exact, sizeof(exact)) == 10);
    assert(strcmp(exact, "Mochi-745E") == 0);

    char small[MOCHI_ADV_NAME_LEN - 1];
    memset(small, 0x7f, sizeof(small));
    assert(mochi_ble_format_adv_name(unit, small, sizeof(small)) == -1);
    assert(small[0] == '\0');                /* never a partial name */

    char one[1] = { 0x7f };
    assert(mochi_ble_format_adv_name(unit, one, sizeof(one)) == -1);
    assert(one[0] == '\0');

    char buf[16];
    memset(buf, 0x7f, sizeof(buf));
    assert(mochi_ble_format_adv_name(NULL, buf, sizeof(buf)) == -1);
    assert(buf[0] == '\0');
    assert(mochi_ble_format_adv_name(unit, NULL, sizeof(buf)) == -1);
    assert(mochi_ble_format_adv_name(unit, buf, 0) == -1);

    printf("test_ble_adv_name: PASS (Mochi-XXXX display-order tail)\n");
    return 0;
}
