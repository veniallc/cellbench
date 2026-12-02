/* builder proof: blocked f64 dot, sync DMA */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>
static unsigned char xb[16384] __attribute__((aligned(128)));
static unsigned char yb[16384] __attribute__((aligned(128)));
static void owned(const cb_ctrl_t *c, uint64_t *begin, uint64_t *count) {
  uint64_t vb, vc;
  cb_slice(c->n / 2ull, c->spe_index, c->spe_count, &vb, &vc);
  *begin = vb * 2ull;
  *count = vc * 2ull;
  if (c->spe_index + 1u == c->spe_count) *count += c->n & 1ull;
}
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count, done = 0;
  unsigned long long xea, yea;
  double partial = 0.0, block = 0.0;
  unsigned int in_block = 0;
  unsigned char slot[16] __attribute__((aligned(16)));
  unsigned int i;
  owned(c, &begin, &count);
  xea = c->ea_in[0] + begin * 8ull;
  yea = c->ea_in[1] + begin * 8ull;
  while (done < count) {
    uint64_t left = count - done;
    unsigned int bytes, nd, k;
    if (left < 2) {
      double x, y;
      mfc_get(&x, xea, 16, 1, 0, 0);
      mfc_get(&y, yea, 16, 1, 0, 0);
      mfc_write_tag_mask(2); mfc_read_tag_status_all();
      block += x * y;
      in_block++;
      break;
    }
    bytes = (unsigned int)(left * 8ull);
    if (bytes > 8192u) bytes = 8192u;
    bytes &= ~15u;
    mfc_get(xb, xea, bytes, 1, 0, 0);
    mfc_get(yb, yea, bytes, 1, 0, 0);
    mfc_write_tag_mask(2); mfc_read_tag_status_all();
    nd = bytes / 8u;
    for (k = 0; k < nd; k++) {
      double x, y;
      __builtin_memcpy(&x, xb + k * 8u, 8);
      __builtin_memcpy(&y, yb + k * 8u, 8);
      block += x * y;
      if (++in_block == 4096u) { partial += block; block = 0.0; in_block = 0; }
    }
    xea += bytes; yea += bytes; done += nd;
  }
  partial += block;
  for (i = 0; i < 16; i++) slot[i] = 0;
  __builtin_memcpy(slot, &partial, 8);
  mfc_put(slot, c->ea_out[0] + (unsigned long long)c->spe_index * 16ull, 16, 2, 0, 0);
  mfc_write_tag_mask(4); mfc_read_tag_status_all();
  return 0;
}
