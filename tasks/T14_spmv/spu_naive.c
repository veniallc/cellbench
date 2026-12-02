#include "cb_kernel.h"
#include "cb_dma.h"
#include <stdint.h>
static float dot_row(const cb_ctrl_t *c, uint64_t row) {
  uint32_t pair[2], cols[32];
  float vals[32], acc = 0.f;
  uint32_t rp0, rp1, nnz, done;
  cb_span_get(pair, c->ea_in[0] + row * 4ull, 8);
  rp0 = pair[0];
  rp1 = pair[1];
  nnz = rp1 - rp0;
  for (done = 0; done < nnz; ) {
    uint32_t take = nnz - done, t;
    if (take > 32) take = 32;
    cb_span_get(cols, c->ea_in[1] + (unsigned long long)(rp0 + done) * 4ull, take * 4u);
    cb_span_get(vals, c->ea_in[2] + (unsigned long long)(rp0 + done) * 4ull, take * 4u);
    for (t = 0; t < take; t++) {
      float x;
      cb_span_get(&x, c->ea_in[3] + (unsigned long long)cols[t] * 4ull, 4);
      acc += vals[t] * x;
    }
    done += take;
  }
  return acc;
}
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t rows = c->n, vb, vc, begin, count, i;
  float acc[4] __attribute__((aligned(16)));
  cb_slice(rows / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  begin = vb * 4ull;
  count = vc * 4ull;
  if (c->spe_index + 1u == c->spe_count) count += rows & 3ull;
  i = 0;
  while (i + 4ull <= count) {
    acc[0] = dot_row(c, begin + i);
    acc[1] = dot_row(c, begin + i + 1ull);
    acc[2] = dot_row(c, begin + i + 2ull);
    acc[3] = dot_row(c, begin + i + 3ull);
    cb_xfer(1, acc, c->ea_out[0] + (begin + i) * 4ull, 16);
    i += 4ull;
  }
  if (i < count) {
    uint64_t g, left = count - i;
    unsigned long long ea = c->ea_out[0] + (begin + i) * 4ull;
    cb_xfer(0, acc, ea, 16);
    for (g = 0; g < left; g++) acc[g] = dot_row(c, begin + i + g);
    cb_xfer(1, acc, ea, 16);
  }
  return 0;
}
