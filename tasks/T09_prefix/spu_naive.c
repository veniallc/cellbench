#include "cb_kernel.h"
#include "cb_dma.h"
#include <stdint.h>
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t vb, vc, begin, count, i, off = 0;
  uint32_t sum = 0, mine, flag;
  uint32_t slot[4] __attribute__((aligned(16)));
  unsigned int s;
  cb_slice(c->n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  begin = vb * 4ull;
  count = vc * 4ull;
  if (c->spe_index + 1u == c->spe_count) count += c->n & 3ull;
  for (i = 0; i < count; ) {
    uint32_t tmp[1024];
    uint64_t nleft = count - i, take = nleft > 1024 ? 1024 : nleft, k;
    cb_span_get(tmp, c->ea_in[0] + (begin + i) * 4ull, (unsigned int)(take * 4ull));
    for (k = 0; k < take; k++) { sum += tmp[k]; tmp[k] = sum; }
    cb_span_put(tmp, c->ea_out[0] + (begin + i) * 4ull, (unsigned int)(take * 4ull));
    i += take;
  }
  mine = sum;
  slot[0] = mine; slot[1] = 1; slot[2] = 0; slot[3] = 0;
  cb_xfer(1, slot, c->ea_scratch + (unsigned long long)c->spe_index * 16ull, 16);
  for (s = 0; s < c->spe_count; s++) {
    do { cb_xfer(0, slot, c->ea_scratch + (unsigned long long)s * 16ull, 16); flag = slot[1]; } while (flag != 1u);
    if (s < c->spe_index) off += slot[0];
  }
  if (off) {
    for (i = 0; i < count; ) {
      uint32_t tmp[1024];
      uint64_t nleft = count - i, take = nleft > 1024 ? 1024 : nleft, k;
      cb_span_get(tmp, c->ea_out[0] + (begin + i) * 4ull, (unsigned int)(take * 4ull));
      for (k = 0; k < take; k++) tmp[k] += (uint32_t)off;
      cb_span_put(tmp, c->ea_out[0] + (begin + i) * 4ull, (unsigned int)(take * 4ull));
      i += take;
    }
  }
  return 0;
}
