/* C attempt 3: 4-wide conv, next image row DMA overlaps the current row */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>
enum { MAXW = 2064 };
static float rows[4][MAXW] __attribute__((aligned(128)));
static float wts[12] __attribute__((aligned(16)));
static float outrow[MAXW] __attribute__((aligned(128)));
static unsigned char raw[MAXW * 4 + 16] __attribute__((aligned(16)));
static unsigned char pref[MAXW * 4 + 16] __attribute__((aligned(16)));
static void issue(void *ls, unsigned long long ea, unsigned int size, unsigned tag) {
  unsigned char *p = ls;
  while (size) {
    unsigned int n = size > 16384u ? 16384u : size;
    mfc_get(p, ea, n, tag, 0, 0);
    p += n; ea += n; size -= n;
  }
}
static void wait_tag(unsigned tag) {
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
}
static void get_span(void *dst, unsigned long long ea, unsigned int bytes, unsigned tag) {
  unsigned long long base = ea & ~15ull;
  unsigned int skip = (unsigned int)(ea - base);
  unsigned int need = (bytes + skip + 15u) & ~15u;
  issue(raw, base, need, tag);
  wait_tag(tag);
  __builtin_memcpy(dst, raw + skip, bytes);
}
static void put_row(const float *src, unsigned long long ea, unsigned int nfloat) {
  unsigned int bytes = (nfloat * 4u + 15u) & ~15u;
  __builtin_memset(raw, 0, bytes);
  __builtin_memcpy(raw, src, nfloat * 4u);
  mfc_put(raw, ea, bytes, 3, 0, 0);
  wait_tag(3);
}
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t H = c->m, W = c->n, oh = H >= 2 ? H - 2 : 0, ow = W >= 2 ? W - 2 : 0;
  uint64_t stride = (ow + 3ull) & ~3ull, rb, rc, row, j;
  unsigned int nbytes = (unsigned int)(W * 4ull);
  cb_slice(oh, c->spe_index, c->spe_count, &rb, &rc);
  get_span(wts, c->ea_in[1], 36, 1);
  if (!rc) return 0;
  get_span(rows[0], c->ea_in[0] + rb * W * 4ull, nbytes, 1);
  get_span(rows[1], c->ea_in[0] + (rb + 1) * W * 4ull, nbytes, 1);
  get_span(rows[2], c->ea_in[0] + (rb + 2) * W * 4ull, nbytes, 1);
  for (row = 0; row < rc; row++) {
    uint64_t irow = rb + row;
    if (row + 1 < rc) {
      unsigned long long ea = c->ea_in[0] + (irow + 3) * W * 4ull;
      unsigned long long base = ea & ~15ull;
      unsigned int skip = (unsigned int)(ea - base);
      unsigned int need = (nbytes + skip + 15u) & ~15u;
      issue(pref, base, need, 2);
    }
    for (j = 0; j + 4 <= ow; j += 4) {
      float a0 = 0, a1 = 0, a2 = 0, a3 = 0;
      int di, dj;
      for (di = 0; di < 3; di++)
        for (dj = 0; dj < 3; dj++) {
          float wv = wts[di * 3 + dj];
          a0 += wv * rows[di][j + dj];
          a1 += wv * rows[di][j + 1 + dj];
          a2 += wv * rows[di][j + 2 + dj];
          a3 += wv * rows[di][j + 3 + dj];
        }
      outrow[j] = a0; outrow[j + 1] = a1; outrow[j + 2] = a2; outrow[j + 3] = a3;
    }
    for (; j < ow; j++) {
      float acc = 0.f;
      int di, dj;
      for (di = 0; di < 3; di++)
        for (dj = 0; dj < 3; dj++) acc += wts[di * 3 + dj] * rows[di][j + dj];
      outrow[j] = acc;
    }
    put_row(outrow, c->ea_out[0] + irow * stride * 4ull, (unsigned int)ow);
    if (row + 1 < rc) {
      unsigned long long ea = c->ea_in[0] + (irow + 3) * W * 4ull;
      unsigned int skip = (unsigned int)(ea & 15ull);
      wait_tag(2);
      __builtin_memcpy(rows[3], pref + skip, nbytes);
      __builtin_memcpy(rows[0], rows[1], nbytes);
      __builtin_memcpy(rows[1], rows[2], nbytes);
      __builtin_memcpy(rows[2], rows[3], nbytes);
    }
  }
  return 0;
}
