#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "touch.h"

#define NUM_DIGITAL 21 // D2..D22
#define NUM_ANALOG 3   // A0..A2

typedef struct {
  uint32_t version;
  uint32_t rate;           // samples per second
  uint32_t samples;        // samples per capture
  uint8_t dcount;          // digital channels D2..D(2+dcount-1)
  uint8_t amask;           // bit i = A(i) enabled
  uint8_t cal_valid;
  touch_cal_t cal;
} settings_t;

extern settings_t g_set;

void settings_load(void);
void settings_save(void);
