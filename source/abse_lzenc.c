/* abse_lzenc.c -- a minimal LZMA ("LZMA-alone") encoder: every byte coded
 * as a literal (no matches), with LZMA's own range coder and adaptive
 * literal probabilities (lc 3, lp 0, pb 2). The output is a valid stream any
 * LZMA decoder reads (the engine's, LzmaDec.c, xz's), a little smaller than
 * its input for text; for the small files the port gives back to the game
 * in the game's container (abse_fixups.c). After Igor Pavlov's public-domain
 * LzmaEnc.c (its range coder). MIT. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint64_t low;
  uint32_t range, cache_size;
  uint8_t cache;
  uint8_t *out;
  size_t n, cap;
} Rc;

static void put(Rc *rc, uint8_t b) {
  if (rc->n < rc->cap)
    rc->out[rc->n] = b;
  rc->n++;
}

static void shift_low(Rc *rc) {
  if ((uint32_t)rc->low < 0xFF000000u || (uint32_t)(rc->low >> 32) != 0) {
    uint8_t temp = rc->cache;
    do {
      put(rc, (uint8_t)(temp + (uint8_t)(rc->low >> 32)));
      temp = 0xFF;
    } while (--rc->cache_size != 0);
    rc->cache = (uint8_t)((uint32_t)rc->low >> 24);
  }
  rc->cache_size++;
  rc->low = (uint32_t)rc->low << 8;
}

static void bit(Rc *rc, uint16_t *prob, unsigned b) {
  const uint32_t bound = (rc->range >> 11) * *prob;
  if (!b) {
    rc->range = bound;
    *prob = (uint16_t)(*prob + ((2048 - *prob) >> 5));
  } else {
    rc->low += bound;
    rc->range -= bound;
    *prob = (uint16_t)(*prob - (*prob >> 5));
  }
  while (rc->range < (1u << 24)) {
    rc->range <<= 8;
    shift_low(rc);
  }
}

/* in -> a malloc()ed "LZMA-alone" stream (13-byte header: properties,
 * dictionary size, the size unpacked), *out_len its size; NULL on failure */
uint8_t *abse_lzma_alone(const uint8_t *in, size_t len, size_t *out_len) {
  const size_t cap = 13 + len + len / 4 + 64;
  uint8_t *out = malloc(cap);
  uint16_t *probs = malloc(sizeof(uint16_t) * (0x300u << 3) + sizeof(uint16_t) * 4 * 12);
  if (!out || !probs) {
    free(out);
    free(probs);
    return NULL;
  }
  uint16_t *lit = probs, *is_match = probs + (0x300u << 3); /* [state 0][posState] */
  for (unsigned i = 0; i < (0x300u << 3) + 48; i++)
    probs[i] = 1024;
  out[0] = 0x5D; /* (pb 2 * 5 + lp 0) * 9 + lc 3 */
  const uint32_t dict = 1u << 16;
  for (int i = 0; i < 4; i++)
    out[1 + i] = (uint8_t)(dict >> (8 * i));
  for (int i = 0; i < 8; i++)
    out[5 + i] = (uint8_t)((uint64_t)len >> (8 * i));
  Rc rc = {0, 0xFFFFFFFFu, 1, 0, out + 13, 0, cap - 13};
  uint8_t prev = 0;
  for (size_t pos = 0; pos < len; pos++) {
    bit(&rc, &is_match[pos & 3], 0); /* a literal (the state stays 0) */
    uint16_t *p = lit + 0x300u * (unsigned)(prev >> 5);
    unsigned ctx = 1;
    for (int i = 7; i >= 0; i--) {
      const unsigned b = (in[pos] >> i) & 1;
      bit(&rc, &p[ctx], b);
      ctx = ctx << 1 | b;
    }
    prev = in[pos];
  }
  for (int i = 0; i < 5; i++)
    shift_low(&rc);
  free(probs);
  if (rc.n > rc.cap) {
    free(out);
    return NULL;
  }
  *out_len = 13 + rc.n;
  return out;
}
