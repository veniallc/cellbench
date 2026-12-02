/* builder proof: radix-2 DIT, one batch in LS, on-the-fly twiddles */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <math.h>
#include <stdint.h>
enum { MAXN = 8192 };
static float buf[MAXN * 2] __attribute__((aligned(128)));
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
static void fft_n(unsigned n) {
  unsigned len, i, j;
  j = 0;
  for (i = 1; i < n; i++) {
    unsigned bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      float tr = buf[2 * i], ti = buf[2 * i + 1];
      buf[2 * i] = buf[2 * j]; buf[2 * i + 1] = buf[2 * j + 1];
      buf[2 * j] = tr; buf[2 * j + 1] = ti;
    }
  }
  for (len = 2; len <= n; len <<= 1) {
    unsigned half = len >> 1;
    float ang = -6.283185307179586f / (float)len;
    for (i = 0; i < n; i += len) {
      unsigned k;
      for (k = 0; k < half; k++) {
        unsigned i0 = i + k, i1 = i0 + half;
        float wr = cosf(ang * (float)k), wi = sinf(ang * (float)k);
        float ur = buf[2 * i0], ui = buf[2 * i0 + 1];
        float vr = buf[2 * i1] * wr - buf[2 * i1 + 1] * wi;
        float vi = buf[2 * i1] * wi + buf[2 * i1 + 1] * wr;
        buf[2 * i0] = ur + vr; buf[2 * i0 + 1] = ui + vi;
        buf[2 * i1] = ur - vr; buf[2 * i1 + 1] = ui - vi;
      }
    }
  }
}
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t N = c->n, B = c->m, begin, count, b;
  unsigned bytes = (unsigned)(N * 8ull);
  cb_slice(B, c->spe_index, c->spe_count, &begin, &count);
  for (b = 0; b < count; b++) {
    unsigned long long ea = c->ea_in[0] + (begin + b) * N * 8ull;
    xfer(0, buf, ea, bytes);
    fft_n((unsigned)N);
    xfer(1, buf, c->ea_out[0] + (begin + b) * N * 8ull, bytes);
  }
  return 0;
}
