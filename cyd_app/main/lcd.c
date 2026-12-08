#include "lcd.h"

#include <assert.h>

#include "board.h"
#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static esp_lcd_panel_io_handle_t io;
static uint16_t *strip[2];
static int cur;

static void cmd(uint8_t c, const uint8_t *data, size_t len) {
  ESP_ERROR_CHECK(esp_lcd_panel_io_tx_param(io, c, data, len));
}

typedef struct {
  uint8_t cmd;
  uint8_t len;
  uint8_t data[15];
} init_cmd_t;

#if CONFIG_CYD_LCD_ILI9341
// Power, VCOM and gamma settings commonly used for ILI9341 modules
static const init_cmd_t init_seq[] = {
    {0xEF, 3, {0x03, 0x80, 0x02}},
    {0xCF, 3, {0x00, 0xC1, 0x30}},
    {0xED, 4, {0x64, 0x03, 0x12, 0x81}},
    {0xE8, 3, {0x85, 0x00, 0x78}},
    {0xCB, 5, {0x39, 0x2C, 0x00, 0x34, 0x02}},
    {0xF7, 1, {0x20}},
    {0xEA, 2, {0x00, 0x00}},
    {0xC0, 1, {0x23}},       // power control 1
    {0xC1, 1, {0x10}},       // power control 2
    {0xC5, 2, {0x3E, 0x28}}, // VCOM control 1
    {0xC7, 1, {0x86}},       // VCOM control 2
    {0xB1, 2, {0x00, 0x18}}, // frame rate 79 Hz
    {0xB6, 3, {0x08, 0x82, 0x27}},
    {0xF2, 1, {0x00}}, // 3-gamma off
    {0x26, 1, {0x01}}, // gamma curve 1
    {0xE0, 15, {0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07,
                0x10, 0x03, 0x0E, 0x09, 0x00}},
    {0xE1, 15, {0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08,
                0x0F, 0x0C, 0x31, 0x36, 0x0F}},
};
#else
static const init_cmd_t init_seq[] = {
    {0xB2, 5, {0x0C, 0x0C, 0x00, 0x33, 0x33}}, // porch
    {0xB7, 1, {0x35}},                         // gate control
    {0xBB, 1, {0x19}},                         // VCOM
    {0xC0, 1, {0x2C}},
    {0xC2, 1, {0x01}},
    {0xC3, 1, {0x12}},
    {0xC4, 1, {0x20}},
    {0xC6, 1, {0x0F}}, // 60 Hz
    {0xD0, 2, {0xA4, 0xA1}},
};
#endif

void lcd_init(void) {
  gpio_config_t bl = {.pin_bit_mask = 1ULL << LCD_PIN_BL,
                      .mode = GPIO_MODE_OUTPUT};
  ESP_ERROR_CHECK(gpio_config(&bl));
  gpio_set_level(LCD_PIN_BL, 0);

  spi_bus_config_t bus = {
      .sclk_io_num = LCD_PIN_SCLK,
      .mosi_io_num = LCD_PIN_MOSI,
      .miso_io_num = -1,
      .quadwp_io_num = -1,
      .quadhd_io_num = -1,
      .max_transfer_sz = LCD_W * LCD_STRIP_H * 2 + 8,
  };
  ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

  esp_lcd_panel_io_spi_config_t io_cfg = {
      .dc_gpio_num = LCD_PIN_DC,
      .cs_gpio_num = LCD_PIN_CS,
      .pclk_hz = CONFIG_CYD_LCD_PCLK_MHZ * 1000 * 1000,
      .lcd_cmd_bits = 8,
      .lcd_param_bits = 8,
      .spi_mode = 0,
      .trans_queue_depth = 4,
  };
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST,
                                           &io_cfg, &io));

  cmd(0x01, NULL, 0); // software reset
  vTaskDelay(pdMS_TO_TICKS(150));
  for (size_t i = 0; i < sizeof(init_seq) / sizeof(init_seq[0]); i++)
    cmd(init_seq[i].cmd, init_seq[i].data, init_seq[i].len);

  uint8_t madctl = CONFIG_CYD_LCD_MADCTL;
  cmd(0x36, &madctl, 1);
  uint8_t colmod = 0x55; // 16 bit/pixel
  cmd(0x3A, &colmod, 1);
#if CONFIG_CYD_LCD_INVERT
  cmd(0x21, NULL, 0);
#else
  cmd(0x20, NULL, 0);
#endif
  cmd(0x11, NULL, 0); // sleep out
  vTaskDelay(pdMS_TO_TICKS(120));
  cmd(0x29, NULL, 0); // display on
  vTaskDelay(pdMS_TO_TICKS(20));

  for (int i = 0; i < 2; i++) {
    strip[i] = heap_caps_malloc(LCD_W * LCD_STRIP_H * sizeof(uint16_t),
                                MALLOC_CAP_DMA);
    assert(strip[i]);
  }
}

void lcd_backlight(int on) { gpio_set_level(LCD_PIN_BL, on ? 1 : 0); }

void lcd_draw_frame(lcd_render_fn fn, void *ctx) {
  for (int y0 = 0; y0 < LCD_H; y0 += LCD_STRIP_H) {
    int h = (LCD_H - y0 < LCD_STRIP_H) ? LCD_H - y0 : LCD_STRIP_H;
    uint16_t *b = strip[cur];
    cur ^= 1;
    // The buffer's previous transfer has finished: tx_param below (for the
    // strip queued last time) waits for all queued colour transfers.
    fn(b, y0, h, ctx);
    uint8_t ca[4] = {0, 0, (LCD_W - 1) >> 8, (LCD_W - 1) & 0xFF};
    uint8_t ra[4] = {y0 >> 8, y0 & 0xFF, (y0 + h - 1) >> 8,
                     (y0 + h - 1) & 0xFF};
    cmd(0x2A, ca, 4);
    cmd(0x2B, ra, 4);
    ESP_ERROR_CHECK(
        esp_lcd_panel_io_tx_color(io, 0x2C, b, LCD_W * h * sizeof(uint16_t)));
  }
}
