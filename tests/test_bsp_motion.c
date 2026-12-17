// Link the production driver against a shared bus and a scripted QMI8658A.
#include "bsp_motion.h"
#include "bsp_i2c.h"
#include "bsp_pins.h"
#include "freertos/task.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { HIGH = BSP_I2C_QMI8658A_ADDR_HIGH, LOW = BSP_I2C_QMI8658A_ADDR_LOW, ID = 0x05 };

static const uint8_t six_axis_setup[][2] = {
    {2, 0x40}, {0x60, 0xb0}, {8, 0}, {2, 0x40}, {3, 0x15}, {4, 0x55}, {8, 3},
};
enum { SIX_AXIS_WRITES = sizeof(six_axis_setup) / sizeof(six_axis_setup[0]) };
static const uint8_t accel_setup[][2] = {
    {2, 0x40}, {0x60, 0xb0}, {8, 0}, {2, 0x40}, {3, 0x16}, {8, 1},
};
static const uint8_t sample_bytes[12] = {
    0, 32, 0, 224, 255, 127, 255, 255, 0, 128, 64, 0,
};

static int bus_token;
static struct {
    uint8_t ids[128], after_reset_id, ctrl1_readback, enabled, burst[12], writes[32][2];
    uint16_t attached;
    unsigned starts, probes, reads, nwrites, removes, polls, busy_polls;
    unsigned elapsed_ms, wake_ms, reset_ms, crossings;
    uint32_t stamp;
    bool identified, fail_bus, fail_probe, fail_add, fail_disable, fail_remove;
    unsigned fail_read_at, fail_write_at;
} fake;

static void reset_bus(void)
{
    assert(!fake.attached && !fake.enabled);
    memset(&fake, 0, sizeof(fake));
    fake.ids[HIGH] = fake.after_reset_id = ID;
    fake.ctrl1_readback = 0x40;
    memcpy(fake.burst, sample_bytes, sizeof(sample_bytes));
}

void vTaskDelay(TickType_t ticks) { fake.elapsed_ms += ticks; }
i2c_master_bus_handle_t bsp_i2c_bus(void) { return &bus_token; }

esp_err_t bsp_i2c_init(void)
{
    ++fake.starts;
    fake.probes = 0;
    return fake.fail_bus ? ESP_FAIL : ESP_OK;
}

esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus, uint16_t address, int timeout_ms)
{
    assert(bus == &bus_token && fake.starts && !fake.attached);
    assert(fake.elapsed_ms >= 20 && timeout_ms == 5);
    assert(fake.probes < 2 && address == (fake.probes ? LOW : HIGH));
    ++fake.probes;
    if (fake.fail_probe) return ESP_ERR_TIMEOUT;
    return fake.ids[address] ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus,
                                    const i2c_device_config_t *cfg,
                                    i2c_master_dev_handle_t *device)
{
    assert(bus == &bus_token && !fake.attached && fake.probes);
    assert(cfg->dev_addr_length == I2C_ADDR_BIT_LEN_7 && cfg->scl_speed_hz == 100000);
    assert(cfg->device_address == (fake.probes == 1 ? HIGH : LOW));
    assert(fake.ids[cfg->device_address]);
    if (fake.fail_add) return ESP_ERR_NO_MEM;
    fake.attached = cfg->device_address;
    fake.identified = false;
    fake.wake_ms = 0; // A powered-down chip still answers WHO_AM_I.
    fake.reset_ms = 0;
    *device = &fake.attached;
    return ESP_OK;
}

esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device)
{
    assert(device == &fake.attached && fake.attached && !fake.enabled);
    ++fake.removes;
    if (fake.fail_remove) return ESP_FAIL;
    fake.attached = 0;
    return ESP_OK;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t device, const uint8_t *data,
                              size_t length, int timeout_ms)
{
    // Require a successful identification on this handle, including after reset.
    assert(device == &fake.attached && fake.attached && fake.identified);
    assert(length == 2 && timeout_ms == 5);
    assert(fake.nwrites < sizeof(fake.writes) / sizeof(fake.writes[0]));
    memcpy(fake.writes[fake.nwrites++], data, length);
    if (data[0] == 2) {
        assert(data[1] == 0x40);
        if (!fake.reset_ms) fake.wake_ms = fake.elapsed_ms;
    } else if (data[0] == 0x60) {
        assert(data[1] == 0xb0);
        assert(fake.wake_ms && fake.elapsed_ms >= fake.wake_ms + 20);
        fake.identified = false;
        fake.reset_ms = fake.elapsed_ms;
        fake.polls = 0;
    } else if (data[0] == 8) {
        if (fake.fail_disable && fake.enabled && !data[1]) return ESP_ERR_TIMEOUT;
        fake.enabled = data[1];
    }
    // A failed transaction can still have enabled the sensors.
    return fake.nwrites == fake.fail_write_at ? ESP_FAIL : ESP_OK;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device,
                                      const uint8_t *reg, size_t reg_len,
                                      uint8_t *out, size_t len, int timeout_ms)
{
    assert(device == &fake.attached && fake.attached && reg_len == 1 && timeout_ms == 5);
    if (++fake.reads == fake.fail_read_at) return ESP_ERR_TIMEOUT;
    switch (*reg) {
    case 0x00: // WHO_AM_I
        assert(len == 1 && (!fake.reset_ms || fake.polls > fake.busy_polls));
        *out = fake.reset_ms ? fake.after_reset_id : fake.ids[fake.attached];
        fake.identified = *out == ID;
        break;
    case 0x02: // CTRL1, immediately after the post-reset write.
        assert(len == 1 && fake.reset_ms && fake.identified && !fake.enabled);
        assert(fake.writes[fake.nwrites - 1][0] == 2);
        *out = fake.ctrl1_readback;
        break;
    case 0x4d: // RESET_RESULT
        assert(len == 1 && fake.reset_ms && fake.polls < 50);
        assert(fake.elapsed_ms >= fake.reset_ms + 20 + 10 * fake.polls);
        *out = ++fake.polls > fake.busy_polls ? 0x80 : 0;
        break;
    case 0x30: // TIMESTAMP_L
        assert(fake.enabled && len == 3);
        for (unsigned i = 0; i < len; ++i) out[i] = (uint8_t)(fake.stamp >> (8 * i));
        break;
    case 0x35: // ACCEL_X_L, then Y, Z and optionally the gyro
        assert(fake.enabled && len == (fake.enabled == 3 ? 12 : 6));
        memcpy(out, fake.burst, len);
        if (fake.crossings) {
            --fake.crossings;
            ++fake.stamp;
            out[0] ^= 1; // Distinguish a torn burst from the subsequent retry.
        }
        break;
    default:
        assert(0 && "unexpected QMI8658A register");
    }
    return ESP_OK;
}

static void expect_read_error(esp_err_t error, unsigned transactions)
{
    bsp_motion_sample_t sample, original;
    memset(&sample, 0x5a, sizeof(sample));
    memcpy(&original, &sample, sizeof(sample));
    unsigned before = fake.reads;
    assert(bsp_motion_read(&sample) == error);
    assert(fake.reads == before + transactions);
    assert(memcmp(&sample, &original, sizeof(sample)) == 0);
}

static void test_probe(void)
{
    reset_bus();
    expect_read_error(ESP_ERR_INVALID_STATE, 0);
    assert(bsp_motion_deinit() == ESP_OK);
    assert(bsp_motion_init((bsp_motion_mode_t)99) == ESP_ERR_INVALID_ARG && !fake.starts);
    fake.ids[HIGH] = 0; // Standard, neither address responds.
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_ERR_NOT_FOUND);
    assert(fake.probes == 2 && !fake.reads && !fake.nwrites && !fake.attached);

    fake.ids[HIGH] = 0x12; // An ACK alone never authorizes a write.
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_ERR_NOT_FOUND);
    assert(fake.probes == 2 && fake.removes == 1 && !fake.nwrites);
    fake.ids[LOW] = ID;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_OK);
    assert(fake.attached == LOW && fake.removes == 2);
    assert(bsp_motion_deinit() == ESP_OK);

    reset_bus();
    fake.fail_bus = true;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_FAIL && !fake.probes);
    fake.fail_bus = false;
    fake.fail_probe = true;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_ERR_TIMEOUT && fake.probes == 1);
    fake.fail_probe = false;
    fake.fail_add = true;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_ERR_NO_MEM && !fake.attached);
    fake.fail_add = false;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_OK);
    assert(bsp_motion_deinit() == ESP_OK);
}

