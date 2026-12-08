#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "capture.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gfx.h"
#include "lcd.h"
#include "link.h"
#include "sdkconfig.h"
#include "settings.h"
#include "touch.h"

// ---- layout ----
#define TOP_H 24
#define BTN_H 32
#define BTN_Y (LCD_H - BTN_H)
#define LABEL_W 34
#define TR_X LABEL_W
#define TR_W (LCD_W - LABEL_W)
#define TR_Y TOP_H
#define TR_H (BTN_Y - TOP_H)

// ---- colours ----
#define C_BG RGB565(0, 0, 0)
#define C_BAR RGB565(24, 32, 48)
#define C_TEXT RGB565(230, 230, 230)
#define C_DIM RGB565(110, 110, 110)
#define C_GRID RGB565(45, 45, 55)
#define C_DIG RGB565(80, 230, 100)
#define C_ANA RGB565(255, 210, 60)
#define C_5V RGB565(255, 140, 40)
#define C_CURA RGB565(255, 90, 255)
#define C_CURB RGB565(80, 220, 255)
#define C_BTN RGB565(40, 54, 76)
#define C_BTN_SEL RGB565(30, 100, 160)
#define C_RUN RGB565(20, 120, 45)
#define C_STOP RGB565(160, 30, 30)
#define C_ERR RGB565(255, 100, 100)

// ---- option lists ----
static const uint32_t RATES[] = {
    5000,    10000,   20000,   50000,    100000,   160000,   200000,
    250000,  400000,  500000,  1000000,  2000000,  4000000,  6000000,
    8000000, 12000000, 24000000, 30000000, 40000000, 60000000, 120000000};
#define N_RATES (sizeof(RATES) / sizeof(RATES[0]))
static const uint32_t COUNTS[] = {1000,  2000,  5000,   10000,
                                  20000, 50000, 100000, 200000};
#define N_COUNTS (sizeof(COUNTS) / sizeof(COUNTS[0]))

// ---- state ----
typedef enum { SCR_MAIN, SCR_RATE, SCR_LEN, SCR_CH } scr_t;
static scr_t scr = SCR_MAIN;
static bool dirty = true;
static link_status_t ls;
static bool capture_pending;
static char note[54]; // UI message shown instead of the link message

static double v_start; // sample at the left edge of the trace area
static double v_spp = 1; // samples per pixel
static int v_scroll;   // lane scroll in pixels
static int64_t cur[2] = {-1, -1};
static int cur_next;

typedef struct {
  uint8_t analog; // 0 = digital lane, 1 = analog lane
  uint8_t idx;    // digital bit / stored analog lane
  int y, h;       // relative to the top of the lane area
} lane_t;
static lane_t lanes[NUM_DIGITAL + NUM_ANALOG];
static int nlanes, lanes_h;

static uint32_t col_hi[TR_W], col_lo[TR_W];
static uint8_t a_min[NUM_ANALOG][TR_W], a_max[NUM_ANALOG][TR_W],
    a_last[NUM_ANALOG][TR_W];
static bool col_valid[TR_W];

// ---- helpers ----

static int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

static bool cap_ok(void) { return ls.state == LINK_IDLE && g_cap.valid; }

static int popcount8(uint8_t v) {
  int n = 0;
  for (; v; v &= v - 1)
    n++;
  return n;
}

static void fmt_si(uint32_t v, char *b, size_t n) {
  if (v >= 1000000 && v % 1000000 == 0)
    snprintf(b, n, "%luM", (unsigned long)(v / 1000000));
  else if (v >= 1000 && v % 1000 == 0)
    snprintf(b, n, "%luk", (unsigned long)(v / 1000));
  else
    snprintf(b, n, "%lu", (unsigned long)v);
}

static void fmt_time(double s, char *b, size_t n) {
  double a = fabs(s);
  if (a >= 1)
    snprintf(b, n, "%.3fs", s);
  else if (a >= 1e-3)
    snprintf(b, n, "%.3fms", s * 1e3);
  else if (a >= 1e-6)
    snprintf(b, n, "%.3fus", s * 1e6);
  else
    snprintf(b, n, "%.0fns", s * 1e9);
}

static void fmt_freq(double f, char *b, size_t n) {
  if (f >= 1e6)
    snprintf(b, n, "%.3fMHz", f / 1e6);
  else if (f >= 1e3)
    snprintf(b, n, "%.3fkHz", f / 1e3);
  else
    snprintf(b, n, "%.2fHz", f);
}

