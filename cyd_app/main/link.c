#include "link.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "capture.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "srdecode.h"

static const char *TAG = "link";

#define UART_RX_BUF (32 * 1024)

typedef enum { REQ_CONNECT, REQ_CAPTURE } req_type_t;
typedef struct {
  req_type_t type;
  link_capture_cfg_t cfg;
} req_t;

static QueueHandle_t queue;
static SemaphoreHandle_t mtx;
static link_status_t st;
static volatile bool stop_req;
static srdec_t dec;

static void lock(void) { xSemaphoreTake(mtx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(mtx); }

static void set_msg(const char *fmt, ...) {
  lock();
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(st.msg, sizeof(st.msg), fmt, ap);
  va_end(ap);
  unlock();
}

static void finish(link_result_t res) {
  lock();
  st.result = res;
  st.state = LINK_IDLE;
  unlock();
}

// ---- UART helpers ----

static void wr(const char *s) {
  uart_write_bytes(PICO_UART_NUM, s, strlen(s));
}

static int rd(uint8_t *b, size_t n, int ms) {
  int r = uart_read_bytes(PICO_UART_NUM, b, n, pdMS_TO_TICKS(ms));
  return r < 0 ? 0 : r;
}

static void flush_in(void) { uart_flush_input(PICO_UART_NUM); }

// Response of unknown length: wait for the first byte, then read until the
// line is quiet for 10 ms (like libsigrok's send_serial_w_resp).
static int read_resp(char *buf, int max, int first_ms) {
  int n = rd((uint8_t *)buf, 1, first_ms);
  if (n <= 0) {
    buf[0] = 0;
    return 0;
  }
  while (n < max - 1) {
    int r = rd((uint8_t *)buf + n, 1, 10);
    if (r <= 0)
      break;
    n += r;
  }
  buf[n] = 0;
  return n;
}

// Command acknowledged by a single '*'
static bool cmd_ack(const char *c) {
  flush_in();
  wr(c);
  uint8_t b = 0;
  return rd(&b, 1, 300) == 1 && b == '*';
}

// ---- protocol ----

static bool identify_once(void) {
  wr("*"); // reset: ends anything left from an earlier session
  vTaskDelay(pdMS_TO_TICKS(20));
  flush_in();
  wr("i\n");
  char buf[40];
  int n = read_resp(buf, sizeof(buf), 300);
  int a, asz, d, ver;
  if (n < 15 || sscanf(buf, "SRPICO,A%2d%1dD%2d,%2d", &a, &asz, &d, &ver) != 4)
    return false;
  if (asz != 1 || a < 0 || a > NUM_ANALOG || d < 1 || d > 32) {
    ESP_LOGW(TAG, "unsupported device: %s", buf);
    return false;
  }
  uint32_t scale[NUM_ANALOG] = {0};
  for (int i = 0; i < a; i++) {
    char c[16];
    snprintf(c, sizeof(c), "a%d\n", i);
    flush_in();
    wr(c);
    // reply: "<scale uV>x<offset uV>"
    if (read_resp(buf, sizeof(buf), 300) < 3)
      return false;
    scale[i] = (uint32_t)strtoul(buf, NULL, 10);
  }
  lock();
  st.connected = true;
  st.dev_analog = a;
  st.dev_digital = d;
  memcpy(st.a_scale_uv, scale, sizeof(scale));
  unlock();
  ESP_LOGI(TAG, "device %s", buf);
  return true;
}

static bool identify(void) {
  // The Pico ignores this port for 1 s after the other host (USB) was used,
  // so retry for a little longer than that.
  for (int i = 0; i < 3; i++) {
    if (identify_once())
      return true;
    vTaskDelay(pdMS_TO_TICKS(600));
  }
  lock();
  st.connected = false;
  unlock();
  return false;
}

static void do_connect(void) {
  set_msg("Connecting to Pico...");
  if (identify()) {
    set_msg("Pico ready: %d digital, %d analog", st.dev_digital, st.dev_analog);
    finish(RES_OK);
  } else {
    set_msg("No Pico: check wiring, power, firmware");
    finish(RES_NO_DEVICE);
  }
}

static void do_capture(const link_capture_cfg_t *cfg) {
  char c[24], buf[40];
  stop_req = false;
  set_msg("Connecting to Pico...");
  if (!identify()) {
    set_msg("No Pico: check wiring, power, firmware");
    finish(RES_NO_DEVICE);
    return;
  }
  int dev_d = st.dev_digital, dev_a = st.dev_analog;
  uint8_t dcount = cfg->dcount > dev_d ? (uint8_t)dev_d : cfg->dcount;
  uint8_t amask = cfg->amask & (uint8_t)((1u << dev_a) - 1);

  for (int i = 0; i < dev_d; i++) {
    snprintf(c, sizeof(c), "D%d%d\n", i < dcount ? 1 : 0, i);
    if (!cmd_ack(c))
      goto cmd_fail;
  }
  for (int i = 0; i < dev_a; i++) {
    snprintf(c, sizeof(c), "A%d%d\n", (amask >> i) & 1, i);
    if (!cmd_ack(c))
      goto cmd_fail;
  }

  capture_begin(cfg->rate, cfg->samples, dcount, amask, st.a_scale_uv);
  snprintf(c, sizeof(c), "L%lu\n", (unsigned long)g_cap.n_req);
  if (!cmd_ack(c))
    goto cmd_fail;
  // The sample rate reply may carry extra text after the '*'
  snprintf(c, sizeof(c), "R%lu\n", (unsigned long)cfg->rate);
  flush_in();
  wr(c);
  if (read_resp(buf, sizeof(buf), 300) < 1 || buf[0] != '*')
    goto cmd_fail;

  srdec_init(&dec, dcount, g_cap.acount, capture_emit, &g_cap);
  lock();
  st.progress = 0;
  st.total = g_cap.n_req;
  st.bytes_lost = 0;
  unlock();
  set_msg("Capturing...");

  flush_in();
  wr("F\n");
  int64_t now = esp_timer_get_time();
  int64_t deadline =
      now + (int64_t)g_cap.n_req * 2000000LL / cfg->rate + 10000000LL;
  bool plus_sent = false, timed_out = false;
  static uint8_t rx[512];
  while (dec.state == SRDEC_DATA || dec.state == SRDEC_COUNT) {
    int n = rd(rx, sizeof(rx), 20);
    if (n > 0)
      srdec_feed(&dec, rx, (size_t)n);
    lock();
    st.progress = g_cap.n;
    unlock();
    now = esp_timer_get_time();
    if (stop_req && !plus_sent) {
      wr("+"); // the device ends the capture and sends its byte count
      plus_sent = true;
      deadline = now + 3000000;
    }
    if (now > deadline) {
      if (plus_sent)
        break;
      wr("+");
      plus_sent = true;
      timed_out = true;
      deadline = now + 3000000;
    }
  }

  g_cap.valid = g_cap.n > 0;
  link_result_t res;
  if (dec.state == SRDEC_DONE) {
    res = timed_out ? RES_TIMEOUT : (stop_req ? RES_STOPPED : RES_OK);
  } else if (dec.state == SRDEC_ABORT) {
    res = dec.got_bang ? RES_OVERFLOW : RES_PROTOCOL;
  } else {
    res = RES_TIMEOUT;
  }
  uint32_t lost = (dec.state == SRDEC_DONE && dec.dev_bytecnt > dec.data_bytes)
                      ? dec.dev_bytecnt - dec.data_bytes
                      : 0;
  lock();
  st.progress = g_cap.n;
  st.bytes_lost = lost;
  unlock();

  switch (res) {
  case RES_OK:
  case RES_STOPPED:
    if (lost)
      set_msg("%s %lu samples, %lu BYTES LOST", res == RES_OK ? "Done:" : "Stopped:",
              (unsigned long)g_cap.n, (unsigned long)lost);
    else if (g_cap.truncated)
      set_msg("Memory full after %lu samples", (unsigned long)g_cap.n);
    else
      set_msg("%s %lu samples", res == RES_OK ? "Done:" : "Stopped:",
              (unsigned long)g_cap.n);
    break;
  case RES_OVERFLOW:
    set_msg("Pico overflow: lower rate or samples");
    break;
  case RES_PROTOCOL:
    set_msg("Bad byte 0x%02X in stream", dec.bad_byte);
    break;
  default:
    set_msg("Timeout after %lu samples", (unsigned long)g_cap.n);
    break;
  }
  if (res != RES_OK && res != RES_STOPPED) {
    // Resynchronise: drain whatever is still arriving and reset the device
    vTaskDelay(pdMS_TO_TICKS(100));
    wr("*");
    vTaskDelay(pdMS_TO_TICKS(50));
    flush_in();
  }
  finish(res);
  return;

cmd_fail:
  set_msg("Pico rejected '%.*s'", (int)strcspn(c, "\n"), c);
  finish(RES_CMD_FAIL);
}

static void link_task(void *arg) {
  req_t r;
  for (;;) {
    if (xQueueReceive(queue, &r, portMAX_DELAY) != pdTRUE)
      continue;
    if (r.type == REQ_CONNECT)
      do_connect();
    else
      do_capture(&r.cfg);
  }
}

void link_init(void) {
  mtx = xSemaphoreCreateMutex();
  queue = xQueueCreate(2, sizeof(req_t));
  memset(&st, 0, sizeof(st));
  snprintf(st.msg, sizeof(st.msg), "Starting");

  uart_config_t cfg = {
      .baud_rate = CONFIG_CYD_PICO_BAUD,
      .data_bits = UART_DATA_8_BITS,
      .parity = UART_PARITY_DISABLE,
      .stop_bits = UART_STOP_BITS_1,
      .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
      .source_clk = UART_SCLK_DEFAULT,
  };
  ESP_ERROR_CHECK(uart_param_config(PICO_UART_NUM, &cfg));
  ESP_ERROR_CHECK(uart_set_pin(PICO_UART_NUM, CONFIG_CYD_PICO_TX_GPIO,
                               CONFIG_CYD_PICO_RX_GPIO, UART_PIN_NO_CHANGE,
                               UART_PIN_NO_CHANGE));
  ESP_ERROR_CHECK(
      uart_driver_install(PICO_UART_NUM, UART_RX_BUF, 0, 0, NULL, 0));
  // Idle-high RX when the Pico is unplugged
  gpio_pullup_en(CONFIG_CYD_PICO_RX_GPIO);
  // Service the 128-byte hardware FIFO early at 2+ Mbaud
  uart_set_rx_full_threshold(PICO_UART_NUM, 64);
  uart_set_rx_timeout(PICO_UART_NUM, 4);

  xTaskCreatePinnedToCore(link_task, "link", 4096, NULL, 10, NULL, 1);
}

static void request(const req_t *r) {
  lock();
  if (st.state == LINK_BUSY) {
    unlock();
    return;
  }
  st.state = LINK_BUSY;
  st.result = RES_NONE;
  unlock();
  xQueueSend(queue, r, 0);
}

void link_request_connect(void) {
  req_t r = {.type = REQ_CONNECT};
  request(&r);
}

void link_request_capture(const link_capture_cfg_t *cfg) {
  req_t r = {.type = REQ_CAPTURE, .cfg = *cfg};
  request(&r);
}

void link_request_stop(void) { stop_req = true; }

void link_get_status(link_status_t *out) {
  lock();
  *out = st;
  unlock();
}
