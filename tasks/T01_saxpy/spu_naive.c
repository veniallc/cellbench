/* builder proof, not a contestant kernel: sync DMA, scalar */
#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>

static unsigned char xb[16384] __attribute__((aligned(128)));
static unsigned char yb[16384] __attribute__((aligned(128)));
static unsigned char ob[16384] __attribute__((aligned(128)));

static void xfer(int put, void *ls, unsigned long long ea, unsigned int size, unsigned int tag) {
  if (put) mfc_put(ls, ea, size, tag, 0, 0);
  else mfc_get(ls, ea, size, tag, 0, 0);
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
}

static void owned(const cb_ctrl_t *c, uint64_t *begin, uint64_t *count) {
  uint64_t vb, vc;
  cb_slice(c->n / 4ull, c->spe_index, c->spe_count, &vb, &vc);
  *begin = vb * 4ull;
  *count = vc * 4ull;
  if (c->spe_index + 1u == c->spe_count)
    *count += c->n & 3ull;
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count, done = 0;
  float a = c->fparam[0];
  unsigned long long xea, yea, oea;
  owned(c, &begin, &count);
  xea = c->ea_in[0] + begin * 4ull;
  yea = c->ea_in[1] + begin * 4ull;
  oea = c->ea_out[0] + begin * 4ull;
  while (done < count) {
    uint64_t left = count - done;
    unsigned int bytes, i, nfloat;
    if (left < 4) {
      float x[4], y[4], o[4];
      unsigned int t;
      xfer(0, x, xea, 16, 1);
      xfer(0, y, yea, 16, 1);
      for (t = 0; t < 4; t++) o[t] = a * x[t] + y[t];
      xfer(1, o, oea, 16, 2);
      break;
    }
    bytes = (unsigned int)(left * 4ull);
    if (bytes > 16384u) bytes = 16384u;
    bytes &= ~15u;
    xfer(0, xb, xea, bytes, 1);
    xfer(0, yb, yea, bytes, 1);
    nfloat = bytes / 4u;
    for (i = 0; i < nfloat; i++) {
      float x, y, o;
      __builtin_memcpy(&x, xb + i * 4u, 4);
      __builtin_memcpy(&y, yb + i * 4u, 4);
      o = a * x + y;
      __builtin_memcpy(ob + i * 4u, &o, 4);
    }
    xfer(1, ob, oea, bytes, 2);
    xea += bytes; yea += bytes; oea += bytes; done += nfloat;
  }
  return 0;
}