static bool rate_valid(uint32_t r, int dc, int ac) {
  if (ac) {
    // The firmware aborts when the ADC divisor of 48 MHz is 96 or less
    if (48000000u / (r * (uint32_t)ac) <= 96)
      return false;
    // Mixed captures need a common integer divisor of 24 MHz (libsigrok rule)
    if (dc && (24000000u % r))
      return false;
  }
  return true;
}

static void fix_settings(void) {
  int ac = popcount8(g_set.amask);
  if (!rate_valid(g_set.rate, g_set.dcount, ac)) {
    uint32_t best = RATES[0];
    for (size_t i = 0; i < N_RATES; i++)
      if (RATES[i] <= g_set.rate && rate_valid(RATES[i], g_set.dcount, ac))
        best = RATES[i];
    g_set.rate = best;
  }
  uint32_t max = capture_max_samples(ac);
  if (g_set.samples > max) {
    uint32_t best = COUNTS[0];
    for (size_t i = 0; i < N_COUNTS; i++)
      if (COUNTS[i] <= max)
        best = COUNTS[i];
    g_set.samples = best;
  }
}

static void leds(int r, int g, int b) {
  gpio_set_level(LED_PIN_R, !r);
  gpio_set_level(LED_PIN_G, !g);
  gpio_set_level(LED_PIN_B, !b);
}

// ---- buttons ----

typedef struct {
  int x, y, w, h;
  int id;
  char label[20];
  uint16_t bg;
  bool enabled;
} button_t;

#define MAX_BTN 32
static button_t btn[MAX_BTN];
static int nbtn;

static void add_btn(int x, int y, int w, int h, int id, const char *label,
                    uint16_t bg, bool enabled) {
  if (nbtn >= MAX_BTN)
    return;
  button_t *b = &btn[nbtn++];
  b->x = x;
  b->y = y;
  b->w = w;
  b->h = h;
  b->id = id;
  snprintf(b->label, sizeof(b->label), "%s", label);
  b->bg = bg;
  b->enabled = enabled;
}

static void draw_buttons(void) {
  for (int i = 0; i < nbtn; i++) {
    button_t *b = &btn[i];
    gfx_fill(b->x, b->y, b->w, b->h, b->bg);
    gfx_text_center(b->x, b->y, b->w, b->h, b->label,
                    b->enabled ? C_TEXT : C_DIM);
  }
}

static int hit_button(int x, int y) {
  for (int i = 0; i < nbtn; i++) {
    button_t *b = &btn[i];
    if (b->enabled && x >= b->x && x < b->x + b->w && y >= b->y &&
        y < b->y + b->h)
      return b->id;
  }
  return -1;
}

// Bottom bar with n equal buttons
static void bar_btn(int i, int n, int id, const char *label, uint16_t bg,
                    bool enabled) {
  int x0 = i * LCD_W / n, x1 = (i + 1) * LCD_W / n;
  add_btn(x0 + 1, BTN_Y + 2, x1 - x0 - 2, BTN_H - 3, id, label, bg, enabled);
}

enum {
  B_RUN = 1, B_RATE, B_LEN, B_CH, B_ZOUT, B_ZIN, B_FIT, B_BACK,
  B_DMINUS, B_DPLUS, B_AEN0, B_AEN1, B_AEN2, B_CAL, B_ITEM = 100
};

