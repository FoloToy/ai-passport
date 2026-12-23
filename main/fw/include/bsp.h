/* bsp.h - board support interface (HAL boundary).
 *
 * Target implementation (hal/bsp_esp32c3.c, built with ESP-IDF 5.5.3):
 *   - backlight : GPIO21 LEDC PWM 5 kHz / 10-bit -> bsp_display_backlight(0..100)
 *   - panel     : ST7789 over esp_lcd SPI; DISPOFF (0x28) / DISPON (0x29)
 *   - buttons   : 3 ADC keys (left / right / ok) via adc_oneshot
 *   - time      : esp_timer_get_time()/1000
 *   - battery   : ADC divider read -> coarse pct table (G-03)
 * Host implementation (test/bsp_host.c) records calls for assertions.
 *
 * NOTE: GPIO21 conflicts with UART0 default TX on some boards; the AI
 * Passport BSP already routes it, do not enable UART0 TX on GPIO21.
 */
#ifndef BSP_H
#define BSP_H

#include "fw_types.h"

typedef enum {
    BSP_BTN_NONE = 0,
    BSP_BTN_LEFT,   /* switch card left  / prev */
    BSP_BTN_RIGHT,  /* switch card right / next */
    BSP_BTN_OK,     /* confirm / enter            */
    BSP_BTN_BACK    /* reserved; AI Passport has 3 keys, long-press OK maps here */
} bsp_btn_t;

/* backlight percent 0..100 (LEDC). 0 = LED off, panel still scanning. */
void bsp_backlight_set(uint8_t pct);

/* ST7789 DISPOFF: stops panel scanning of GRAM (retains image, instant resume).
 * SLEEP IN (0x10) is one-way before deep sleep - MUST NOT be used at runtime. */
void bsp_panel_off(void);
/* ST7789 DISPON. Wake order rule: panel ON first, THEN backlight, otherwise
 * one unprepared frame flashes. Enforced by power.c, not by callers. */
void bsp_panel_on(void);

/* monotonic ms */
uint32_t bsp_now_ms(void);

/* debug log (SWO/UART/esp_log on target; printf on host) */
void bsp_log(const char *tag, const char *msg);

/* battery percent 0..100 (G-03, frozen by Teddy 2026-12-21).
 * Target (hal/bsp_esp32c3.c): one-shot ADC read on the battery divider
 * into a coarse voltage->pct table; AI Passport has NO fuel-gauge IC,
 * so the value is indicative only (accuracy listed for #04 acceptance).
 * Host (test/bsp_host.c): returns a settable fake for assertions. */
uint8_t bsp_battery_pct(void);

#endif
