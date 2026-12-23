// render_port.c - device draw surface for the direct renderer.
//
// Wraps esp_lcd_panel_draw_bitmap and closes the DEF-20261222-LCD-01 root
// cause D: the ST7789 SPI link queues color transfers asynchronously
// (esp_lcd_panel_io_spi.c uses spi_device_queue_trans, trans_queue_depth
// = 10, DMA reads straight out of the caller's buffer), so the renderer
// must not overwrite its band buffer until the transfer completes. The
// BSP panel io is created without on_color_trans_done; IDF 5.5 allows
// registering it afterwards via esp_lcd_panel_io_register_event_callbacks,
// so we hook the BSP io, count completions on a semaphore, and block in
// flush_wait() before the renderer reuses the buffer.
#include "render_port.h"

#include "bsp_display.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "render_port";

static SemaphoreHandle_t s_color_done;
static uint32_t s_timeouts;

/* SPI post-transaction context: FromISR API only. Returns whether a high
 * priority task was woken (esp_lcd_panel_io_color_trans_done_cb_t). */
static IRAM_ATTR bool color_trans_done_cb(esp_lcd_panel_io_handle_t io,
                                          esp_lcd_panel_io_event_data_t *edata,
                                          void *user_ctx)
{
    (void)io;
    (void)edata;
    (void)user_ctx;
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_color_done, &woken);
    return woken == pdTRUE;
}

static bool esp_draw(void *ctx, int16_t x0, int16_t y0, int16_t x1,
                     int16_t y1, const uint16_t *pixels)
{
    (void)ctx;
    esp_lcd_panel_handle_t panel = bsp_display_panel();
    if (panel == NULL) {
        ESP_LOGE(TAG, "esp_draw: display not initialized");
        return false;
    }
    esp_err_t e = esp_lcd_panel_draw_bitmap(panel, x0, y0, x1, y1,
                                           (const void *)pixels);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "draw_bitmap(%d,%d..%d,%d) failed: %s",
                 (int)x0, (int)y0, (int)x1, (int)y1, esp_err_to_name(e));
        return false;
    }
    return true;
}

static bool esp_flush_wait(void *ctx, uint32_t timeout_ms)
{
    (void)ctx;
    if (s_color_done == NULL) {
        /* callback could not be registered (no io yet): fall back to a
         * fixed stall so a stuck SPI does not corrupt us instantly */
        vTaskDelay(pdMS_TO_TICKS(2));
        return true;
    }
    if (xSemaphoreTake(s_color_done, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        s_timeouts++;
        ESP_LOGE(TAG, "color trans_done timeout after %ums (total %lu): "
                 "band buffer reuse may tear", (unsigned)timeout_ms,
                 (unsigned long)s_timeouts);
        return false;
    }
    return true;
}

const render_port_t *render_port_esp_lcd(void)
{
    static render_port_t port = {
        .draw = esp_draw,
        .flush_wait = esp_flush_wait,
        .ctx = NULL,
    };
    if (s_color_done == NULL) {
        SemaphoreHandle_t sem = xSemaphoreCreateCounting(1, 0);
        esp_lcd_panel_io_handle_t io = bsp_display_io();
        if (sem != NULL && io != NULL) {
            esp_lcd_panel_io_callbacks_t cbs = {
                .on_color_trans_done = color_trans_done_cb,
            };
            esp_err_t e = esp_lcd_panel_io_register_event_callbacks(io, &cbs, NULL);
            if (e == ESP_OK) {
                s_color_done = sem;
                ESP_LOGD(TAG, "color trans_done callback registered");
            } else {
                ESP_LOGE(TAG, "register_event_callbacks failed: %s",
                         esp_err_to_name(e));
                vSemaphoreDelete(sem);
            }
        } else {
            if (sem != NULL) {
                vSemaphoreDelete(sem);
            }
            ESP_LOGE(TAG, "no panel io handle; falling back to stall-based flush wait");
        }
    }
    return &port;
}
