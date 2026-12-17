#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SENSOR_MODE BSP_MOTION_ACCEL_GYRO
#define IDENT "AXIS SCOPE"
#define ACCENT MINT

typedef struct {
    bool frozen;
    int mg[3], dps[3];
} instrument_t;

void accept_sample(instrument_t *v, uint32_t ms, const int16_t a[3], const int16_t w[3]);
void action(instrument_t *v);
const char *instruction(const instrument_t *v);
