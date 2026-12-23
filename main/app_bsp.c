// app_bsp.c - fw logic HAL boundary on the AI Passport BSP (repo BSP).
//
// Implements the frozen fw bsp.h interface (main/fw/include/bsp.h) on top
// of the repo BSP + ESP-IDF primitives: CW2017 fuel gauge, ST7789 panel,
// LEDC backlight, esp_timer clock.
//
// Deliberately does NOT include the repo bsp_button.h: its bsp_btn_t
// collides with the frozen fw enum (same tag, different members). Keys go
// through app_button.c, the only TU allowed to include that header.
#include "bsp.h"                  /* fw interface being implemented      */
#include "bsp_battery.h"          /* repo BSP: CW2017 fuel gauge         */
#include "bsp_display.h"          /* repo BSP: panel handle + backlight  */

#include "esp_log.h"
#include "esp_lcd_panel_ops.h"
#include "esp_timer.h"

static const char *TAG = "app_bsp";

void bsp_backlight_set(uint8_t pct)
{
    bsp_display_backlight(pct);
}

void bsp_panel_off(void)
{
    /* ST7789 DISPOFF: stops GRAM scanning (backlight 0 alone does not);
     * image is retained, DISPON resumes instantly. SLEEPIN is one-way
     * and MUST NOT be used at runtime. */
    esp_lcd_panel_handle_t p = bsp_display_panel();
    if (p != NULL) {
        esp_lcd_panel_disp_on_off(p, false);
    } else {
        ESP_LOGE(TAG, "bsp_panel_off: no panel");
    }
}

void bsp_panel_on(void)
{
    esp_lcd_panel_handle_t p = bsp_display_panel();
    if (p != NULL) {
        esp_lcd_panel_disp_on_off(p, true);
    } else {
        ESP_LOGE(TAG, "bsp_panel_on: no panel");
    }
}

uint32_t bsp_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

void bsp_log(const char *tag, const char *msg)
{
    ESP_LOGI(tag, "%s", msg);
}

/* G-03 (frozen): battery percent from the CW2017 fuel gauge, not the ADC
 * divider estimate in the porting notes (the real board HAS the gauge). */
uint8_t bsp_battery_pct(void)
{
    int v = bsp_battery_soc();
    if (v < 0) {
        return 0;      /* gauge not talking: report empty, not garbage */
    }
    if (v > 100) {
        return 100;
    }
    return (uint8_t)v;
}
