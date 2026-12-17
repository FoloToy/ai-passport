// QMI8658A on the shared I2C bus. Only the motion worker owns this handle.
#include "bsp_motion.h"
#include "bsp_i2c.h"
#include "bsp_pins.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdbool.h>
#include <stddef.h>

enum {
    WHO_AM_I = 0x00, CHIP_ID = 0x05,
    CTRL1 = 0x02, CTRL2 = 0x03, CTRL3 = 0x04, CTRL7 = 0x08,
    TIMESTAMP_L = 0x30, ACCEL_X_L = 0x35,
    RESET_RESULT = 0x4d, RESET_REG = 0x60,
    CTRL1_AWAKE = 0x40,  // sensorDisable clear, auto-increment, little endian.
    IO_MS = 5, RESET_POLLS = 50,
};

static const char *TAG = "bsp_motion";
static i2c_master_dev_handle_t s_dev;
static bool s_ready;
static bool s_disable_needed;
static bsp_motion_mode_t s_mode;
static uint32_t s_last_stamp;

static esp_err_t read_reg(uint8_t reg, uint8_t *out, size_t len) {
    return i2c_master_transmit_receive(s_dev, &reg, 1, out, len, IO_MS);
}

static esp_err_t write_reg(uint8_t reg, uint8_t value) {
    const uint8_t bytes[] = {reg, value};
    return i2c_master_transmit(s_dev, bytes, sizeof(bytes), IO_MS);
}

esp_err_t bsp_motion_deinit(void) {
    if (!s_dev) return ESP_OK;
    s_ready = false;
    // Keep the handle on failure. Retry only the unfinished step, including
    // when an unknown device must be detached without writing any register.
    if (s_disable_needed) {
        esp_err_t err = write_reg(CTRL7, 0x00);
        if (err != ESP_OK) return err;
        s_disable_needed = false;
    }
    esp_err_t err = i2c_master_bus_rm_device(s_dev);
    if (err == ESP_OK) s_dev = NULL;
    return err;
}

static esp_err_t identify(void) {
    uint8_t id;
    esp_err_t err = read_reg(WHO_AM_I, &id, 1);
    if (err != ESP_OK) return err;
    return id == CHIP_ID ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static esp_err_t reset_chip(void) {
    esp_err_t err = identify();  // An address ACK alone never authorizes a write.
    if (err != ESP_OK) return err;
    // The IMU can remain in power-down across an MCU reset. Its ID is still
    // readable, but a deferred reset can undo the later burst configuration.
    err = write_reg(CTRL1, CTRL1_AWAKE);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(20));  // Allow the oscillator to restart.
    err = write_reg(RESET_REG, 0xb0);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(20));
    for (int attempt = 0; attempt < RESET_POLLS; ++attempt) {
        uint8_t status;
        err = read_reg(RESET_RESULT, &status, 1);
        if (err != ESP_OK) return err;
        if (status == 0x80) return identify();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return ESP_ERR_TIMEOUT;
}

static esp_err_t configure(bsp_motion_mode_t mode) {
    const bool gyro = mode == BSP_MOTION_ACCEL_GYRO;
    esp_err_t err = reset_chip();
    if (err != ESP_OK) return err;
    err = write_reg(CTRL7, 0x00);  // Configure with both sensors off.
    if (err != ESP_OK) return err;
    err = write_reg(CTRL1, CTRL1_AWAKE);
    if (err != ESP_OK) return err;
    uint8_t ctrl1;
    err = read_reg(CTRL1, &ctrl1, 1);
    if (err != ESP_OK) return err;
    if (ctrl1 != CTRL1_AWAKE) {
        ESP_LOGE(TAG, "CTRL1 readback 0x%02X, expected 0x%02X", ctrl1, CTRL1_AWAKE);
        return ESP_ERR_INVALID_STATE;
    }
    err = write_reg(CTRL2, gyro ? 0x15 : 0x16);  // ±4 g, 224.2 Hz or 125 Hz.
    if (err != ESP_OK) return err;
    if (gyro) {
        err = write_reg(CTRL3, 0x55);  // ±512 °/s, same rate as acceleration.
        if (err != ESP_OK) return err;
    }
    // A timeout can occur after the chip has accepted the enable write.
    s_disable_needed = true;
    err = write_reg(CTRL7, gyro ? 0x03 : 0x01);
    if (err != ESP_OK) return err;
    vTaskDelay(pdMS_TO_TICKS(gyro ? 250 : 40));  // Gyro needs longer to start.
    return ESP_OK;
}