static void test_setup_failures(void)
{
    // Initial ID, reset status, second ID, CTRL1. Transport errors stop the probe.
    static const uint8_t writes_before_read[] = {0, 2, 2, 4};
    for (unsigned i = 0; i < sizeof(writes_before_read); ++i) {
        reset_bus();
        fake.fail_read_at = i + 1;
        assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_ERR_TIMEOUT);
        assert(fake.reads == i + 1 && fake.nwrites == writes_before_read[i]);
        assert(fake.probes == 1 && fake.removes == 1 && !fake.attached);
        expect_read_error(ESP_ERR_INVALID_STATE, 0);
    }

    reset_bus();
    fake.ctrl1_readback = 0x41;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_ERR_INVALID_STATE);
    assert(fake.reads == 4 && fake.nwrites == 4 && !fake.enabled);
    assert(fake.probes == 1 && fake.removes == 1 && !fake.attached);
    expect_read_error(ESP_ERR_INVALID_STATE, 0);
    fake.ctrl1_readback = 0x40;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_OK);
    assert(bsp_motion_deinit() == ESP_OK);

    reset_bus();
    fake.after_reset_id = 0x12;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_ERR_NOT_FOUND);
    assert(fake.nwrites == 2 && !fake.attached);

    reset_bus();
    fake.busy_polls = 50;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_ERR_TIMEOUT);
    assert(fake.polls == 50 && fake.nwrites == 2 && !fake.attached);
    fake.busy_polls = 49;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_OK && fake.polls == 50);
    assert(bsp_motion_deinit() == ESP_OK);

    for (unsigned i = 1; i <= SIX_AXIS_WRITES; ++i) {
        reset_bus();
        fake.fail_write_at = i;
        assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_FAIL);
        assert(!fake.attached && fake.removes == 1);
        expect_read_error(ESP_ERR_INVALID_STATE, 0);
        assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_OK);
        assert(bsp_motion_deinit() == ESP_OK);
    }
}

static void test_modes_and_frames(void)
{
    reset_bus();
    fake.ids[LOW] = ID;
    assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_OK);
    assert(fake.attached == HIGH && fake.probes == 1 && fake.elapsed_ms >= 310);
    assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_OK);
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_ERR_INVALID_STATE);
    assert(fake.starts == 1 && fake.reads == 4 && fake.nwrites == SIX_AXIS_WRITES);
    assert(memcmp(fake.writes, six_axis_setup, sizeof(six_axis_setup)) == 0);
    assert(bsp_motion_read(NULL) == ESP_ERR_INVALID_ARG);

    bsp_motion_sample_t sample;
    assert(bsp_motion_read(&sample) == ESP_OK && sample.timestamp == 0);
    assert(sample.accel[0] == BSP_MOTION_COUNTS_PER_G);
    assert(sample.accel[1] == -BSP_MOTION_COUNTS_PER_G && sample.accel[2] == INT16_MAX);
    assert(sample.gyro[0] == -1 && sample.gyro[1] == INT16_MIN);
    assert(sample.gyro[2] == BSP_MOTION_COUNTS_PER_DPS);
    expect_read_error(ESP_ERR_NOT_FINISHED, 1); // Duplicate skips the burst.

    fake.stamp = 0x123456;
    fake.crossings = 2;
    expect_read_error(ESP_ERR_NOT_FINISHED, 6);
    fake.crossings = 1;
    assert(bsp_motion_read(&sample) == ESP_OK && sample.timestamp == 0x123459);
    assert(sample.accel[0] == BSP_MOTION_COUNTS_PER_G); // Discard the first burst.
    fake.stamp = 0xffffff;
    assert(bsp_motion_read(&sample) == ESP_OK && sample.timestamp == fake.stamp);
    fake.stamp = 0;
    assert(bsp_motion_read(&sample) == ESP_OK && sample.timestamp == 0);

    // A transport error at any of the three reads must leave the same frame usable.
    for (unsigned i = 1; i <= 3; ++i) {
        ++fake.stamp;
        fake.fail_read_at = fake.reads + i;
        expect_read_error(ESP_ERR_TIMEOUT, i);
        assert(bsp_motion_read(&sample) == ESP_OK && sample.timestamp == fake.stamp);
    }
    assert(bsp_motion_deinit() == ESP_OK);
    expect_read_error(ESP_ERR_INVALID_STATE, 0);
    assert(bsp_motion_deinit() == ESP_OK && fake.removes == 1);

    // Switch modes. The first frame can have the same stamp as the last session.
    unsigned previous_writes = fake.nwrites, started = fake.elapsed_ms;
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_OK);
    assert(fake.elapsed_ms >= started + 100);
    assert((fake.nwrites - previous_writes) * 2 == sizeof(accel_setup));
    assert(memcmp(fake.writes + previous_writes, accel_setup, sizeof(accel_setup)) == 0);
    assert(bsp_motion_read(&sample) == ESP_OK && sample.timestamp == fake.stamp);
    assert(sample.accel[1] == -BSP_MOTION_COUNTS_PER_G);
    assert(!sample.gyro[0] && !sample.gyro[1] && !sample.gyro[2]);
    assert(bsp_motion_deinit() == ESP_OK);
}

