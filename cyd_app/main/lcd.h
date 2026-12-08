#pragma once
#include <stdint.h>

// Strip height used for rendering. Two DMA buffers of LCD_W * LCD_STRIP_H.
#define LCD_STRIP_H 20

void lcd_init(void);
void lcd_backlight(int on);

// Called for each horizontal strip [y0, y0 + h). Fill buf (LCD_W * h pixels,
// byte-swapped RGB565 as written by gfx.c).
typedef void (*lcd_render_fn)(uint16_t *buf, int y0, int h, void *ctx);

// Render and send the whole screen, strip by strip. Rendering of the next
// strip overlaps with the DMA transfer of the previous one.
void lcd_draw_frame(lcd_render_fn fn, void *ctx);
