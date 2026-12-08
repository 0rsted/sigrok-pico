#include "srdecode.h"

#include <string.h>

void srdec_init(srdec_t *d, uint8_t d_count, uint8_t a_count,
                srdec_emit_fn emit, void *ctx) {
  memset(d, 0, sizeof(*d));
  d->d_count = d_count;
  d->a_count = a_count > SRDEC_MAX_ANALOG ? SRDEC_MAX_ANALOG : a_count;
  d->d_bytes = (uint8_t)((d_count + 6) / 7);
  d->slice_bytes = (uint8_t)(d->d_bytes + d->a_count);
  // Same condition as the firmware: D4 when the PIO samples 4 pins and no ADC
  d->d4 = (d->a_count == 0) && (d_count >= 1) && (d_count <= 4);
  d->emit = emit;
  d->ctx = ctx;
  d->state = SRDEC_DATA;
}

static void emit_last(srdec_t *d, uint32_t count) {
  if (!count || !d->have_last)
    return;
  d->emit(d->ctx, d->last_d, d->last_a, count);
  d->samples += count;
}

static void emit_new(srdec_t *d, uint32_t dval, const uint8_t *avals) {
  d->last_d = dval;
  if (avals && d->a_count)
    memcpy(d->last_a, avals, d->a_count);
  d->have_last = true;
  d->emit(d->ctx, d->last_d, d->last_a, 1);
  d->samples += 1;
}

// A byte that is not sample data ends the data phase.
static void end_data(srdec_t *d, uint8_t b) {
  // Pending D4 repeats belong to the stream (libsigrok flushes them too)
  if (d->d4 && d->d4_rle) {
    emit_last(d, d->d4_rle);
    d->d4_rle = 0;
  }
  if (b == '$') {
    d->state = SRDEC_COUNT;
    d->dev_bytecnt = 0;
  } else if (b == '!') {
    d->got_bang = true;
    // The firmware follows "!!!" with "$0+": keep consuming until then
  } else {
    d->state = SRDEC_ABORT;
    d->bad_byte = b;
  }
}

static void feed_d4(srdec_t *d, uint8_t b) {
  if (b >= 0x80) {
    d->d4_rle += (b >> 4) & 0x7;
    emit_last(d, d->d4_rle);
    d->d4_rle = 0;
    d->data_bytes++;
    emit_new(d, b & 0xF, NULL);
  } else if (b >= 48) {
    d->d4_rle += (uint32_t)(b - 47) * 8;
    d->data_bytes++;
  } else {
    end_data(d, b);
  }
}

static void feed_general(srdec_t *d, uint8_t b) {
  if (b >= 0x80) {
    d->slice[d->slice_pos++] = b;
    d->data_bytes++;
    if (d->slice_pos == d->slice_bytes) {
      uint32_t dval = 0;
      for (int k = 0; k < d->d_bytes; k++)
        dval |= (uint32_t)(d->slice[k] & 0x7F) << (7 * k);
      uint8_t av[SRDEC_MAX_ANALOG] = {0};
      for (int i = 0; i < d->a_count; i++)
        av[i] = d->slice[d->d_bytes + i] & 0x7F;
      d->slice_pos = 0;
      emit_new(d, dval, av);
    }
  } else if (b >= 48 && d->a_count == 0 && d->slice_pos == 0) {
    uint32_t n = (b <= 79) ? (uint32_t)(b - 47) : (uint32_t)(b - 78) * 32;
    d->data_bytes++;
    emit_last(d, n);
  } else {
    end_data(d, b);
  }
}

void srdec_feed(srdec_t *d, const uint8_t *buf, size_t n) {
  for (size_t i = 0; i < n; i++) {
    uint8_t b = buf[i];
    switch (d->state) {
    case SRDEC_DATA:
      if (d->got_bang) {
        // After '!' only more '!' and the "$0+" trailer are expected
        if (b == '$')
          d->state = SRDEC_COUNT;
        break;
      }
      if (d->d4)
        feed_d4(d, b);
      else
        feed_general(d, b);
      break;
    case SRDEC_COUNT:
      if (b >= '0' && b <= '9') {
        d->dev_bytecnt = d->dev_bytecnt * 10 + (uint32_t)(b - '0');
      } else if (b == '+') {
        d->state = d->got_bang ? SRDEC_ABORT : SRDEC_DONE;
      } else {
        d->state = SRDEC_ABORT;
        d->bad_byte = b;
      }
      break;
    default:
      return;
    }
  }
}
