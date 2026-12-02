/* C attempt 2: twiddle table in LS, 4-wide butterfly, sync DMA */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <math.h>
#include <stdint.h>
enum { MAXN = 8192 };
static float buf[MAXN * 2] __attribute__((aligned(128)));
static float tw[MAXN] __attribute__((aligned(128)));
static unsigned twN;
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
static void ensure_tw(unsigned n) {
  unsigned i;
  if (twN == n) return;
  for (i = 0; i < n / 2; i++) {
    float ang = -6.283185307179586f * (float)i / (float)n;
    tw[2 * i] = cosf(ang); tw[2 * i + 1] = sinf(ang);
  }
  twN = n;
}
static void fft_n(unsigned n) {
  unsigned len, i, j = 0;
  ensure_tw(n);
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
    unsigned half = len >> 1, step = n / len;
    for (i = 0; i < n; i += len) {
      unsigned k = 0;
      for (; k + 4 <= half; k += 4) {
        unsigned t;
        for (t = 0; t < 4; t++) {
          unsigned kk = k + t, i0 = i + kk, i1 = i0 + half;
          float wr = tw[2 * kk * step], wi = tw[2 * kk * step + 1];
          float ur = buf[2 * i0], ui = buf[2 * i0 + 1];
          float vr = buf[2 * i1] * wr - buf[2 * i1 + 1] * wi;
          float vi = buf[2 * i1] * wi + buf[2 * i1 + 1] * wr;
          buf[2 * i0] = ur + vr; buf[2 * i0 + 1] = ui + vi;
          buf[2 * i1] = ur - vr; buf[2 * i1 + 1] = ui - vi;
        }
      }
      for (; k < half; k++) {
        unsigned i0 = i + k, i1 = i0 + half;
        float wr = tw[2 * k * step], wi = tw[2 * k * step + 1];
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
    unsigned long long off = (begin + b) * N * 8ull;
    xfer(0, buf, c->ea_in[0] + off, bytes);
    fft_n((unsigned)N);
    xfer(1, buf, c->ea_out[0] + off, bytes);
  }
  return 0;
}
