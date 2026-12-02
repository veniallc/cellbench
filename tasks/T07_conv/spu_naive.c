/* builder proof: scalar 3x3 valid conv. DMA uses the enclosing 16-byte block. */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>
enum { MAXW = 2064 };
static float rows[3][MAXW] __attribute__((aligned(128)));
static float wts[12] __attribute__((aligned(16)));
static float outrow[MAXW] __attribute__((aligned(128)));
static unsigned char raw[MAXW * 4 + 32] __attribute__((aligned(16)));
static unsigned char edge[16] __attribute__((aligned(16)));
static void xfer(int put, void *ls, unsigned long long ea, unsigned int size) {
  unsigned char *p = ls;
  while (size) {
    unsigned int n = size > 16384u ? 16384u : size;
    if (put) mfc_put(p, ea, n, 1, 0, 0);
    else mfc_get(p, ea, n, 1, 0, 0);
    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();
    p += n; ea += n; size -= n;
  }
}
static void get_span(void *dst, unsigned long long ea, unsigned int bytes) {
  unsigned long long base = ea & ~15ull;
  unsigned int skip = (unsigned int)(ea - base);
  unsigned int need = (bytes + skip + 15u) & ~15u;
  xfer(0, raw, base, need);
  __builtin_memcpy(dst, raw + skip, bytes);
}
static void put_row(const float *src, unsigned long long ea, unsigned int nfloat) {
  unsigned int bytes = (nfloat * 4u + 15u) & ~15u;
  static unsigned char raw[MAXW * 4 + 16] __attribute__((aligned(16)));
  __builtin_memset(raw, 0, bytes);
  __builtin_memcpy(raw, src, nfloat * 4u);
  xfer(1, raw, ea, bytes);
}
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t H = c->m, W = c->n;
  uint64_t oh = H >= 2 ? H - 2 : 0, ow = W >= 2 ? W - 2 : 0;
  uint64_t rb, rc, row, j;
  unsigned int i;
  cb_slice(oh, c->spe_index, c->spe_count, &rb, &rc);
  get_span(wts, c->ea_in[1], 36);
  for (row = 0; row < rc; row++) {
    uint64_t irow = rb + row;
    for (i = 0; i < 3; i++)
      get_span(rows[i], c->ea_in[0] + (irow + i) * W * 4ull, (unsigned int)(W * 4ull));
    for (j = 0; j < ow; j++) {
      float acc = 0.f;
      int di, dj;
      for (di = 0; di < 3; di++)
        for (dj = 0; dj < 3; dj++)
          acc += wts[di * 3 + dj] * rows[di][j + dj];
      outrow[j] = acc;
    }
    put_row(outrow, c->ea_out[0] + irow * (((ow + 3ull) & ~3ull) * 4ull), (unsigned int)ow);
  }
  return 0;
}
