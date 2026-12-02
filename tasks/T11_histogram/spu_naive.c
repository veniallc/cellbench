#include "cb_kernel.h"
#include "cb_dma.h"
#include <stdint.h>
static unsigned char buf[16384] __attribute__((aligned(128)));
static uint32_t hist[256] __attribute__((aligned(16)));
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t vb, vc, begin, count, i;
  unsigned b;
  cb_slice(c->n / 16ull, c->spe_index, c->spe_count, &vb, &vc);
  begin = vb * 16ull;
  count = vc * 16ull;
  if (c->spe_index + 1u == c->spe_count) count += c->n & 15ull;
  for (b = 0; b < 256; b++) hist[b] = 0;
  for (i = 0; i < count; ) {
    uint64_t take = count - i;
    if (take > 16384) take = 16384;
    take &= ~15ull;
    if (take == 0) take = count - i;
    if (take < 16) {
      unsigned long long ea = c->ea_in[0] + begin + i;
      unsigned long long base = ea & ~15ull;
      unsigned int skip = (unsigned int)(ea - base);
      cb_xfer(0, buf, base, 16);
      for (b = 0; b < (unsigned)take; b++) hist[buf[skip + b]]++;
      break;
    }
    cb_xfer(0, buf, c->ea_in[0] + begin + i, (unsigned int)take);
    for (b = 0; b < (unsigned)take; b++) hist[buf[b]]++;
    i += take;
  }
  cb_xfer(1, hist, c->ea_out[0] + (unsigned long long)c->spe_index * 256ull * 4ull, 1024);
  return 0;
}
