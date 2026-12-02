#include "cb_kernel.h"
#include "cb_dma.h"
#include "cb_bs.h"
#include <math.h>
#include <stdint.h>
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t vb, vc, begin, count, i;
  float r = c->fparam[0], sig = c->fparam[1];
  cb_slice(c->n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  begin = vb * 4ull;
  count = vc * 4ull;
  if (c->spe_index + 1u == c->spe_count) count += c->n & 3ull;
  for (i = 0; i < count; ) {
    uint64_t take = count - i;
    float S[1024] __attribute__((aligned(16)));
    float K[1024] __attribute__((aligned(16)));
    float Tm[1024] __attribute__((aligned(16)));
    float C[1024] __attribute__((aligned(16)));
    float P[1024] __attribute__((aligned(16)));
    unsigned int bytes;
    uint64_t k;
    if (take > 1024) take = 1024;
    bytes = (unsigned int)(take * 4ull);
    cb_span_get(S, c->ea_in[0] + (begin + i) * 4ull, bytes);
    cb_span_get(K, c->ea_in[1] + (begin + i) * 4ull, bytes);
    cb_span_get(Tm, c->ea_in[2] + (begin + i) * 4ull, bytes);
    for (k = 0; k < take; k++) {
      float cval, pval;
      CB_BS_PRICE(S[k], K[k], Tm[k], r, sig, &cval, &pval, sqrtf, logf, expf, erff, 0.5f, 1.f, 0.f);
      C[k] = cval;
      P[k] = pval;
    }
    cb_span_put(C, c->ea_out[0] + (begin + i) * 4ull, bytes);
    cb_span_put(P, c->ea_out[1] + (begin + i) * 4ull, bytes);
    i += take;
  }
  return 0;
}