static void build_buttons(void) {
  nbtn = 0;
  bool busy = ls.state == LINK_BUSY;
  int ac = popcount8(g_set.amask);
  char s[16];
  switch (scr) {
  case SCR_MAIN:
    bar_btn(0, 7, B_RUN, busy ? "STOP" : "RUN", busy ? C_STOP : C_RUN, true);
    bar_btn(1, 7, B_RATE, "RATE", C_BTN, !busy);
    bar_btn(2, 7, B_LEN, "LEN", C_BTN, !busy);
    bar_btn(3, 7, B_CH, "CH", C_BTN, !busy);
    bar_btn(4, 7, B_ZOUT, "-", C_BTN, !busy && cap_ok());
    bar_btn(5, 7, B_ZIN, "+", C_BTN, !busy && cap_ok());
    bar_btn(6, 7, B_FIT, "FIT", C_BTN, !busy && cap_ok());
    break;
  case SCR_RATE:
    for (size_t i = 0; i < N_RATES; i++) {
      int col = (int)i % 4, row = (int)i / 4;
      fmt_si(RATES[i], s, sizeof(s));
      add_btn(4 + col * 79, TOP_H + 4 + row * 30, 75, 26, B_ITEM + (int)i, s,
              RATES[i] == g_set.rate ? C_BTN_SEL : C_BTN,
              rate_valid(RATES[i], g_set.dcount, ac));
    }
    bar_btn(0, 1, B_BACK, "BACK", C_BTN, true);
    break;
  case SCR_LEN: {
    uint32_t max = capture_max_samples(ac);
    for (size_t i = 0; i < N_COUNTS; i++) {
      int col = (int)i % 4, row = (int)i / 4;
      fmt_si(COUNTS[i], s, sizeof(s));
      add_btn(4 + col * 79, TOP_H + 40 + row * 44, 75, 38, B_ITEM + (int)i, s,
              COUNTS[i] == g_set.samples ? C_BTN_SEL : C_BTN,
              COUNTS[i] <= max);
    }
    bar_btn(0, 1, B_BACK, "BACK", C_BTN, true);
    break;
  }
  case SCR_CH:
    add_btn(150, TOP_H + 6, 40, 28, B_DMINUS, "-", C_BTN, g_set.dcount > 0);
    add_btn(270, TOP_H + 6, 40, 28, B_DPLUS, "+", C_BTN,
            g_set.dcount < NUM_DIGITAL);
    for (int i = 0; i < NUM_ANALOG; i++) {
      int y = TOP_H + 44 + i * 34;
      bool en = g_set.amask & (1 << i);
      add_btn(150, y, 70, 28, B_AEN0 + i, en ? "ON" : "OFF",
              en ? C_BTN_SEL : C_BTN, true);
    }
    add_btn(150, TOP_H + 148, 160, 28, B_CAL, "Calibrate touch", C_BTN, true);
    bar_btn(0, 1, B_BACK, "BACK", C_BTN, true);
    break;
  }
}

// ---- lanes and column summary ----

static void layout_lanes(void) {
  int nd = g_cap.dcount, na = g_cap.acount;
  int units = nd + 4 * na;
  int u = units ? TR_H / units : 0;
  if (u > 24)
    u = 24;
  if (u < 12)
    u = 12;
  int y = 0;
  nlanes = 0;
  for (int i = 0; i < nd; i++, y += u)
    lanes[nlanes++] = (lane_t){0, (uint8_t)i, y, u};
  for (int i = 0; i < na; i++, y += 4 * u)
    lanes[nlanes++] = (lane_t){1, (uint8_t)i, y, 4 * u};
  lanes_h = y;
}

static double spp_min(void) { return 1.0 / 16; }
static double spp_fit(void) {
  double s = (double)g_cap.n / TR_W;
  return s < spp_min() ? spp_min() : s;
}

static void clamp_view(void) {
  double smax = spp_fit();
  if (v_spp > smax)
    v_spp = smax;
  if (v_spp < spp_min())
    v_spp = spp_min();
  double maxs = (double)g_cap.n - TR_W * v_spp;
  if (v_start > maxs)
    v_start = maxs;
  if (v_start < 0)
    v_start = 0;
  int maxscroll = lanes_h - TR_H;
  if (v_scroll > maxscroll)
    v_scroll = maxscroll;
  if (v_scroll < 0)
    v_scroll = 0;
}

static void view_fit(void) {
  v_spp = spp_fit();
  v_start = 0;
  clamp_view();
}

static void zoom(double factor) {
  double old = v_spp;
  double anchor;
  double xrel;
  double first = v_start, last = v_start + TR_W * old;
  if (cur[0] >= 0 && cur[0] >= first && cur[0] < last) {
    anchor = (double)cur[0];
    xrel = (anchor - v_start) / old;
  } else {
    xrel = TR_W / 2.0;
    anchor = v_start + xrel * old;
  }
  v_spp = old * factor;
  clamp_view();
  v_start = anchor - xrel * v_spp;
  clamp_view();
}

