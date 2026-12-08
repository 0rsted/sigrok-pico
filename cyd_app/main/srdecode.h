// Decoder for the sigrok-pico sample stream (device -> host).
//
// Mirrors the libsigrok raspberrypi-pico driver (process_D4 / process_slice):
//
// D4 mode (1-4 digital channels, no analog):
//   0x80-0xFF  bits 6:4 = repeat the previous value 0-7 times, then
//              bits 3:0 = one new sample
//   0x30-0x7F  repeat the previous value (b - 47) * 8 times (accumulated
//              until the next sample byte or the end of the stream)
//
// General mode (5+ digital channels and/or analog):
//   a slice is ceil(digital/7) bytes of 7 digital bits each, then one byte
//   per enabled analog channel (7-bit value), every byte with bit 7 set.
//   Without analog, between slices:
//   0x30-0x4F  repeat the previous slice (b - 47) times        (1..32)
//   0x50-0x7F  repeat the previous slice (b - 78) * 32 times   (64..1568)
//
// End of stream: '$' <decimal byte count> '+'.  '!' means the device
// aborted (buffer overflow); it is followed by "$0+".
//
// Pure C, no ESP-IDF dependencies, so it can be tested on a PC.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SRDEC_MAX_ANALOG 3

typedef enum {
  SRDEC_DATA = 0, // receiving samples
  SRDEC_COUNT,    // receiving the final byte count
  SRDEC_DONE,     // stream ended normally
  SRDEC_ABORT,    // device sent '!' or an invalid byte was seen
} srdec_state_t;

// Called for every decoded sample value with a repeat count >= 1.
// dval: digital channels, bit 0 = first channel (D2).
// avals: one 7-bit raw value per enabled analog channel (ascending order).
typedef void (*srdec_emit_fn)(void *ctx, uint32_t dval, const uint8_t *avals,
                              uint32_t count);

typedef struct {
  // configuration
  uint8_t d_count;     // enabled digital channels (contiguous from D2)
  uint8_t a_count;     // enabled analog channels
  uint8_t d_bytes;     // digital bytes per slice
  uint8_t slice_bytes; // total bytes per slice
  bool d4;             // D4 RLE mode
  srdec_emit_fn emit;
  void *ctx;
  // state
  srdec_state_t state;
  uint8_t slice[8];
  uint8_t slice_pos;
  uint32_t last_d;
  uint8_t last_a[SRDEC_MAX_ANALOG];
  bool have_last;
  uint32_t d4_rle;     // pending D4 repeat count
  uint64_t samples;    // samples emitted
  uint32_t data_bytes; // data bytes received (compare with dev_bytecnt)
  uint32_t dev_bytecnt;
  bool got_bang;       // device reported an abort with '!'
  uint8_t bad_byte;    // first invalid byte, if state == SRDEC_ABORT
} srdec_t;

void srdec_init(srdec_t *d, uint8_t d_count, uint8_t a_count,
                srdec_emit_fn emit, void *ctx);

// Feed received bytes. Bytes after the end of the stream are ignored.
void srdec_feed(srdec_t *d, const uint8_t *buf, size_t n);
