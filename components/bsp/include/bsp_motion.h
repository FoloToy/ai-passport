// Optional QMI8658A on AI Passport Motion. Standard has neither sensor.
#pragma once

#include <stdint.h>
#include "esp_err.h"

#define BSP_MOTION_COUNTS_PER_G    8192    // ±4 g
#define BSP_MOTION_COUNTS_PER_DPS  64      // ±512 °/s

typedef enum {
    BSP_MOTION_ACCEL,
    BSP_MOTION_ACCEL_GYRO,
} bsp_motion_mode_t;

typedef struct {
    int16_t accel[3];     // Native sensor XYZ, counts.
    int16_t gyro[3];      // Native sensor XYZ, counts. Zero in BSP_MOTION_ACCEL.
    uint32_t timestamp;   // Wrapping 24-bit sample counter, not milliseconds.
} bsp_motion_sample_t;

// All calls block. Use one owner task, outside callbacks and the LVGL lock.
// Serialize startup with other shared I2C users. Init calls bsp_i2c_init(),
// identifies the chip, resets it and waits for sensor startup. ESP_ERR_NOT_FOUND
// means no matching chip. Other I2C failures propagate. Repeating the same
// mode is a no-op. To change modes or recover, deinit before initializing again.
esp_err_t bsp_motion_init(bsp_motion_mode_t mode);

// Reads one fresh sample. Retries once if a conversion crosses the data burst.
// ESP_ERR_NOT_FINISHED means skip a duplicate, crossed or invalid sample and
// poll later. Only ESP_OK changes *out. Confirm several fresh readings before
// enabling motion controls. A successful init alone cannot establish liveness.
esp_err_t bsp_motion_read(bsp_motion_sample_t *out);

// Stop polling and call before bsp_i2c_prepare_deep_sleep(). Disables the
// sensors and detaches only this device. Safe to repeat. If cleanup fails
// here or during init, reads and reinit are blocked until deinit succeeds.
esp_err_t bsp_motion_deinit(void);
