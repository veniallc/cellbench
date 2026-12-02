/* builder C intrinsics: 4-wide f32 panel SGEMM */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>
enum { KB = 32, MAXN = 1024 };
static float a_panel[KB] __attribute__((aligned(128)));
static float b_panel[KB * MAXN] __attribute__((aligned(128)));
static float crow[MAXN] __attribute__((aligned(128)));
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
    for (j = 0; j < cols; j++) crow[j] = 0.f;
    for (kk = 0; kk < k; kk += KB) {
      uint64_t kb = k - kk;
      if (kb > KB) kb = KB;
      xfer(0, a_panel, c->ea_in[0] + (i * k + kk) * 4ull, (unsigned int)((kb * 4ull + 15ull) & ~15ull));
      xfer(0, b_panel, c->ea_in[1] + kk * cols * 4ull, (unsigned int)((kb * cols * 4ull + 15ull) & ~15ull));
      for (j = 0; j + 4 <= cols; j += 4) {
        vec_float4 acc = (vec_float4){crow[j], crow[j + 1], crow[j + 2], crow[j + 3]};
        uint64_t t;
        for (t = 0; t < kb; t++) {
          vec_float4 bv = (vec_float4){b_panel[t * cols + j], b_panel[t * cols + j + 1],
                                       b_panel[t * cols + j + 2], b_panel[t * cols + j + 3]};
          acc = spu_madd(spu_splats(a_panel[t]), bv, acc);
        }
        crow[j] = spu_extract(acc, 0); crow[j + 1] = spu_extract(acc, 1);
        crow[j + 2] = spu_extract(acc, 2); crow[j + 3] = spu_extract(acc, 3);
      }
      for (; j < cols; j++) {
        float acc = crow[j];
        uint64_t t;
        for (t = 0; t < kb; t++) acc += a_panel[t] * b_panel[t * cols + j];
        crow[j] = acc;
      }
    }
    xfer(1, crow, c->ea_out[0] + i * cols * 4ull, (unsigned int)((cols * 4ull + 15ull) & ~15ull));
  }
  return 0;
}
