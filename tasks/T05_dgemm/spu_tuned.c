/* builder C intrinsics baseline: 2-wide f64 panel DGEMM */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>
enum { KB = 16, MAXN = 512 };
static double a_panel[KB] __attribute__((aligned(128)));
static double b_panel[KB * MAXN] __attribute__((aligned(128)));
static double crow[MAXN] __attribute__((aligned(128)));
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
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t m = c->m, cols = c->n, k = c->k, rb, rc, row;
  cb_slice(m, c->spe_index, c->spe_count, &rb, &rc);
  for (row = 0; row < rc; row++) {
    uint64_t i = rb + row, kk, j;
    for (j = 0; j < cols; j++) crow[j] = 0.0;
    for (kk = 0; kk < k; kk += KB) {
      uint64_t t, kb = k - kk;
      if (kb > KB) kb = KB;
      xfer(0, a_panel, c->ea_in[0] + (i * k + kk) * 8ull, (unsigned int)(kb * 8ull));
      xfer(0, b_panel, c->ea_in[1] + kk * cols * 8ull, (unsigned int)(kb * cols * 8ull));
      for (j = 0; j + 1 < cols; j += 2) {
        double a0 = crow[j], a1 = crow[j + 1];
        for (t = 0; t < kb; t++) {
          double av = a_panel[t];
          a0 += av * b_panel[t * cols + j];
          a1 += av * b_panel[t * cols + j + 1];
        }
        crow[j] = a0; crow[j + 1] = a1;
      }
    }
    xfer(1, crow, c->ea_out[0] + i * cols * 8ull, (unsigned int)(cols * 8ull));
  }
  return 0;
}
