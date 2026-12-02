#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>

typedef double v2df __attribute__((vector_size(16)));
typedef unsigned char v16uc __attribute__((vector_size(16)));

/* Two independent pairs of 16 KiB buffers permit DMA/compute overlap. */
static unsigned char dx[2][16384] __attribute__((aligned(128)));
static unsigned char dy[2][16384] __attribute__((aligned(128)));

static const v16uc byte_masks[16] = {
  { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15},
  { 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16},
  { 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17},
  { 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18},
  { 4, 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19},
  { 5, 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20},
  { 6, 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21},
  { 7, 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22},
  { 8, 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23},
  { 9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24},
  {10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25},
  {11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26},
  {12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27},
  {13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28},
  {14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29},
  {15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30}
};

static inline __attribute__((always_inline)) v2df
load_shifted(const unsigned char *p, v16uc mask)
{
  const v16uc *q = (const v16uc *)p;
  return (v2df)spu_shuffle(q[0], q[1], mask);
}

/* A chunk is a short accumulation block (at most 2048 elements).  Eight
   independent double lanes keep both dependency chains and rounding error
   small. */
static inline __attribute__((always_inline)) double
dot_chunk(const unsigned char *x, const unsigned char *y, unsigned int n,
          unsigned int sx, unsigned int sy)
{
  v2df a0 = {0.0, 0.0}, a1 = {0.0, 0.0};
  v2df a2 = {0.0, 0.0}, a3 = {0.0, 0.0};
  unsigned int left = n;

  if ((sx | sy) == 0) {
    const v2df *px = (const v2df *)x;
    const v2df *py = (const v2df *)y;
    while (left >= 8) {
      a0 = spu_madd(px[0], py[0], a0);
      a1 = spu_madd(px[1], py[1], a1);
      a2 = spu_madd(px[2], py[2], a2);
      a3 = spu_madd(px[3], py[3], a3);
      px += 4;
      py += 4;
      left -= 8;
    }
    if (left >= 2) { a0 = spu_madd(px[0], py[0], a0); ++px; ++py; left -= 2; }
    if (left >= 2) { a1 = spu_madd(px[0], py[0], a1); ++px; ++py; left -= 2; }
    if (left >= 2) { a2 = spu_madd(px[0], py[0], a2); ++px; ++py; left -= 2; }
    if (left) {
      union { v2df v; double d[2]; } aa, xx, yy;
      aa.v = a0; xx.v = px[0]; yy.v = py[0];
      aa.d[0] += xx.d[0] * yy.d[0];
      a0 = aa.v;
    }
  } else {
    const v16uc mx = byte_masks[sx];
    const v16uc my = byte_masks[sy];
    const unsigned char *px = x;
    const unsigned char *py = y;
    while (left >= 8) {
      const v16uc *qx = (const v16uc *)px;
      const v16uc *qy = (const v16uc *)py;
      v16uc x0 = qx[0], x1 = qx[1], x2 = qx[2], x3 = qx[3], x4 = qx[4];
      v16uc y0 = qy[0], y1 = qy[1], y2 = qy[2], y3 = qy[3], y4 = qy[4];
      v2df xv0 = (v2df)spu_shuffle(x0, x1, mx);
      v2df xv1 = (v2df)spu_shuffle(x1, x2, mx);
      v2df xv2 = (v2df)spu_shuffle(x2, x3, mx);
      v2df xv3 = (v2df)spu_shuffle(x3, x4, mx);
      v2df yv0 = (v2df)spu_shuffle(y0, y1, my);
      v2df yv1 = (v2df)spu_shuffle(y1, y2, my);
      v2df yv2 = (v2df)spu_shuffle(y2, y3, my);
      v2df yv3 = (v2df)spu_shuffle(y3, y4, my);
      a0 = spu_madd(xv0, yv0, a0);
      a1 = spu_madd(xv1, yv1, a1);
      a2 = spu_madd(xv2, yv2, a2);
      a3 = spu_madd(xv3, yv3, a3);
      px += 64;
      py += 64;
      left -= 8;
    }
    if (left >= 2) {
      a0 = spu_madd(load_shifted(px, mx), load_shifted(py, my), a0);
      px += 16; py += 16; left -= 2;
    }
    if (left >= 2) {
      a1 = spu_madd(load_shifted(px, mx), load_shifted(py, my), a1);
      px += 16; py += 16; left -= 2;
    }
    if (left >= 2) {
      a2 = spu_madd(load_shifted(px, mx), load_shifted(py, my), a2);
      px += 16; py += 16; left -= 2;
    }
    if (left) {
      union { v2df v; double d[2]; } aa, xx, yy;
      aa.v = a0; xx.v = load_shifted(px, mx); yy.v = load_shifted(py, my);
      aa.d[0] += xx.d[0] * yy.d[0];
      a0 = aa.v;
    }
  }

  {
    v2df s = (a0 + a1) + (a2 + a3);
    union { v2df v; double d[2]; } u;
    u.v = s;
    return u.d[0] + u.d[1];
  }
}

