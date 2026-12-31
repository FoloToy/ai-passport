/* clk_port.h - RAK-15 FACECLOCK-V1 device port (ESP-IDF side).
 *
 * Implements the world around the pure clock state machine (clk_sm.c):
 * the read-only NVS credential load, the raw CW2017 battery read, the
 * STA + SNTP attempt radio and the `clk: heap` stage lines.
 */
#ifndef CLK_PORT_H
#define CLK_PORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "clk_sm.h"

/* NVS wifi creds (namespace wifi, keys ssid/pass), READ-ONLY: the clock
 * never writes NVS (SPEC §5.2). True when both are present and valid with
 * the same rule as wifiset_boot (`wf: nvs load has=1`). */
bool clk_port_creds(char *ssid, size_t ssid_cap, char *pass, size_t pass_cap);

/* Raw bsp_battery_soc(): 0..100 or -1 on failure (SPEC AC-17: the Face
 * path reads the BSP directly and must NOT go through bsp_battery_pct). */
int clk_port_batt_soc(void);

/* One sync attempt: bring STA up (and SNTP once the STA owns an IP). */
void clk_port_radio_start(const char *ssid, const char *pass);

/* Stop SNTP (if up) and tear the STA down; idempotent, silent. */
void clk_port_radio_stop(void);

/* Drain the radio event mailbox for this tick. The first GOT_IP of the
 * attempt also starts SNTP and logs `clk: heap stage=sta_up ...`. */
void clk_port_poll(clk_events_t *ev);

/* `clk: heap stage=<enter|sta_up|sync_ok|radio_off|exit> free=<n> largest=<n>`
 * (SPEC §5.1 #10, §5.5 path x stage table). */
void clk_port_heap(const char *stage);

#endif /* CLK_PORT_H */
