// Host test for srdecode.c.
// The encoders below are ports of the firmware's send_slices_D4,
// send_slices_1B/2B/4B (check_rle) and send_slices_analog, so the decoder is
// checked against the byte stream the Pico actually produces.
//
// Build and run: make test   (from the repository root)
#include "../main/srdecode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXS 200000
static uint32_t ref_d[MAXS];
static uint8_t ref_a[MAXS][3];
static uint32_t out_d[MAXS];
static uint8_t out_a[MAXS][3];
static uint32_t out_n;
static uint8_t stream[MAXS * 6];
static int failures;

static void emit(void *ctx, uint32_t dval, const uint8_t *av, uint32_t count) {
  const srdec_t *d = ctx;
  for (uint32_t i = 0; i < count && out_n < MAXS; i++) {
    out_d[out_n] = dval;
    for (int k = 0; k < d->a_count; k++)
      out_a[out_n][k] = av[k];
    out_n++;
  }
}

static uint32_t rng = 12345;
static uint32_t rnd(void) {
  rng = rng * 1103515245u + 12345u;
  return rng >> 8;
}

// Signal with long steady runs and some bursts, like real bus traffic.
static void make_signal(uint32_t n, uint32_t dmask, int acount) {
  uint32_t v = 0;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t r = rnd() % 1000;
    if (r < 3)
      v = rnd() & dmask;              // rare change
    else if (r < 6 && (i % 5000) < 300)
      v ^= 1 & dmask;                 // bursts
    if ((i / 20000) % 3 == 1 && (i % 7) == 0)
      v ^= 2 & dmask;                 // busy section
    ref_d[i] = v;
    for (int k = 0; k < acount; k++)
      ref_a[i][k] = (uint8_t)((i / (3 + k)) & 0x7F);
  }
}

// ---- firmware send_slices_D4 port: one DMA half, n multiple of 8 ----
static size_t enc_d4_half(const uint32_t *nib, uint32_t n, uint8_t *out) {
  size_t o = 0;
  uint32_t rlecnt = 0;
  uint8_t nibcurr = 0, niblast;
  uint32_t lword = 0, cword;
  for (int j = 0; j < 8; j++) {
    nibcurr = nib[j] & 0xF;
    out[o++] = 0x80 | nibcurr;
    lword |= (uint32_t)nibcurr << (4 * j);
  }
  niblast = nibcurr;
  for (uint32_t w = 1; w < n / 8; w++) {
    while (rlecnt >= 640) {
      out[o++] = 127;
      rlecnt -= 640;
    }
    cword = 0;
    for (int j = 0; j < 8; j++)
      cword |= (nib[w * 8 + j] & 0xF) << (4 * j);
    if ((cword == lword) && ((cword >> 4) == (cword & 0x0FFFFFFF))) {
      rlecnt += 8;
    } else {
      lword = cword;
      for (int j = 0; j < 8; j++) {
        nibcurr = cword & 0xF;
        if (nibcurr == niblast) {
          rlecnt++;
        } else {
          if (rlecnt > 7)
            out[o++] = (uint8_t)(((rlecnt & 0x3F8) >> 3) + 47);
          rlecnt &= 0x7;
          out[o++] = (uint8_t)(0x80 | nibcurr | rlecnt << 4);
          rlecnt = 0;
        }
        cword >>= 4;
        niblast = nibcurr;
      }
    }
  }
  while (rlecnt >= 640) {
    out[o++] = 127;
    rlecnt -= 640;
  }
  if (rlecnt > 7) {
    uint32_t rleend = rlecnt & 0x3F8;
    out[o++] = (uint8_t)((rleend >> 3) + 47);
    rlecnt -= rleend;
  }
  if (rlecnt) {
    rlecnt &= 0x7;
    rlecnt--;
    out[o++] = (uint8_t)(0x80 | nibcurr | rlecnt << 4);
  }
  return o;
}

// ---- firmware check_rle / send_slices_xB port ----
static size_t put_rle(uint32_t *rlecnt, uint8_t *out) {
  size_t o = 0;
  while (*rlecnt >= 1568) {
    out[o++] = 127;
    *rlecnt -= 1568;
  }
  if (*rlecnt > 32) {
    uint32_t rlediv = *rlecnt >> 5;
    out[o++] = (uint8_t)(rlediv + 78);
    *rlecnt -= rlediv << 5;
  }
  if (*rlecnt) {
    out[o++] = (uint8_t)(47 + *rlecnt);
    *rlecnt = 0;
  }
  return o;
}

static size_t put_dsamp(uint32_t v, int bps, uint8_t *out) {
  for (int b = 0; b < bps; b++) {
    out[b] = (uint8_t)(v | 0x80);
    v >>= 7;
  }
  return (size_t)bps;
}

