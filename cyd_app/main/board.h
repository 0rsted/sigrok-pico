// ESP32-2432S028R ("Cheap Yellow Display") pin map.
#pragma once
#include "driver/spi_master.h"

#define LCD_W 320
#define LCD_H 240

// ILI9341 (or ST7789 on some revisions) on HSPI
#define LCD_HOST SPI2_HOST
#define LCD_PIN_SCLK 14
#define LCD_PIN_MOSI 13
#define LCD_PIN_CS 15
#define LCD_PIN_DC 2
#define LCD_PIN_BL 21

// XPT2046 resistive touch controller on VSPI (its own pins)
#define TOUCH_HOST SPI3_HOST
#define TOUCH_PIN_SCLK 25
#define TOUCH_PIN_MOSI 32
#define TOUCH_PIN_MISO 39
#define TOUCH_PIN_CS 33

// RGB LED, active low
#define LED_PIN_R 4
#define LED_PIN_G 16
#define LED_PIN_B 17

// Pico link: CN1 connector (GND, IO22, IO27, 3.3V). Pins set in menuconfig.
#define PICO_UART_NUM UART_NUM_2