static void build_summary(void) {
  const capture_t *c = &g_cap;
  uint32_t dmask = c->dcount >= 32 ? 0xFFFFFFFFu : ((1u << c->dcount) - 1);
  uint32_t ri = 0;
  bool ri_init = false;
  for (int x = 0; x < TR_W; x++) {
    double s0 = v_start + x * v_spp;
    if (s0 < 0 || s0 >= c->n) {
      col_valid[x] = false;
      continue;
    }
    uint32_t lo = (uint32_t)s0;
    uint32_t hi = (uint32_t)(s0 + v_spp);
    if (hi <= lo)
      hi = lo + 1;
    if (hi > c->n)
      hi = c->n;
    col_valid[x] = true;
    if (c->dcount && c->run_cnt) {
      if (!ri_init) {
        ri = capture_run_index(lo);
        ri_init = true;
      }
      while (ri < c->run_cnt - 1 && c->run_end[ri] <= lo)
        ri++;
      uint32_t h = 0, l = 0;
      for (uint32_t j = ri;; j++) {
        uint32_t v = c->run_val[j];
        h |= v;
        l |= ~v;
        if (c->run_end[j] >= hi || j + 1 >= c->run_cnt)
          break;
      }
      col_hi[x] = h & dmask;
      col_lo[x] = l & dmask;
    }
    for (int i = 0; i < c->acount; i++) {
      const uint8_t *a = c->a[i];
      uint8_t mn = 255, mx = 0;
      for (uint32_t s = lo; s < hi; s++) {
        if (a[s] < mn)
          mn = a[s];
        if (a[s] > mx)
          mx = a[s];
      }
      a_min[i][x] = mn;
      a_max[i][x] = mx;
      a_last[i][x] = a[hi - 1];
    }
  }
}

// ---- drawing ----

static void draw_status(void) {
  char l1[64], r[16], d[16], a[8], t[16];
  gfx_fill(0, 0, LCD_W, TOP_H, C_BAR);
  fmt_si(g_set.rate, r, sizeof(r));
  fmt_si(g_set.samples, t, sizeof(t));
  if (g_set.dcount == 0)
    d[0] = 0;
  else if (g_set.dcount == 1)
    snprintf(d, sizeof(d), "D2");
  else
    snprintf(d, sizeof(d), "D2-%d", g_set.dcount + 1);
  int k = 0;
  a[k] = 0;
  for (int i = 0; i < NUM_ANALOG; i++)
    if (g_set.amask & (1 << i))
      k += snprintf(a + k, sizeof(a) - k, k ? "%d" : "A%d", i);
  snprintf(l1, sizeof(l1), "%sS/s %s %s %s", r, t, d, a);
  gfx_text(3, 2, l1, C_TEXT);

  const char *state;
  uint16_t sc = C_TEXT;
  char pct[16];
  if (ls.state == LINK_BUSY) {
    if (ls.total) {
      snprintf(pct, sizeof(pct), "%lu%%",
               (unsigned long)((uint64_t)ls.progress * 100 / ls.total));
      state = pct;
    } else {
      state = "BUSY";
    }
    sc = C_ANA;
  } else if (!ls.connected) {
    state = "NO PICO";
    sc = C_ERR;
  } else if (ls.result == RES_OK || ls.result == RES_STOPPED ||
             ls.result == RES_NONE) {
    state = "READY";
    sc = C_DIG;
  } else {
    state = "ERROR";
    sc = C_ERR;
  }
  gfx_text(LCD_W - 3 - gfx_text_width(state), 2, state, sc);

  // second line: note > cursors > link message
  char l2[96];
  uint16_t c2 = C_DIM;
  if (note[0]) {
    snprintf(l2, sizeof(l2), "%s", note);
    c2 = C_ANA;
  } else if (scr == SCR_MAIN && cap_ok() && cur[0] >= 0) {
    char ta[16], tb[16], td[16], f[16];
    double rate = (double)g_cap.rate;
    fmt_time(cur[0] / rate, ta, sizeof(ta));
    if (cur[1] >= 0) {
      fmt_time(cur[1] / rate, tb, sizeof(tb));
      double dt = (double)(cur[1] - cur[0]) / rate;
      fmt_time(dt, td, sizeof(td));
      if (dt != 0)
        fmt_freq(1.0 / fabs(dt), f, sizeof(f));
      else
        snprintf(f, sizeof(f), "-");
      snprintf(l2, sizeof(l2), "A %s B %s d %s %s", ta, tb, td, f);
    } else {
      uint32_t hint = 0;
      if (g_cap.dcount && cur[0] < g_cap.n)
        snprintf(l2, sizeof(l2), "A %s  D=0x%lX", ta,
                 (unsigned long)capture_digital_at((uint32_t)cur[0], &hint));
      else
        snprintf(l2, sizeof(l2), "A %s", ta);
    }
    c2 = C_TEXT;
  } else {
    snprintf(l2, sizeof(l2), "%s", ls.msg);
    if (ls.state == LINK_IDLE && ls.result != RES_OK &&
        ls.result != RES_STOPPED && ls.result != RES_NONE)
      c2 = C_ERR;
  }
  gfx_text(3, 13, l2, c2);
}

