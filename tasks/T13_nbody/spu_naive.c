#include "cb_kernel.h"
#include "cb_dma.h"
#include <math.h>
#include <stdint.h>
enum { NB_MAX = 8192 };
static float bodies[NB_MAX * 4] __attribute__((aligned(128)));
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t n = c->n, vb, vc, begin, count, i, j;
  cb_xfer(0, bodies, c->ea_in[0], (unsigned int)(n * 16ull));
  cb_slice(n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  begin = vb * 4ull;
  count = vc * 4ull;
  for (i = 0; i < count; i++) {
    uint64_t pi = begin + i;
    double xi = bodies[pi * 4], yi = bodies[pi * 4 + 1], zi = bodies[pi * 4 + 2];
    double ax = 0, ay = 0, az = 0;
    float out4[4] __attribute__((aligned(16)));
    for (j = 0; j < n; j++) {
      double dx, dy, dz, r2, inv, s;
      if (j == pi) continue;
      dx = (double)bodies[j * 4] - xi;
      dy = (double)bodies[j * 4 + 1] - yi;
      dz = (double)bodies[j * 4 + 2] - zi;
      r2 = dx * dx + dy * dy + dz * dz + 0.01;
      inv = 1.0 / sqrt(r2);
      s = (double)bodies[j * 4 + 3] * inv * inv * inv;
      ax += s * dx; ay += s * dy; az += s * dz;
    }
    out4[0] = (float)ax; out4[1] = (float)ay; out4[2] = (float)az; out4[3] = 0.f;
    cb_xfer(1, out4, c->ea_out[0] + pi * 16ull, 16);
  }
  return 0;
}
