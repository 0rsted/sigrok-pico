// Storage for one capture.
// Digital samples are kept run-length encoded (value + end index), which is
// what the stream already is, so long captures of slow buses fit in RAM.
// Analog samples are one 7-bit byte per sample per enabled channel.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "settings.h"

typedef struct {
  uint32_t rate;
  uint32_t n_req;   // samples requested
  uint32_t n;       // samples stored
  uint8_t dcount;   // digital channels (bit 0 = D2)
  uint8_t acount;   // enabled analog channels
  uint8_t a_ch[NUM_ANALOG];          // analog channel number per stored lane
  uint32_t a_scale_uv[NUM_ANALOG];   // uV per step at the input (device)
  // digital runs
  uint32_t *run_val;
  uint32_t *run_end; // exclusive end sample index of each run
  uint32_t run_cnt, run_cap;
  // analog samples
  uint8_t *a[NUM_ANALOG];
  bool truncated;    // ran out of run storage before n_req samples
  bool valid;        // contains a usable capture
} capture_t;

extern capture_t g_cap;

// Allocate the sample pools once at start-up.
void capture_pools_init(void);
// Largest sample count the analog pool can hold for acount channels.
uint32_t capture_max_samples(int acount);
// Prepare g_cap for a new capture (clears the previous one).
void capture_begin(uint32_t rate, uint32_t n_req, uint8_t dcount,
                   uint8_t amask, const uint32_t *scale_uv);
// srdecode emit callback (ctx = &g_cap)
void capture_emit(void *ctx, uint32_t dval, const uint8_t *avals,
                  uint32_t count);
// Digital value at sample s (s < n). *hint speeds up sequential access.
uint32_t capture_digital_at(uint32_t s, uint32_t *hint);
// Index of the run containing sample s
uint32_t capture_run_index(uint32_t s);
// Analog value in volts at the input for stored lane i. The firmware's
// scale already includes any input divider (SIGROK_Ax_DIV_X100).
#define PIN_SCALE_UV 25700 // 3.3 V / 128 at the pin
float capture_volts(int lane, uint8_t raw);