static void draw_lane(const lane_t *L, int y) {
  char s[12];
  uint16_t lc = C_TEXT;
  gfx_clip(0, TR_Y, LCD_W, TR_Y + TR_H);
  gfx_hline(0, y + L->h - 1, LCD_W, C_GRID);
  if (!L->analog) {
    snprintf(s, sizeof(s), "D%d", L->idx + 2);
    if (CONFIG_CYD_5V_DIGITAL_MASK & (1u << L->idx))
      lc = C_5V;
    gfx_text(3, y + (L->h - FONT_H) / 2, s, lc);
  } else {
    snprintf(s, sizeof(s), "A%d", g_cap.a_ch[L->idx]);
    if (g_cap.a_scale_uv[L->idx] > PIN_SCALE_UV)
      lc = C_5V;
    gfx_text(3, y + 3, s, lc);
    if (cur[0] >= 0 && cur[0] < g_cap.n && L->h >= 26) {
      float v = capture_volts(L->idx, g_cap.a[L->idx][cur[0]]);
      snprintf(s, sizeof(s), "%.2f", v);
      gfx_text(1, y + 15, s, C_CURA);
    }
  }

  int top = y < TR_Y ? TR_Y : y;
  int bot = y + L->h - 1;
  if (bot > TR_Y + TR_H)
    bot = TR_Y + TR_H;
  gfx_clip(TR_X, top, LCD_W, bot);

  if (!L->analog) {
    int yh = y + 2, yl = y + L->h - 4;
    uint32_t bit = 1u << L->idx;
    int prev = -1;
    for (int x = 0; x < TR_W; x++) {
      if (!col_valid[x]) {
        prev = -1;
        continue;
      }
      int sx = TR_X + x;
      bool h = col_hi[x] & bit, l = col_lo[x] & bit;
      if (h && l) {
        gfx_vline(sx, yh, yl - yh + 1, C_DIG);
        prev = 2;
      } else if (h) {
        if (prev == 0)
          gfx_vline(sx, yh, yl - yh + 1, C_DIG);
        gfx_pixel(sx, yh, C_DIG);
        prev = 1;
      } else {
        if (prev == 1)
          gfx_vline(sx, yh, yl - yh + 1, C_DIG);
        gfx_pixel(sx, yl, C_DIG);
        prev = 0;
      }
    }
  } else {
    int yt = y + 3, yb = y + L->h - 4;
    int span = yb - yt;
    gfx_hline(TR_X, yb, TR_W, C_GRID); // 0 V
    int i = L->idx;
    int prev = -1;
    for (int x = 0; x < TR_W; x++) {
      if (!col_valid[x]) {
        prev = -1;
        continue;
      }
      int mn = a_min[i][x], mx = a_max[i][x];
      if (prev >= 0) {
        if (prev < mn)
          mn = prev;
        if (prev > mx)
          mx = prev;
      }
      int y1 = yb - mx * span / 127, y2 = yb - mn * span / 127;
      gfx_vline(TR_X + x, y1, y2 - y1 + 1, C_ANA);
      prev = a_last[i][x];
    }
  }
}

static void draw_main(void) {
  draw_status();
  gfx_fill(0, TR_Y, LCD_W, TR_H, C_BG);
  if (ls.state == LINK_BUSY) {
    char s[40];
    int w = TR_W - 40;
    int x0 = TR_X + 20, y0 = TR_Y + TR_H / 2 - 6;
    gfx_rect(x0, y0, w, 12, C_TEXT);
    if (ls.total)
      gfx_fill(x0 + 2, y0 + 2,
               (int)((uint64_t)(w - 4) * ls.progress / ls.total), 8, C_DIG);
    snprintf(s, sizeof(s), "%lu / %lu samples", (unsigned long)ls.progress,
             (unsigned long)ls.total);
    gfx_text_center(TR_X, y0 + 16, TR_W, 12, s, C_TEXT);
  } else if (!cap_ok()) {
    gfx_text_center(TR_X, TR_Y, TR_W, TR_H, "No capture - press RUN", C_DIM);
  } else {
    gfx_vline(LABEL_W - 1, TR_Y, TR_H, C_GRID);
    for (int i = 0; i < nlanes; i++) {
      int y = TR_Y + lanes[i].y - v_scroll;
      if (y + lanes[i].h <= TR_Y || y >= TR_Y + TR_H)
        continue;
      draw_lane(&lanes[i], y);
    }
    gfx_clip(TR_X, TR_Y, LCD_W, TR_Y + TR_H);
    for (int k = 0; k < 2; k++) {
      if (cur[k] < 0)
        continue;
      double x = (cur[k] - v_start) / v_spp;
      if (x >= 0 && x < TR_W)
        gfx_vline(TR_X + (int)x, TR_Y, TR_H, k ? C_CURB : C_CURA);
    }
    gfx_noclip();
  }
  draw_buttons();
}

