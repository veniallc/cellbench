#include "cb_kernel.h"
#include "cb_dma.h"
#include <stdint.h>
static unsigned char row[16384] __attribute__((aligned(128)));
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t r = c->m, cols = c->n, vb, vc, begin, count, i, j;
  cb_slice(r / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  begin = vb * 4ull;
  count = vc * 4ull;
  if (c->spe_index + 1u == c->spe_count) count += r & 3ull;
  for (i = 0; i < count; i++) {
    uint64_t rr = begin + i, off = 0;
    while (off < cols) {
      uint64_t take = cols - off;
      if (take > 4096) take = 4096;
      cb_xfer(0, row, c->ea_in[0] + (rr * cols + off) * 4ull, (unsigned int)((take * 4ull + 15ull) & ~15ull));
      for (j = 0; j < take; j++) {
        float v;
        __builtin_memcpy(&v, row + j * 4u, 4);
        cb_span_put(&v, c->ea_out[0] + ((off + j) * r + rr) * 4ull, 4);
      }
      off += take;
    }
  }
  return 0;
}
