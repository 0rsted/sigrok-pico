// CYD front end for the sigrok-pico logic analyzer.
// The Pico runs the sigrok-pico firmware with the UART host port enabled;
// this app is the host: it configures captures, receives the sample stream
// on UART2 and displays it.
#include "capture.h"
#include "lcd.h"
#include "link.h"
#include "settings.h"
#include "touch.h"
#include "ui.h"

void app_main(void) {
  settings_load();
  lcd_init();
  touch_init();
  link_init();          // allocates the UART receive buffer
  capture_pools_init(); // then the sample pools get what is left
  ui_start();
  ui_run();
}