static void draw_title(const char *t) {
  gfx_fill(0, 0, LCD_W, TOP_H, C_BAR);
  gfx_text(3, 7, t, C_TEXT);
}

static void draw_rate(void) {
  draw_title("Sample rate (S/s)");
  draw_buttons();
}

static void draw_len(void) {
  char s[80], m[16];
  draw_title("Samples per capture");
  int ac = popcount8(g_set.amask);
  if (ac) {
    fmt_si(capture_max_samples(ac), m, sizeof(m));
    snprintf(s, sizeof(s), "Max %s samples with %d analog channel%s", m, ac,
             ac > 1 ? "s" : "");
  } else {
    snprintf(s, sizeof(s), "Digital only: busy signals may fill memory");
  }
  gfx_text(4, TOP_H + 12, s, C_DIM);
  draw_buttons();
}

static void draw_ch(void) {
  char s[40];
  draw_title("Channels");
  if (g_set.dcount == 0)
    snprintf(s, sizeof(s), "off");
  else if (g_set.dcount == 1)
    snprintf(s, sizeof(s), "D2");
  else
    snprintf(s, sizeof(s), "D2-D%d", g_set.dcount + 1);
  gfx_text(6, TOP_H + 15, "Digital", C_TEXT);
  gfx_text_center(190, TOP_H + 6, 80, 28, s, C_TEXT);
  for (int i = 0; i < NUM_ANALOG; i++) {
    int y = TOP_H + 44 + i * 34;
    bool div = ls.connected && ls.a_scale_uv[i] > PIN_SCALE_UV;
    snprintf(s, sizeof(s), "A%d (GP%d)", i, 26 + i);
    gfx_text(6, y + 9, s, div ? C_5V : C_TEXT);
    if (ls.connected && i < ls.dev_analog) {
      snprintf(s, sizeof(s), "0-%.1fV", 127 * ls.a_scale_uv[i] * 1e-6);
      gfx_text(236, y + 9, s, div ? C_5V : C_DIM);
    }
  }
  gfx_text(6, TOP_H + 157, "Touch", C_TEXT);
  gfx_text(6, BTN_Y - 12, "Orange: input with divider (5V)", C_5V);
  draw_buttons();
}

static void render(uint16_t *buf, int y0, int h, void *ctx) {
  gfx_begin(buf, y0, h);
  gfx_fill(0, y0, LCD_W, h, C_BG);
  switch (scr) {
  case SCR_MAIN:
    draw_main();
    break;
  case SCR_RATE:
    draw_rate();
    break;
  case SCR_LEN:
    draw_len();
    break;
  case SCR_CH:
    draw_ch();
    break;
  }
}

static void redraw(void) {
  build_buttons();
  if (scr == SCR_MAIN && cap_ok())
    build_summary();
  lcd_draw_frame(render, NULL);
  dirty = false;
}

// ---- touch calibration ----

typedef struct {
  int x, y;
  const char *msg;
} cal_view_t;

static void render_cal(uint16_t *buf, int y0, int h, void *ctx) {
  const cal_view_t *v = ctx;
  gfx_begin(buf, y0, h);
  gfx_fill(0, y0, LCD_W, h, C_BG);
  gfx_text_center(0, 90, LCD_W, 12, "Touch calibration", C_TEXT);
  gfx_text_center(0, 110, LCD_W, 12, v->msg, C_DIM);
  if (v->x >= 0) {
    gfx_hline(v->x - 10, v->y, 21, C_ANA);
    gfx_vline(v->x, v->y - 10, 21, C_ANA);
    gfx_rect(v->x - 3, v->y - 3, 7, 7, C_ANA);
  }
}

