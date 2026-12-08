#include "gfx.h"

#include <string.h>

#include "board.h"
#include "font6x10.h"

static uint16_t *buf;
static int sy0, sy1;                 // strip rows [sy0, sy1)
static int cx0, cy0, cx1, cy1;       // clip rectangle
static int kx0, ky0, kx1, ky1;       // effective clip = strip & clip

static void update_clip(void) {
  kx0 = cx0 < 0 ? 0 : cx0;
  kx1 = cx1 > LCD_W ? LCD_W : cx1;
  ky0 = cy0 > sy0 ? cy0 : sy0;
  ky1 = cy1 < sy1 ? cy1 : sy1;
}

void gfx_begin(uint16_t *b, int y0, int h) {
  buf = b;
  sy0 = y0;
  sy1 = y0 + h;
  gfx_noclip();
}

void gfx_clip(int x0, int y0, int x1, int y1) {
  cx0 = x0;
  cy0 = y0;
  cx1 = x1;
  cy1 = y1;
  update_clip();
}

void gfx_noclip(void) { gfx_clip(0, 0, LCD_W, LCD_H); }

// Panel expects big-endian RGB565
static inline uint16_t swap(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

void gfx_fill(int x, int y, int w, int h, uint16_t c) {
  int x0 = x < kx0 ? kx0 : x;
  int x1 = x + w > kx1 ? kx1 : x + w;
  int y0 = y < ky0 ? ky0 : y;
  int y1 = y + h > ky1 ? ky1 : y + h;
  if (x0 >= x1 || y0 >= y1)
    return;
  uint16_t s = swap(c);
  for (int yy = y0; yy < y1; yy++) {
    uint16_t *p = buf + (yy - sy0) * LCD_W + x0;
    for (int xx = x0; xx < x1; xx++)
      *p++ = s;
  }
}

void gfx_hline(int x, int y, int w, uint16_t c) { gfx_fill(x, y, w, 1, c); }
void gfx_vline(int x, int y, int h, uint16_t c) { gfx_fill(x, y, 1, h, c); }

void gfx_pixel(int x, int y, uint16_t c) {
  if (x < kx0 || x >= kx1 || y < ky0 || y >= ky1)
    return;
  buf[(y - sy0) * LCD_W + x] = swap(c);
}

void gfx_rect(int x, int y, int w, int h, uint16_t c) {
  gfx_hline(x, y, w, c);
  gfx_hline(x, y + h - 1, w, c);
  gfx_vline(x, y, h, c);
  gfx_vline(x + w - 1, y, h, c);
}

int gfx_text(int x, int y, const char *s, uint16_t c) {
  uint16_t sc = swap(c);
  // Skip quickly if the text row is outside the effective clip
  if (y >= ky1 || y + FONT_H <= ky0) {
    return x + gfx_text_width(s);
  }
  for (; *s; s++, x += FONT_W) {
    unsigned char ch = (unsigned char)*s;
    if (ch < 0x20 || ch > 0x7E)
      ch = '?';
    const uint8_t *g = font_glyphs[ch - 0x20];
    for (int r = 0; r < FONT_H; r++) {
      int yy = y + r;
      if (yy < ky0 || yy >= ky1 || !g[r])
        continue;
      uint16_t *row = buf + (yy - sy0) * LCD_W;
      for (int b = 0; b < FONT_W; b++) {
        int xx = x + b;
        if ((g[r] & (0x80 >> b)) && xx >= kx0 && xx < kx1)
          row[xx] = sc;
      }
    }
  }
  return x;
}

int gfx_text_width(const char *s) { return (int)strlen(s) * FONT_W; }

void gfx_text_center(int x, int y, int w, int h, const char *s, uint16_t c) {
  gfx_text(x + (w - gfx_text_width(s)) / 2, y + (h - FONT_H) / 2 + 1, s, c);
}
