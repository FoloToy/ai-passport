// Standalone application. One task owns the IMU and publishes the latest view.
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_i2c.h"
#include "bsp_motion.h"
#include "esp_attr.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "plot.h"
#include "sample_window.h"
#include <stdatomic.h>

static QueueHandle_t latest;
static atomic_int battery = -1;
static const char *TAG = "motion";
static DMA_ATTR uint16_t pixels[ROWS * W];
_Static_assert(W == 240 && H == 320 && H % ROWS == 0, "portrait display");

static uint32_t millis(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void on_button(bsp_btn_t btn, bsp_btn_ev_t event, void *worker)
{
    if (btn == BSP_BTN_OK && event == BSP_BTN_PRESS) xTaskNotifyGive((TaskHandle_t)worker);
}

static void read_battery(void *arg)
{
    (void)arg;
    esp_err_t err = bsp_battery_init();
    if (err == ESP_OK || err == ESP_ERR_TIMEOUT) {
        for (;;) {
            atomic_store(&battery, bsp_battery_soc());
            vTaskDelay(pdMS_TO_TICKS(15000));
        }
    }
    vTaskDelete(NULL);
}

static void sample_task(void *arg)
{
    (void)arg;
    bool retried = false;
    for (;;) {
        snapshot_t frame = {.status = STARTING};
        xQueueOverwrite(latest, &frame);
        // Retry a failed cleanup before attempting another initialization.
        esp_err_t err = bsp_motion_deinit();
        if (err == ESP_OK) err = bsp_motion_init(SENSOR_MODE);
        if (err != ESP_OK) {
            frame.status = err == ESP_ERR_NOT_FOUND ? MISSING : FAULT;
            ESP_LOGW(TAG, "Sensor unavailable (%s)", esp_err_to_name(err));
        } else {
            sample_window_t window = {.last_live_ms = millis(), .allow_restart = !retried};
            while (true) {
                if (ulTaskNotifyTake(pdTRUE, 0) && frame.status == LIVE)
                    action(&frame.instrument);
                bsp_motion_sample_t sample;
                err = bsp_motion_read(&sample);
                uint32_t now = millis();
                sample_step_t step = sample_step(&window, now, err);
                if (step == PUBLISH_SAMPLE) {
                    accept_sample(&frame.instrument, now, sample.accel, sample.gyro);
                    frame.received_ms = now;
                    if (frame.status != LIVE) ESP_LOGI(TAG, "Fresh samples");
                    frame.status = LIVE;
                    xQueueOverwrite(latest, &frame);
                } else if (step == RESTART_SENSOR) {
                    // Still CHECKING. Reinitialize once without the 30 s backoff.
                    ESP_LOGW(TAG, "No initial stream, restarting sensor once");
                    break;
                } else if (step == SAMPLE_EXPIRED) {
                    frame.status = (err == ESP_ERR_NOT_FINISHED || err == ESP_OK) ? STALE : FAULT;
                    ESP_LOGW(TAG, "Sample timeout (%s)",
                             err == ESP_OK ? "sparse samples" : esp_err_to_name(err));
                    break;
                } else if (err == ESP_OK && frame.status == LIVE) {
                    frame = (snapshot_t){.status = STARTING};
                    xQueueOverwrite(latest, &frame);
                }
                vTaskDelay(pdMS_TO_TICKS(16));
            }
        }
        if (bsp_motion_deinit() != ESP_OK) frame.status = FAULT;
        retried = frame.status == STARTING;
        if (retried) continue;
        xQueueOverwrite(latest, &frame);
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30000)); // OK retries sooner.
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(bsp_display_init());
    latest = xQueueCreate(1, sizeof(snapshot_t));
    if (!latest) {
        ESP_LOGE(TAG, "Snapshot queue failed");
        return;
    }
    // Serialize first bus creation. Later probes use the same BSP handle.
    if (bsp_i2c_init() == ESP_OK)
        xTaskCreate(read_battery, "battery", 3072, NULL, tskIDLE_PRIORITY+1, NULL);
    TaskHandle_t worker = NULL;
    if (xTaskCreate(sample_task, "imu", 3584, NULL, tskIDLE_PRIORITY+2, &worker) != pdPASS) {
        ESP_LOGE(TAG, "Sensor task failed");
        vQueueDelete(latest);
        return;
    }
    if (bsp_button_init(on_button, worker) != ESP_OK) ESP_LOGW(TAG, "OK unavailable");

    bool lit = false;
    snapshot_t snapshot = {0};
    TickType_t next = xTaskGetTickCount();
    for (;;) {
        xQueuePeek(latest, &snapshot, 0);
        uint32_t now = millis();
        if (snapshot.status == LIVE && now - snapshot.received_ms > 300) snapshot.status = STALE;
        int soc = atomic_load(&battery);
        for (int y = 0; y < H; y += ROWS) {
            paint(pixels, y, &snapshot, soc, now);
            ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(bsp_display_panel(), 0, y, W, y+ROWS, pixels));
            // ESP-IDF 5.5.3 SPI: drain the queue before reusing the DMA strip.
            ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(bsp_display_io(), -1, NULL, 0));
        }
        if (!lit) {
            bsp_display_backlight(75);
            lit = true;
        }
        if (!xTaskDelayUntil(&next, pdMS_TO_TICKS(40))) {
            vTaskDelay(1);
            next = xTaskGetTickCount();
        }
    }
}
