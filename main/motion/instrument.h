#pragma once
#include "level.h"

#define SENSOR_MODE BSP_MOTION_ACCEL
#define IDENT "TILT LEVEL"
#define ACCENT BLUE

typedef level_t instrument_t;

void accept_sample(instrument_t *v, uint32_t ms, const int16_t a[3], const int16_t w[3]);
void action(instrument_t *v);
const char *instruction(const instrument_t *v);
