#ifndef HOST_LINK_H
#define HOST_LINK_H
#include <stdbool.h>

// Transport between the analyzer and its host.
//
// USB CDC is always available (PulseView / sigrok-cli on a computer).
// When built with HOST_UART_EN, UART0 on GP0 (TX) / GP1 (RX) is a second
// host port for a microcontroller host such as the CYD display app. Both
// hosts speak the same sigrok-pico serial protocol.
//
// Only one host is active at a time. A character from the other host is
// accepted, and makes that host active, only while the device is idle and
// the active host has been silent for HOST_SWITCH_QUIET_US. Otherwise it is
// discarded, so a second host can never disturb a running capture.

typedef enum { HOST_USB = 0, HOST_UART = 1 } host_id_t;

// Configure the UART host port (no-op without HOST_UART_EN).
void host_link_init(void);

// Poll both hosts for one received character; -1 if none is available.
// *switched is set when the active host changed with this character, so
// the caller can discard a partially received command.
int host_link_getc(bool idle, bool *switched);

// Send bytes to the active host.
void host_link_write(const char *buf, int length);

host_id_t host_link_active(void);

#endif /* HOST_LINK_H */
