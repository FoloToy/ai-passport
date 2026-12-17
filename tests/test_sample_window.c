#include "sample_window.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    // First start with no usable samples, then normal readings after one reset.
    sample_window_t w = {.last_live_ms = 1737, .allow_restart = true};
    assert(sample_step(&w, 2236, ESP_ERR_NOT_FINISHED) == WAIT_SAMPLE);
    assert(sample_step(&w, 2252, ESP_ERR_NOT_FINISHED) == RESTART_SENSOR);
    w = (sample_window_t){.last_live_ms = 2570};
    assert(sample_step(&w, 2571, ESP_OK) == WAIT_SAMPLE);
    assert(sample_step(&w, 2590, ESP_OK) == WAIT_SAMPLE);
    assert(sample_step(&w, 2610, ESP_OK) == PUBLISH_SAMPLE);
    assert(sample_step(&w, 3110, ESP_ERR_NOT_FINISHED) == SAMPLE_EXPIRED);

    // No restart loop, even with sparse valid samples. Do not hide I2C faults.
    w = (sample_window_t){0};
    for (unsigned t = 0; t < 500; t += 120)
        assert(sample_step(&w, t, ESP_OK) == WAIT_SAMPLE);
    assert(sample_step(&w, 500, ESP_ERR_NOT_FINISHED) == SAMPLE_EXPIRED);
    w = (sample_window_t){.allow_restart = true};
    assert(sample_step(&w, 500, ESP_ERR_TIMEOUT) == SAMPLE_EXPIRED);

    // A healthy start disarms startup recovery. Time differences survive wrap.
    w = (sample_window_t){.last_live_ms = UINT32_MAX - 20, .allow_restart = true};
    assert(sample_step(&w, UINT32_MAX - 10, ESP_OK) == WAIT_SAMPLE);
    assert(sample_step(&w, 10, ESP_OK) == WAIT_SAMPLE);
    assert(sample_step(&w, 30, ESP_OK) == PUBLISH_SAMPLE);
    assert(sample_step(&w, 140, ESP_OK) == WAIT_SAMPLE);
    assert(sample_step(&w, 160, ESP_OK) == WAIT_SAMPLE);
    assert(sample_step(&w, 180, ESP_OK) == PUBLISH_SAMPLE);
    assert(sample_step(&w, 680, ESP_ERR_NOT_FINISHED) == SAMPLE_EXPIRED);
    puts("Motion startup, bounded retry and stream loss: PASS");
    return 0;
}