static size_t enc_general_half(const uint32_t *d, uint32_t n, int dcount,
                               uint8_t *out) {
  int bps = (dcount + 6) / 7;
  size_t o = put_dsamp(d[0], bps, out);
  uint32_t lval = d[0], rlecnt = 0;
  for (uint32_t s = 1; s < n; s++) {
    if (d[s] == lval) {
      rlecnt++;
    } else {
      o += put_rle(&rlecnt, out + o);
      o += put_dsamp(d[s], bps, out + o);
    }
    lval = d[s];
  }
  o += put_rle(&rlecnt, out + o);
  return o;
}

static size_t enc_analog(uint32_t n, int dcount, int acount, uint8_t *out) {
  int bps = (dcount + 6) / 7;
  size_t o = 0;
  for (uint32_t s = 0; s < n; s++) {
    if (dcount)
      o += put_dsamp(ref_d[s], bps, out + o);
    for (int k = 0; k < acount; k++)
      out[o++] = (uint8_t)(ref_a[s][k] | 0x80); // firmware: (adc>>1)|0x80
  }
  return o;
}

static size_t trailer(size_t data_bytes, uint8_t *out) {
  return (size_t)sprintf((char *)out, "$%zu+", data_bytes);
}

static void run(const char *name, int dcount, int acount, uint32_t n,
                size_t len, uint32_t dmask, size_t chunk) {
  srdec_t dec;
  out_n = 0;
  srdec_init(&dec, (uint8_t)dcount, (uint8_t)acount, emit, &dec);
  dec.ctx = &dec;
  // feed in odd-sized chunks, like UART reads
  for (size_t i = 0; i < len; i += chunk)
    srdec_feed(&dec, stream + i, (len - i < chunk) ? len - i : chunk);
  int ok = dec.state == SRDEC_DONE && out_n == n &&
           dec.data_bytes == dec.dev_bytecnt;
  for (uint32_t i = 0; ok && i < n; i++) {
    if ((out_d[i] & dmask) != (ref_d[i] & dmask))
      ok = 0;
    for (int k = 0; k < acount; k++)
      if (out_a[i][k] != ref_a[i][k])
        ok = 0;
  }
  printf("%-34s %s (samples %u/%u, bytes %u, devcnt %u)\n", name,
         ok ? "PASS" : "FAIL", out_n, n, dec.data_bytes, dec.dev_bytecnt);
  if (!ok)
    failures++;
}

int main(void) {
  size_t len;
  uint32_t n;

  // D4, 3 channels, two DMA halves
  n = 160000;
  make_signal(n, 0x7, 0);
  len = enc_d4_half(ref_d, n / 2, stream);
  len += enc_d4_half(ref_d + n / 2, n / 2, stream + len);
  len += trailer(len, stream + len);
  run("D4 3ch, 2 halves", 3, 0, n, len, 0x7, 97);

  // D4 constant input (maximal RLE runs)
  n = 64000;
  for (uint32_t i = 0; i < n; i++)
    ref_d[i] = 0x5;
  len = enc_d4_half(ref_d, n, stream);
  len += trailer(len, stream + len);
  run("D4 constant", 4, 0, n, len, 0xF, 13);

  // General, 8 channels (1 byte/slice + RLE)
  n = 150000;
  make_signal(n, 0xFF, 0);
  len = enc_general_half(ref_d, n / 3, 8, stream);
  len += enc_general_half(ref_d + n / 3, n - n / 3, 8, stream + len);
  len += trailer(len, stream + len);
  run("General 8ch, 2 halves", 8, 0, n, len, 0xFF, 251);

  // General, 21 channels (3 bytes/slice)
  n = 100000;
  make_signal(n, 0x1FFFFF, 0);
  len = enc_general_half(ref_d, n, 21, stream);
  len += trailer(len, stream + len);
  run("General 21ch", 21, 0, n, len, 0x1FFFFF, 64);

  // Analog only, 1 channel
  n = 20000;
  make_signal(n, 0, 1);
  len = enc_analog(n, 0, 1, stream);
  len += trailer(len, stream + len);
  run("Analog A x1", 0, 1, n, len, 0, 33);

  // Mixed: 4 digital + 3 analog
  n = 20000;
  make_signal(n, 0xF, 3);
  len = enc_analog(n, 4, 3, stream);
  len += trailer(len, stream + len);
  run("Mixed 4D + 3A", 4, 3, n, len, 0xF, 50);

  // Mixed: 9 digital + 1 analog
  n = 20000;
  make_signal(n, 0x1FF, 1);
  len = enc_analog(n, 9, 1, stream);
  len += trailer(len, stream + len);
  run("Mixed 9D + 1A", 9, 1, n, len, 0x1FF, 7);

  // Device abort: "!!!" then "$0+"
  {
    srdec_t dec;
    out_n = 0;
    srdec_init(&dec, 8, 0, emit, NULL);
    dec.ctx = &dec;
    const uint8_t s[] = {0x81, 0x82, '!', '!', '!', '$', '0', '+'};
    srdec_feed(&dec, s, sizeof s);
    int ok = dec.state == SRDEC_ABORT && dec.got_bang;
    printf("%-34s %s\n", "Abort sequence", ok ? "PASS" : "FAIL");
    if (!ok)
      failures++;
  }

  printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
  return failures ? 1 : 0;
}