esp_err_t bsp_motion_init(bsp_motion_mode_t mode) {
    if (mode != BSP_MOTION_ACCEL && mode != BSP_MOTION_ACCEL_GYRO) return ESP_ERR_INVALID_ARG;
    if (s_ready) return s_mode == mode ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (s_dev) return ESP_ERR_INVALID_STATE;  // Pending cleanup.

    esp_err_t err = bsp_i2c_init();
    if (err != ESP_OK) return err;
    i2c_master_bus_handle_t bus = bsp_i2c_bus();
    if (!bus) return ESP_ERR_INVALID_STATE;
    vTaskDelay(pdMS_TO_TICKS(20));  // Allow for power-on before the first probe.

    const uint8_t addresses[] = {BSP_I2C_QMI8658A_ADDR_HIGH, BSP_I2C_QMI8658A_ADDR_LOW};
    for (size_t i = 0; i < sizeof(addresses); ++i) {
        err = i2c_master_probe(bus, addresses[i], IO_MS);
        if (err == ESP_ERR_NOT_FOUND) continue;
        if (err != ESP_OK) return err;
        const i2c_device_config_t cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addresses[i],
            .scl_speed_hz = 100000,
        };
        err = i2c_master_bus_add_device(bus, &cfg, &s_dev);
        if (err != ESP_OK) return err;
        err = configure(mode);
        if (err == ESP_OK) {
            s_mode = mode;
            s_last_stamp = UINT32_MAX;  // Outside the 24-bit range, so zero is valid.
            s_ready = true;
            ESP_LOGI(TAG, "QMI8658A at 0x%02X, gyro %s", addresses[i],
                     mode == BSP_MOTION_ACCEL_GYRO ? "on" : "off");
            return ESP_OK;
        }
        esp_err_t cleanup = bsp_motion_deinit();
        if (cleanup != ESP_OK) {
            ESP_LOGE(TAG, "0x%02X init failed (%s), retry deinit (%s)", addresses[i],
                     esp_err_to_name(err), esp_err_to_name(cleanup));
            return cleanup;
        }
        if (err != ESP_ERR_NOT_FOUND) return err;
    }
    return ESP_ERR_NOT_FOUND;
}

static esp_err_t read_timestamp(uint32_t *stamp) {
    uint8_t b[3];
    esp_err_t err = read_reg(TIMESTAMP_L, b, sizeof(b));
    if (err != ESP_OK) return err;
    *stamp = b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16);
    return ESP_OK;
}

static void decode_xyz(const uint8_t *bytes, int16_t xyz[3]) {
    for (int i = 0; i < 3; ++i) {
        xyz[i] = (int16_t)(bytes[2 * i] | ((uint16_t)bytes[2 * i + 1] << 8));
    }
}

static bool all_equal(const int16_t xyz[3], int16_t value) {
    return xyz[0] == value && xyz[1] == value && xyz[2] == value;
}

static bool invalid_accel(const int16_t xyz[3]) {
    // Reject empty, all-ones and fully clipped frames, not single-axis peaks.
    if (all_equal(xyz, 0) || all_equal(xyz, -1)) return true;
    for (int i = 0; i < 3; ++i) {
        if (xyz[i] != INT16_MIN && xyz[i] != INT16_MAX) return false;
    }
    return true;
}

esp_err_t bsp_motion_read(bsp_motion_sample_t *out) {
    if (!out) return ESP_ERR_INVALID_ARG;
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    const bool gyro = s_mode == BSP_MOTION_ACCEL_GYRO;
    for (int attempt = 0; attempt < 2; ++attempt) {
        uint32_t before, after;
        uint8_t data[12];
        esp_err_t err = read_timestamp(&before);
        if (err != ESP_OK) return err;
        if (before == s_last_stamp) return ESP_ERR_NOT_FINISHED;
        err = read_reg(ACCEL_X_L, data, gyro ? 12 : 6);
        if (err != ESP_OK) return err;
        err = read_timestamp(&after);
        if (err != ESP_OK) return err;
        if (before != after) continue;  // Conversion during burst, retry once.

        s_last_stamp = before;  // Consume invalid frames too.
        bsp_motion_sample_t sample = {.timestamp = before};
        decode_xyz(data, sample.accel);
        if (invalid_accel(sample.accel)) return ESP_ERR_NOT_FINISHED;
        if (gyro) {
            decode_xyz(data + 6, sample.gyro);
            // All three axes can read minimum while the gyro is starting.
            if (all_equal(sample.gyro, INT16_MIN)) return ESP_ERR_NOT_FINISHED;
        }
        *out = sample;
        return ESP_OK;
    }
    return ESP_ERR_NOT_FINISHED;
}
