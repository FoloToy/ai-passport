#pragma once
#include "shake.h"

#define SENSOR_MODE BSP_MOTION_ACCEL_GYRO
#define IDENT "SHAKE"
#define ACCENT SUN

typedef struct {
    shake_t detector;
    unsigned count;
    uint32_t hit_ms;
} instrument_t;

void accept_sample(instrument_t *v, uint32_t ms, const int16_t a[3], const int16_t w[3]);
void action(instrument_t *v);
const char *instruction(const instrument_t *v);
