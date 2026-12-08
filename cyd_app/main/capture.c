#include "capture.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static const char *TAG = "capture";

capture_t g_cap;

static uint8_t *apool;
static size_t apool_bytes;
static uint32_t *rpool;
static size_t rpool_bytes;

#define POOL_MAX (96 * 1024)
#define HEAP_RESERVE (40 * 1024) // left for tasks, UART driver, NVS

static void *alloc_largest(size_t max, size_t *got) {
  size_t free_total = heap_caps_get_free_size(MALLOC_CAP_8BIT);
  size_t blk = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
  size_t want = blk;
  if (free_total - want < HEAP_RESERVE)
    want = free_total > HEAP_RESERVE ? free_total - HEAP_RESERVE : 0;
  if (want > blk)
    want = blk;
  if (want > max)
    want = max;
  want &= ~(size_t)7;
  void *p = NULL;
  while (want >= 4096 && !(p = heap_caps_malloc(want, MALLOC_CAP_8BIT)))
    want -= 4096;
  *got = p ? want : 0;
  return p;
}

void capture_pools_init(void) {
  rpool = alloc_largest(POOL_MAX, &rpool_bytes);
  apool = alloc_largest(POOL_MAX, &apool_bytes);
  ESP_LOGI(TAG, "run pool %u bytes (%u runs), analog pool %u bytes",
           (unsigned)rpool_bytes, (unsigned)(rpool_bytes / 8),
           (unsigned)apool_bytes);
  memset(&g_cap, 0, sizeof(g_cap));
}

uint32_t capture_max_samples(int acount) {
  if (acount <= 0)
    return UINT32_MAX;
  return (uint32_t)(apool_bytes / (size_t)acount);
}

void capture_begin(uint32_t rate, uint32_t n_req, uint8_t dcount,
                   uint8_t amask, const uint32_t *scale_uv) {
  capture_t *c = &g_cap;
  memset(c, 0, sizeof(*c));
  c->rate = rate;
  c->dcount = dcount;
  for (int i = 0; i < NUM_ANALOG; i++) {
    if (amask & (1 << i)) {
      c->a_ch[c->acount] = (uint8_t)i;
      c->a_scale_uv[c->acount] = scale_uv[i];
      c->acount++;
    }
  }
  uint32_t max = capture_max_samples(c->acount);
  c->n_req = n_req > max ? max : n_req;
  c->run_cap = (uint32_t)(rpool_bytes / 8);
  c->run_val = rpool;
  c->run_end = rpool + c->run_cap;
  for (int i = 0; i < c->acount; i++)
    c->a[i] = apool + (size_t)i * c->n_req;
}

void capture_emit(void *ctx, uint32_t dval, const uint8_t *avals,
                  uint32_t count) {
  capture_t *c = ctx;
  if (c->truncated || c->n >= c->n_req)
    return;
  if (count > c->n_req - c->n)
    count = c->n_req - c->n; // the device rounds sample counts up
  if (c->dcount) {
    if (c->run_cnt && c->run_val[c->run_cnt - 1] == dval) {
      c->run_end[c->run_cnt - 1] += count;
    } else if (c->run_cnt < c->run_cap) {
      c->run_val[c->run_cnt] = dval;
      c->run_end[c->run_cnt] = c->n + count;
      c->run_cnt++;
    } else {
      c->truncated = true;
      return;
    }
  }
  for (int i = 0; i < c->acount; i++)
    memset(c->a[i] + c->n, avals[i], count);
  c->n += count;
}

uint32_t capture_run_index(uint32_t s) {
  const capture_t *c = &g_cap;
  uint32_t lo = 0, hi = c->run_cnt;
  while (lo < hi) {
    uint32_t mid = (lo + hi) / 2;
    if (c->run_end[mid] <= s)
      lo = mid + 1;
    else
      hi = mid;
  }
  return lo;
}

uint32_t capture_digital_at(uint32_t s, uint32_t *hint) {
  const capture_t *c = &g_cap;
  if (!c->run_cnt)
    return 0;
  uint32_t i = *hint;
  if (i >= c->run_cnt || (i > 0 && c->run_end[i - 1] > s))
    i = capture_run_index(s);
  while (i < c->run_cnt - 1 && c->run_end[i] <= s)
    i++;
  *hint = i;
  return c->run_val[i];
}

float capture_volts(int lane, uint8_t raw) {
  const capture_t *c = &g_cap;
  return (float)raw * (float)c->a_scale_uv[lane] * 1e-6f;
}
