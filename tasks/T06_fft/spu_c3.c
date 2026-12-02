/* C attempt 3: twiddle table plus double-buffered batch DMA */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <math.h>
#include <stdint.h>
enum { MAXN = 8192 };
static float buf[2][MAXN * 2] __attribute__((aligned(128)));
static float tw[MAXN] __attribute__((aligned(128)));
static unsigned twN;
static void issue(int put, void *ls, unsigned long long ea, unsigned int size, unsigned tag) {
  unsigned char *p = ls;
  while (size) {
    unsigned int n = size > 16384u ? 16384u : size;
    if (put) mfc_put(p, ea, n, tag, 0, 0);
    else mfc_get(p, ea, n, tag, 0, 0);
    p += n; ea += n; size -= n;
  }
}
static void wait_tag(unsigned tag) {
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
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
static void fft_buf(float *a, unsigned n) {
  unsigned len, i, j = 0;
  for (i = 1; i < n; i++) {
    unsigned bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      float tr = a[2 * i], ti = a[2 * i + 1];
      a[2 * i] = a[2 * j]; a[2 * i + 1] = a[2 * j + 1];
      a[2 * j] = tr; a[2 * j + 1] = ti;
    }
  }
  for (len = 2; len <= n; len <<= 1) {
    unsigned half = len >> 1, step = n / len, k;
    for (i = 0; i < n; i += len) {
      for (k = 0; k < half; k++) {
        unsigned i0 = i + k, i1 = i0 + half;
        float wr = tw[2 * k * step], wi = tw[2 * k * step + 1];
        float ur = a[2 * i0], ui = a[2 * i0 + 1];
        float vr = a[2 * i1] * wr - a[2 * i1 + 1] * wi;
        float vi = a[2 * i1] * wi + a[2 * i1 + 1] * wr;
        a[2 * i0] = ur + vr; a[2 * i0 + 1] = ui + vi;
        a[2 * i1] = ur - vr; a[2 * i1 + 1] = ui - vi;
      }
    }
  }
}
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t N = c->n, B = c->m, begin, count, b;
  unsigned bytes = (unsigned)(N * 8ull);
  cb_slice(B, c->spe_index, c->spe_count, &begin, &count);
  if (!count) return 0;
  ensure_tw((unsigned)N);
  issue(0, buf[0], c->ea_in[0] + begin * N * 8ull, bytes, 1);
  for (b = 0; b < count; b++) {
    unsigned slot = (unsigned)(b & 1);
    unsigned tag = slot + 1;
    wait_tag(tag);
    if (b + 1 < count) {
      unsigned nslot = slot ^ 1;
      issue(0, buf[nslot], c->ea_in[0] + (begin + b + 1) * N * 8ull, bytes, nslot + 1);
    }
    fft_buf(buf[slot], (unsigned)N);
    issue(1, buf[slot], c->ea_out[0] + (begin + b) * N * 8ull, bytes, tag);
    wait_tag(tag);
  }
  return 0;
}
