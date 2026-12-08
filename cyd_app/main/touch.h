#pragma once
#include <stdbool.h>
#include <stdint.h>

// Mapping from XPT2046 raw readings to screen pixels, found by calibration.
// Screen x uses raw axis "u" (raw X, or raw Y when swap is set), screen y
// uses the other raw axis "v". u0/u1 are the raw values at screen x = 20 and
// x = 300; v0/v1 the raw values at screen y = 20 and y = 220.
typedef struct {
  uint8_t swap;
  int16_t u0, u1, v0, v1;
} touch_cal_t;

#define TOUCH_CAL_X0 20
#define TOUCH_CAL_X1 300
#define TOUCH_CAL_Y0 20
#define TOUCH_CAL_Y1 220

void touch_init(void);
// Raw 12-bit readings; returns true while pressed.
bool touch_read_raw(int *rx, int *ry);
// Calibrated screen coordinates; returns true while pressed.
bool touch_read(int *x, int *y);
void touch_set_cal(const touch_cal_t *cal);