static void wait_release(void) {
  int x, y, quiet = 0;
  while (quiet < 10) {
    quiet = touch_read_raw(&x, &y) ? 0 : quiet + 1;
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

// Average raw position of the next press held for 300 ms
static void wait_press_raw(int *rx, int *ry) {
  for (;;) {
    wait_release();
    int x, y;
    while (!touch_read_raw(&x, &y))
      vTaskDelay(pdMS_TO_TICKS(10));
    long sx = 0, sy = 0;
    int n = 0;
    int64_t t0 = now_ms();
    while (now_ms() - t0 < 300) {
      if (!touch_read_raw(&x, &y))
        break;
      sx += x;
      sy += y;
      n++;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (n >= 10) {
      *rx = (int)(sx / n);
      *ry = (int)(sy / n);
      wait_release();
      return;
    }
  }
}

static void calibrate(void) {
  static const int tx[3] = {TOUCH_CAL_X0, TOUCH_CAL_X1, TOUCH_CAL_X0};
  static const int ty[3] = {TOUCH_CAL_Y0, TOUCH_CAL_Y0, TOUCH_CAL_Y1};
  for (;;) {
    int rx[3], ry[3];
    for (int i = 0; i < 3; i++) {
      cal_view_t v = {tx[i], ty[i], "Press and hold the cross"};
      lcd_draw_frame(render_cal, &v);
      wait_press_raw(&rx[i], &ry[i]);
    }
    touch_cal_t c;
    c.swap = abs(ry[1] - ry[0]) > abs(rx[1] - rx[0]);
    c.u0 = (int16_t)(c.swap ? ry[0] : rx[0]);
    c.u1 = (int16_t)(c.swap ? ry[1] : rx[1]);
    c.v0 = (int16_t)(c.swap ? rx[0] : ry[0]);
    c.v1 = (int16_t)(c.swap ? rx[2] : ry[2]);
    if (abs(c.u1 - c.u0) > 400 && abs(c.v1 - c.v0) > 400) {
      touch_set_cal(&c);
      g_set.cal = c;
      g_set.cal_valid = 1;
      settings_save();
      return;
    }
    cal_view_t v = {-1, -1, "Inconsistent touches - again"};
    lcd_draw_frame(render_cal, &v);
    vTaskDelay(pdMS_TO_TICKS(1200));
  }
}

// ---- input ----

static bool in_trace(int x, int y) {
  return x >= TR_X && y >= TR_Y && y < TR_Y + TR_H;
}

static void start_capture(void) {
  if (g_set.dcount == 0 && g_set.amask == 0) {
    snprintf(note, sizeof(note), "Enable a channel first (CH)");
    return;
  }
  fix_settings();
  link_capture_cfg_t c = {
      .rate = g_set.rate,
      .samples = g_set.samples,
      .dcount = g_set.dcount,
      .amask = g_set.amask,
  };
  g_cap.valid = false;
  capture_pending = true;
  link_request_capture(&c);
  // show BUSY immediately
  link_get_status(&ls);
}

static void on_tap(int x, int y) {
  note[0] = 0;
  int id = hit_button(x, y);
  dirty = true;
  switch (scr) {
  case SCR_MAIN:
    if (id < 0 && in_trace(x, y) && cap_ok()) {
      int64_t s = (int64_t)(v_start + (x - TR_X) * v_spp);
      if (s >= g_cap.n)
        s = g_cap.n - 1;
      if (cur_next == 0) {
        cur[0] = s;
        cur[1] = -1;
        cur_next = 1;
      } else {
        cur[1] = s;
        cur_next = 0;
      }
      return;
    }
    switch (id) {
    case B_RUN:
      if (ls.state == LINK_BUSY)
        link_request_stop();
      else
        start_capture();
      break;
    case B_RATE:
      scr = SCR_RATE;
      break;
    case B_LEN:
      scr = SCR_LEN;
      break;
    case B_CH:
      scr = SCR_CH;
      break;
    case B_ZIN:
      zoom(0.5);
      break;
    case B_ZOUT:
      zoom(2.0);
      break;
    case B_FIT:
      view_fit();
      break;
    }
    break;
  case SCR_RATE:
    if (id >= B_ITEM) {
      g_set.rate = RATES[id - B_ITEM];
      settings_save();
      scr = SCR_MAIN;
    } else if (id == B_BACK) {
      scr = SCR_MAIN;
    }
    break;
  case SCR_LEN:
    if (id >= B_ITEM) {
      g_set.samples = COUNTS[id - B_ITEM];
      settings_save();
      scr = SCR_MAIN;
    } else if (id == B_BACK) {
      scr = SCR_MAIN;
    }
    break;
  case SCR_CH:
    if (id == B_DMINUS && g_set.dcount > 0)
      g_set.dcount--;
    else if (id == B_DPLUS && g_set.dcount < NUM_DIGITAL)
      g_set.dcount++;
    else if (id >= B_AEN0 && id <= B_AEN2)
      g_set.amask ^= (uint8_t)(1 << (id - B_AEN0));
    else if (id == B_CAL) {
      calibrate();
    } else if (id == B_BACK) {
      uint32_t r = g_set.rate, n = g_set.samples;
      fix_settings();
      if (r != g_set.rate || n != g_set.samples)
        snprintf(note, sizeof(note), "Rate/length adjusted for channels");
      settings_save();
      scr = SCR_MAIN;
    }
    break;
  }
}

static struct {
  bool down, drag, long_fired;
  int axis; // 0 = horizontal pan, 1 = vertical scroll
  int x0, y0, lx, ly;
  int64_t t0;
} tp;

static void poll_touch(void) {
  int x, y;
  bool p = touch_read(&x, &y);
  int64_t t = now_ms();
  if (p && !tp.down) {
    tp.down = true;
    tp.drag = false;
    tp.long_fired = false;
    tp.x0 = tp.lx = x;
    tp.y0 = tp.ly = y;
    tp.t0 = t;
  } else if (p && tp.down) {
    bool trace = scr == SCR_MAIN && cap_ok() && in_trace(tp.x0, tp.y0);
    if (!tp.drag && trace && (abs(x - tp.x0) > 8 || abs(y - tp.y0) > 8)) {
      tp.drag = true;
      tp.axis = abs(x - tp.x0) >= abs(y - tp.y0) ? 0 : 1;
      tp.lx = tp.x0;
      tp.ly = tp.y0;
    }
    if (tp.drag) {
      if (tp.axis == 0)
        v_start -= (x - tp.lx) * v_spp;
      else
        v_scroll -= y - tp.ly;
      clamp_view();
      dirty = true;
    } else if (!tp.long_fired && trace && t - tp.t0 > 700) {
      cur[0] = cur[1] = -1; // long press clears the cursors
      cur_next = 0;
      tp.long_fired = true;
      dirty = true;
    }
    tp.lx = x;
    tp.ly = y;
  } else if (!p && tp.down) {
    tp.down = false;
    if (!tp.drag && !tp.long_fired)
      on_tap(tp.lx, tp.ly);
  }
}

// ---- public ----

typedef struct {
  const char *l1, *l2;
} splash_t;

static void render_splash(uint16_t *buf, int y0, int h, void *ctx) {
  const splash_t *s = ctx;
  gfx_begin(buf, y0, h);
  gfx_fill(0, y0, LCD_W, h, C_BG);
  gfx_text_center(0, 95, LCD_W, 12, "Pico logic analyzer", C_TEXT);
  gfx_text_center(0, 115, LCD_W, 12, s->l1, C_DIM);
  gfx_text_center(0, 130, LCD_W, 12, s->l2, C_DIM);
}

void ui_start(void) {
  gpio_config_t io = {.pin_bit_mask = (1ULL << LED_PIN_R) |
                                      (1ULL << LED_PIN_G) |
                                      (1ULL << LED_PIN_B),
                      .mode = GPIO_MODE_OUTPUT};
  gpio_config(&io);
  leds(0, 0, 0);

  if (g_set.cal_valid)
    touch_set_cal(&g_set.cal);
  splash_t s = {"Hold the screen now", "to calibrate touch"};
  lcd_draw_frame(render_splash, &s);
  lcd_backlight(1);
  bool held = false;
  int x, y;
  for (int i = 0; i < 150 && !held; i++) {
    held = touch_read_raw(&x, &y);
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  if (!g_set.cal_valid || held)
    calibrate();
  fix_settings();
}

void ui_run(void) {
  link_request_connect();
  link_status_t prev = {0};
  int64_t last_progress_draw = 0;
  for (;;) {
    link_get_status(&ls);
    if (ls.state != prev.state || strcmp(ls.msg, prev.msg) ||
        ls.connected != prev.connected)
      dirty = true;
    if (ls.state == LINK_BUSY && ls.progress != prev.progress &&
        now_ms() - last_progress_draw > 250) {
      dirty = true;
      last_progress_draw = now_ms();
    }
    // request() marks the link busy synchronously, so idle here means the
    // capture has finished (even if it finished between two polls)
    if (capture_pending && ls.state == LINK_IDLE) {
      capture_pending = false;
      cur[0] = cur[1] = -1;
      cur_next = 0;
      v_scroll = 0;
      layout_lanes();
      view_fit();
    }
    prev = ls;

    if (ls.state == LINK_BUSY)
      leds(0, 0, 1);
    else if (ls.state == LINK_IDLE && ls.result != RES_OK &&
             ls.result != RES_STOPPED && ls.result != RES_NONE)
      leds(1, 0, 0);
    else
      leds(0, 0, 0);

    poll_touch();
    if (dirty)
      redraw();
    vTaskDelay(pdMS_TO_TICKS(15));
  }
}
