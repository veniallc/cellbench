#include "cb_kernel.h"
#include "cb_dma.h"
#include <stdint.h>
enum { TILE = 256 };
static float h[64] __attribute__((aligned(16)));
static float xw[TILE + 64] __attribute__((aligned(128)));
static float yw[TILE] __attribute__((aligned(128)));
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t n = c->n, begin, count, done, vb, vc;
  cb_slice(n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  begin = vb * 4ull;
  count = vc * 4ull;
  if (c->spe_index + 1u == c->spe_count) count += n & 3ull;
  cb_span_get(h, c->ea_in[1], 256);
  for (done = 0; done < count; ) {
    uint64_t tile = count - done;
    uint64_t i, t;
    if (tile > TILE) tile = TILE;
    cb_span_get(xw, c->ea_in[0] + (begin + done) * 4ull, (unsigned int)((tile + 63) * 4ull));
    for (i = 0; i < tile; i++) {
      float acc = 0.f;
      for (t = 0; t < 64; t++) acc += h[t] * xw[i + t];
      yw[i] = acc;
    }
    cb_span_put(yw, c->ea_out[0] + (begin + done) * 4ull, (unsigned int)(tile * 4ull));
    done += tile;
  }
  return 0;
}
