/* builder-tuned: double-buffered DMA, spu_madd, all SPEs. Not a contestant result. */
#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

#define CHUNK 4096u
static unsigned char xbuf[2][CHUNK * 4] __attribute__((aligned(128)));
static unsigned char ybuf[2][CHUNK * 4] __attribute__((aligned(128)));
static unsigned char obuf[2][CHUNK * 4] __attribute__((aligned(128)));

static void wait_tag(unsigned int tag) {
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
static void compute(unsigned char *x, unsigned char *y, unsigned char *o, unsigned int nfloat, float a) {
  vector float va = spu_splats(a);
  unsigned int i = 0;
  for (; i + 4 <= nfloat; i += 4) {
    vector float vx = *(vector float *)(x + i * 4u);
    vector float vy = *(vector float *)(y + i * 4u);
    vector float vo = spu_madd(va, vx, vy);
    *(vector float *)(o + i * 4u) = vo;
  }
  for (; i < nfloat; i++) {
    float xf, yf, of;
    __builtin_memcpy(&xf, x + i * 4u, 4);
    __builtin_memcpy(&yf, y + i * 4u, 4);
    of = a * xf + yf;
    __builtin_memcpy(o + i * 4u, &of, 4);
  }
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count, done = 0;
  float a = c->fparam[0];
  unsigned long long xea, yea, oea;
  int phase = 0, have = 0;
  unsigned int prev_bytes = 0;
  owned(c, &begin, &count);
  xea = c->ea_in[0] + begin * 4ull;
  yea = c->ea_in[1] + begin * 4ull;
  oea = c->ea_out[0] + begin * 4ull;
  while (done < count || have) {
    unsigned int bytes = 0;
    int cur = phase & 1;
    if (done < count && (count - done) >= 4) {
      uint64_t left = count - done;
      bytes = (unsigned int)(left * 4ull);
      if (bytes > CHUNK * 4u) bytes = CHUNK * 4u;
      bytes &= ~15u;
      mfc_get(xbuf[cur], xea, bytes, (unsigned int)(cur + 1), 0, 0);
      mfc_get(ybuf[cur], yea, bytes, (unsigned int)(cur + 1), 0, 0);
    }
    if (have) {
      int prev = (phase ^ 1) & 1;
      wait_tag((unsigned int)(prev + 1));
      compute(xbuf[prev], ybuf[prev], obuf[prev], prev_bytes / 4u, a);
      mfc_put(obuf[prev], oea - prev_bytes, prev_bytes, (unsigned int)(prev + 1), 0, 0);
      wait_tag((unsigned int)(prev + 1));
      have = 0;
    }
    if (bytes) {
      done += bytes / 4u;
      xea += bytes; yea += bytes; oea += bytes;
      prev_bytes = bytes;
      have = 1;
      phase ^= 1;
    } else if (done < count) {
      float x[4], y[4], o[4];
      unsigned int t;
      mfc_get(x, xea, 16, 3, 0, 0);
      mfc_get(y, yea, 16, 3, 0, 0);
      wait_tag(3);
      for (t = 0; t < 4; t++) o[t] = a * x[t] + y[t];
      mfc_put(o, oea, 16, 3, 0, 0);
      wait_tag(3);
      break;
    }
  }
  return 0;
}
