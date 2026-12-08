// Minimal drawing into one horizontal strip of the screen.
// Every primitive is clipped to the strip and to the current clip rectangle,
// so a full screen is drawn by calling the same drawing code for each strip.
#pragma once
#include <stdint.h>

#define RGB565(r, g, b)                                                        \
  ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

#define FONT_W 6
#define FONT_H 10

void gfx_begin(uint16_t *buf, int y0, int h);
// Clip rectangle in screen coordinates (inclusive x0,y0; exclusive x1,y1)
void gfx_clip(int x0, int y0, int x1, int y1);
void gfx_noclip(void);

void gfx_fill(int x, int y, int w, int h, uint16_t c);
void gfx_hline(int x, int y, int w, uint16_t c);
void gfx_vline(int x, int y, int h, uint16_t c);
void gfx_pixel(int x, int y, uint16_t c);
void gfx_rect(int x, int y, int w, int h, uint16_t c);
// Text with transparent background; returns the x after the last glyph.
int gfx_text(int x, int y, const char *s, uint16_t c);
int gfx_text_width(const char *s);
// Text centred in a box
void gfx_text_center(int x, int y, int w, int h, const char *s, uint16_t c);
