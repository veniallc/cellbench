/* builder C intrinsics baseline: 2-wide f64 dot, compiler dfma */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>
static double xb[1024] __attribute__((aligned(128)));
static double yb[1024] __attribute__((aligned(128)));
static void owned(const cb_ctrl_t *c, uint64_t *begin, uint64_t *count) {
  uint64_t vb, vc;
  cb_slice(c->n / 2ull, c->spe_index, c->spe_count, &vb, &vc);
  *begin = vb * 2ull;
  *count = vc * 2ull;
  if (c->spe_index + 1u == c->spe_count) *count += c->n & 1ull;
}
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count, done = 0, xea, yea;
  double acc0 = 0.0, acc1 = 0.0, partial = 0.0;
  unsigned int nacc = 0;
  unsigned char slot[16] __attribute__((aligned(16)));
  unsigned int i;
  owned(c, &begin, &count);
  xea = c->ea_in[0] + begin * 8ull;
  yea = c->ea_in[1] + begin * 8ull;
  while (done + 1 < count) {
    unsigned int bytes = 8192, nd, k;
    if ((count - done) * 8ull < bytes) bytes = (unsigned int)((count - done) * 8ull) & ~15u;
    if (bytes < 16) break;
    mfc_get(xb, xea, bytes, 1, 0, 0);
    mfc_get(yb, yea, bytes, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    nd = bytes / 8u;
    for (k = 0; k + 1 < nd; k += 2) {
      acc0 += xb[k] * yb[k];
      acc1 += xb[k + 1] * yb[k + 1];
      nacc += 2;
      if (nacc >= 4096u) { partial += acc0 + acc1; acc0 = acc1 = 0.0; nacc = 0; }
    }
    xea += bytes; yea += bytes; done += nd;
  }
  if (done < count) {
    double x, y;
    mfc_get(&x, xea, 16, 1, 0, 0);
    mfc_get(&y, yea, 16, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    acc0 += x * y;
  }
  partial += acc0 + acc1;
  for (i = 0; i < 16; i++) slot[i] = 0;
  __builtin_memcpy(slot, &partial, 8);
  mfc_put(slot, c->ea_out[0] + (unsigned long long)c->spe_index * 16ull, 16, 2, 0, 0);
  mfc_write_tag_mask(4); mfc_read_tag_status_all();
  return 0;
}