int cb_kernel(const cb_ctrl_t *c)
{
  uint64_t begin, count;
  uint64_t xaddr, yaddr, xbase, ybase;
  unsigned int sx, sy, capx, capy, cap;
  uint64_t chunks, idx;
  unsigned int last;
  double blocks[256];
  unsigned int nblocks = 0;
  double result = 0.0;

  cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
  xaddr = c->ea_in[0] + begin * 8;
  yaddr = c->ea_in[1] + begin * 8;
  xbase = xaddr & ~15ull;
  ybase = yaddr & ~15ull;
  sx = (unsigned int)(xaddr - xbase);
  sy = (unsigned int)(yaddr - ybase);
  capx = (16384u - sx) / 8u;
  capy = (16384u - sy) / 8u;
  cap = capx < capy ? capx : capy;

  chunks = count ? (count + cap - 1) / cap : 0;
  last = chunks ? (unsigned int)(count - (chunks - 1) * cap) : 0;

  if (chunks) {
    unsigned int n0 = chunks == 1 ? last : cap;
    unsigned int bx = (n0 * 8u + sx + 15u) & ~15u;
    unsigned int by = (n0 * 8u + sy + 15u) & ~15u;
    mfc_get(dx[0], xbase, bx, 0, 0, 0);
    mfc_get(dy[0], ybase, by, 0, 0, 0);
    if (chunks > 1) {
      mfc_get(dx[1], xbase + 16384ull, 16384, 1, 0, 0);
      mfc_get(dy[1], ybase + 16384ull, 16384, 1, 0, 0);
    }
  }

  for (idx = 0; idx < chunks; ++idx) {
    unsigned int slot = (unsigned int)idx & 1u;
    unsigned int n = idx + 1 == chunks ? last : cap;
    uint64_t next = idx + 2;
    double s;

    mfc_write_tag_mask(1u << slot);
    mfc_read_tag_status_all();
    s = dot_chunk(dx[slot] + sx, dy[slot] + sy, n, sx, sy);
    blocks[nblocks++] = s;

    if (next < chunks) {
      unsigned int nn = next + 1 == chunks ? last : cap;
      unsigned int bx = (nn * 8u + sx + 15u) & ~15u;
      unsigned int by = (nn * 8u + sy + 15u) & ~15u;
      uint64_t off = next << 14;
      mfc_get(dx[slot], xbase + off, bx, slot, 0, 0);
      mfc_get(dy[slot], ybase + off, by, slot, 0, 0);
    }
  }

  /* Pairwise reduction of the short-block sums. */
  if (nblocks) {
    unsigned int width;
    for (width = 1; width < nblocks; width <<= 1) {
      unsigned int i;
      for (i = 0; i + width < nblocks; i += width << 1)
        blocks[i] += blocks[i + width];
    }
    result = blocks[0];
  }

  {
    struct { double value; uint64_t zero; } out __attribute__((aligned(16)));
    uint64_t ea = c->ea_out[0] + (uint64_t)c->spe_index * 16;
    unsigned int skip = (unsigned int)(ea & 15ull);
    out.value = result;
    out.zero = 0;
    if (!skip) {
      mfc_put(&out, ea, 16, 0, 0, 0);
    } else {
      unsigned char tmp[32] __attribute__((aligned(16)));
      uint64_t base = ea & ~15ull;
      mfc_get(tmp, base, 32, 0, 0, 0);
      mfc_write_tag_mask(1);
      mfc_read_tag_status_all();
      __builtin_memcpy(tmp + skip, &out, 16);
      mfc_put(tmp, base, 32, 0, 0, 0);
    }
    mfc_write_tag_mask(1);
    mfc_read_tag_status_all();
  }
  return 0;
}
