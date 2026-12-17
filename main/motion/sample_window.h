#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t last_good_ms;
    uint32_t last_live_ms;  // Initialized at the end of sensor setup.
    unsigned consecutive;
    bool allow_restart;
} sample_window_t;

typedef enum { WAIT_SAMPLE, PUBLISH_SAMPLE, RESTART_SENSOR, SAMPLE_EXPIRED } sample_step_t;

// Only three closely spaced fresh samples establish a stream. An occasional
// isolated sample must not postpone the deadline indefinitely.
static inline sample_step_t sample_step(sample_window_t *w, uint32_t now, esp_err_t err)
{
    if (err == ESP_OK) {
        if (now - w->last_good_ms > 100) w->consecutive = 0;
        w->last_good_ms = now;
        if (w->consecutive < 3) ++w->consecutive;
        if (w->consecutive == 3) {
            w->last_live_ms = now;
            w->allow_restart = false;
            return PUBLISH_SAMPLE;
        }
    }
    if (now - w->last_live_ms < 500) return WAIT_SAMPLE;
    if (w->allow_restart && (err == ESP_ERR_NOT_FINISHED || err == ESP_OK))
        return RESTART_SENSOR;
    return SAMPLE_EXPIRED;
}