static void test_invalid_frames(void)
{
    static const uint8_t invalid_accel[][6] = {
        {0}, {255, 255, 255, 255, 255, 255},
        {0, 128, 0, 128, 0, 128}, {255, 127, 0, 128, 255, 127},
    };
    static const uint8_t starting_gyro[] = {0, 128, 0, 128, 0, 128};
    reset_bus();
    assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_OK);
    for (unsigned i = 0; i < sizeof(invalid_accel) / sizeof(invalid_accel[0]); ++i) {
        ++fake.stamp;
        memcpy(fake.burst, invalid_accel[i], 6);
        expect_read_error(ESP_ERR_NOT_FINISHED, 3);
        memcpy(fake.burst, sample_bytes, 6);
        expect_read_error(ESP_ERR_NOT_FINISHED, 1); // Invalid frame already consumed.
    }
    ++fake.stamp;
    memcpy(fake.burst + 6, starting_gyro, 6);
    expect_read_error(ESP_ERR_NOT_FINISHED, 3);
    assert(bsp_motion_deinit() == ESP_OK);
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_OK);
    bsp_motion_sample_t sample;
    assert(bsp_motion_read(&sample) == ESP_OK); // A stuck gyro cannot block accel.
    ++fake.stamp;
    memset(fake.burst, 0, 6);
    expect_read_error(ESP_ERR_NOT_FINISHED, 3);
    assert(bsp_motion_deinit() == ESP_OK);
}

static void expect_cleanup_pending(void)
{
    assert(fake.attached);
    expect_read_error(ESP_ERR_INVALID_STATE, 0);
    assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_ERR_INVALID_STATE);
    assert(fake.starts == 1);
}

static void test_cleanup_retries(void)
{
    reset_bus();
    fake.ids[HIGH] = 0x12;
    fake.fail_remove = true;
    assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_FAIL);
    assert(fake.probes == 1 && !fake.nwrites);
    expect_cleanup_pending();
    fake.fail_remove = false;
    assert(bsp_motion_deinit() == ESP_OK && !fake.nwrites);

    reset_bus();
    fake.ctrl1_readback = 0; // Auto-increment lost. Removal must be retried.
    fake.fail_remove = true;
    assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_FAIL);
    assert(fake.nwrites == 4 && !fake.enabled && fake.removes == 1);
    expect_cleanup_pending();
    fake.fail_remove = false;
    assert(bsp_motion_deinit() == ESP_OK && fake.nwrites == 4 && !fake.attached);

    reset_bus();
    fake.fail_write_at = SIX_AXIS_WRITES; // Enable took effect, rollback also fails.
    fake.fail_disable = true;
    assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_ERR_TIMEOUT);
    assert(fake.enabled == 3 && !fake.removes);
    expect_cleanup_pending();
    fake.fail_disable = false;
    assert(bsp_motion_deinit() == ESP_OK);

    reset_bus();
    assert(bsp_motion_init(BSP_MOTION_ACCEL_GYRO) == ESP_OK);
    fake.fail_disable = true;
    assert(bsp_motion_deinit() == ESP_ERR_TIMEOUT && !fake.removes);
    expect_cleanup_pending();
    fake.fail_disable = false;
    fake.fail_remove = true;
    assert(bsp_motion_deinit() == ESP_FAIL && !fake.enabled);
    expect_cleanup_pending();
    fake.fail_remove = false;
    unsigned writes = fake.nwrites;
    assert(bsp_motion_deinit() == ESP_OK && fake.nwrites == writes);
    assert(bsp_motion_init(BSP_MOTION_ACCEL) == ESP_OK);
    assert(bsp_motion_deinit() == ESP_OK && !fake.attached);
}

int main(void)
{
    test_probe();
    test_setup_failures();
    test_modes_and_frames();
    test_invalid_frames();
    test_cleanup_retries();
    puts("QMI8658A motion: probe, setup, sample freshness, faults and cleanup PASS");
    return 0;
}
