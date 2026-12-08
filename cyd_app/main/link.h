// Host side of the sigrok-pico serial protocol, over UART to the Pico.
// Runs in its own task; the UI sends requests and polls the status.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "settings.h"

typedef enum {
  LINK_IDLE = 0, // no request running
  LINK_BUSY,     // connecting or capturing
} link_state_t;

typedef enum {
  RES_NONE = 0,
  RES_OK,
  RES_NO_DEVICE, // no or invalid identify response
  RES_CMD_FAIL,  // a configuration command was not acknowledged
  RES_OVERFLOW,  // device aborted ('!'): rate x channels too high for the link
  RES_TIMEOUT,   // no end of stream
  RES_PROTOCOL,  // invalid byte in the stream
  RES_STOPPED,   // stopped by the user
} link_result_t;

typedef struct {
  link_state_t state;
  link_result_t result;   // of the last finished request
  bool connected;         // last identify succeeded
  int dev_digital;        // channels reported by the device
  int dev_analog;
  uint32_t a_scale_uv[NUM_ANALOG];
  uint32_t progress;      // samples received so far
  uint32_t total;         // samples requested
  uint32_t bytes_lost;    // device byte count minus received data bytes
  char msg[54];           // one-line status text
} link_status_t;

typedef struct {
  uint32_t rate;
  uint32_t samples;
  uint8_t dcount;
  uint8_t amask;
} link_capture_cfg_t;

void link_init(void);
void link_request_connect(void);
void link_request_capture(const link_capture_cfg_t *cfg);
void link_request_stop(void);
void link_get_status(link_status_t *out);
