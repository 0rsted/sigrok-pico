#include "touch.h"

#include <stdlib.h>

#include "board.h"
#include "esp_err.h"

static spi_device_handle_t dev;
static touch_cal_t cal = {0, 300, 3700, 300, 3700};

// Pressure threshold on z = z1 + 4095 - z2
#define Z_THRESHOLD 400

static int xfer(uint8_t cmd) {
  uint8_t tx[3] = {cmd, 0, 0};
  uint8_t rx[3] = {0};
  spi_transaction_t t = {.length = 24, .tx_buffer = tx, .rx_buffer = rx};
  ESP_ERROR_CHECK(spi_device_polling_transmit(dev, &t));
  return ((rx[1] << 8) | rx[2]) >> 3; // 12-bit result
}

void touch_init(void) {
  spi_bus_config_t bus = {
      .sclk_io_num = TOUCH_PIN_SCLK,
      .mosi_io_num = TOUCH_PIN_MOSI,
      .miso_io_num = TOUCH_PIN_MISO,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
      .max_transfer_sz = 16,
  };
  ESP_ERROR_CHECK(spi_bus_initialize(TOUCH_HOST, &bus, SPI_DMA_DISABLED));
  spi_device_interface_config_t cfg = {
      .clock_speed_hz = 1000000,
      .mode = 0,
      .spics_io_num = TOUCH_PIN_CS,
      .queue_size = 1,
  };
  ESP_ERROR_CHECK(spi_bus_add_device(TOUCH_HOST, &cfg, &dev));
  xfer(0x80); // power down between conversions, PENIRQ enabled
}

static int cmp_int(const void *a, const void *b) {
  return *(const int *)a - *(const int *)b;
}

// Median-of-5 average of the middle three readings
static int read_axis(uint8_t cmd) {
  int v[5];
  for (int i = 0; i < 5; i++)
    v[i] = xfer(cmd);
  qsort(v, 5, sizeof(int), cmp_int);
  return (v[1] + v[2] + v[3]) / 3;
}

bool touch_read_raw(int *rx, int *ry) {
  int z1 = xfer(0xB0);
  int z2 = xfer(0xC0);
  int z = z1 + 4095 - z2;
  if (z < Z_THRESHOLD)
    return false;
  int x = read_axis(0xD0);
  int y = read_axis(0x90);
  // Check the touch was held during the whole reading
  z1 = xfer(0xB0);
  z2 = xfer(0xC0);
  xfer(0x80);
  if (z1 + 4095 - z2 < Z_THRESHOLD)
    return false;
  *rx = x;
  *ry = y;
  return true;
}

void touch_set_cal(const touch_cal_t *c) { cal = *c; }

static int map(int raw, int r0, int r1, int s0, int s1) {
  if (r1 == r0)
    return s0;
  return s0 + (raw - r0) * (s1 - s0) / (r1 - r0);
}

bool touch_read(int *x, int *y) {
  int rx, ry;
  if (!touch_read_raw(&rx, &ry))
    return false;
  int u = cal.swap ? ry : rx;
  int v = cal.swap ? rx : ry;
  int sx = map(u, cal.u0, cal.u1, TOUCH_CAL_X0, TOUCH_CAL_X1);
  int sy = map(v, cal.v0, cal.v1, TOUCH_CAL_Y0, TOUCH_CAL_Y1);
  *x = sx < 0 ? 0 : (sx >= LCD_W ? LCD_W - 1 : sx);
  *y = sy < 0 ? 0 : (sy >= LCD_H ? LCD_H - 1 : sy);
  return true;
}
