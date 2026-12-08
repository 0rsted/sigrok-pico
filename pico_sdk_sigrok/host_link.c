#include "host_link.h"

#include "hardware/gpio.h"
#include "hardware/uart.h"
#include "pico/stdio_usb.h"
#include "pico/stdlib.h"
#include "tusb.h"

#ifndef HOST_SWITCH_QUIET_US
#define HOST_SWITCH_QUIET_US 1000000
#endif

static host_id_t active = HOST_USB;
static uint64_t last_active_rx_us = 0;

// The function stdio_usb_out_chars is part of the PICO sdk usb library.
// However the function is not externally visible from the library and rather
// than figure out the build dependencies to do that it is just copied here.
// This is much faster than a printf of the string, and even faster than the
// puts_raw supported by the PICO SDK stdio library, which doesn't allow the
// known length of the buffer to be specified. This function also avoids the
// inserting of CR/LF in certain modes. The tud_cdc_write_available function
// returns 256, and thus we have a 256B buffer to feed into but the CDC serial
// issues in groups of 64B.
static void usb_write(const char *buf, int length) {
  static uint64_t last_avail_time;
  // See https://github.com/pico-coder/sigrok-pico/pull/63/.
  // tud_ready does not rely on DTR so use it rather than tud_cdc_connected
  if (tud_ready()) {
    for (int i = 0; i < length;) {
      int n = length - i;
      int avail = (int)tud_cdc_write_available();
      if (n > avail)
        n = avail;
      if (n) {
        int n2 = (int)tud_cdc_write(buf + i, (uint32_t)n);
        tud_task();
        tud_cdc_write_flush();
        i += n2;
        last_avail_time = time_us_64();
      } else {
        tud_task();
        tud_cdc_write_flush();
        if (!tud_ready() ||
            (!tud_cdc_write_available() &&
             time_us_64() >
                 last_avail_time + PICO_STDIO_USB_STDOUT_TIMEOUT_US)) {
          break;
        }
      }
    }
  } else {
    // reset our timeout
    last_avail_time = 0;
  }
}

void host_link_init(void) {
#ifdef HOST_UART_EN
  uart_init(uart0, HOST_UART_BAUD);
  uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
  uart_set_fifo_enabled(uart0, true);
  gpio_set_function(0, GPIO_FUNC_UART);
  gpio_set_function(1, GPIO_FUNC_UART);
  // Hold RX idle-high when no UART host is attached, so a floating input
  // cannot produce characters that would be taken as commands.
  gpio_pull_up(1);
#endif
}

#ifdef HOST_UART_EN
// Return one error-free, non-NUL character from UART0, or -1.
// Characters with framing/parity/break/overrun errors are dropped: they are
// what an unpowered or disconnected UART host produces.
static int uart_poll(void) {
  while (uart_is_readable(uart0)) {
    uint32_t dr = uart_get_hw(uart0)->dr;
    if (dr & (UART_UARTDR_OE_BITS | UART_UARTDR_BE_BITS | UART_UARTDR_PE_BITS |
              UART_UARTDR_FE_BITS))
      continue;
    uint8_t c = (uint8_t)(dr & 0xFF);
    if (c == 0)
      continue;
    return c;
  }
  return -1;
}
#endif

static int accept(host_id_t src, int c, bool idle, bool *switched) {
  uint64_t now = time_us_64();
  if (src == active) {
    last_active_rx_us = now;
    return c;
  }
  if (idle && (now - last_active_rx_us) > HOST_SWITCH_QUIET_US) {
    active = src;
    last_active_rx_us = now;
    *switched = true;
    return c;
  }
  return -1; // the other host is busy with the device: discard
}

int host_link_getc(bool idle, bool *switched) {
  *switched = false;
  int c = getchar_timeout_us(0);
  if (c >= 0) {
    c = accept(HOST_USB, c, idle, switched);
    if (c >= 0)
      return c;
  }
#ifdef HOST_UART_EN
  c = uart_poll();
  if (c >= 0)
    return accept(HOST_UART, c, idle, switched);
#endif
  return -1;
}

void host_link_write(const char *buf, int length) {
#ifdef HOST_UART_EN
  if (active == HOST_UART) {
    uart_write_blocking(uart0, (const uint8_t *)buf, (size_t)length);
    return;
  }
#endif
  usb_write(buf, length);
}

host_id_t host_link_active(void) { return active; }
