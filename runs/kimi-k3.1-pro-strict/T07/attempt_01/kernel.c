#include <stdint.h>
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include "cb_ctrl.h"

typedef vector float v4f;
typedef vector unsigned char v16uc;

/* A row occupies at most 8192 bytes.  The extra space supplies aligned
   guard quadwords for the sliding vector loads, including padded outputs. */
static unsigned char row_store[4][8256] __attribute__((aligned(128)));
static v4f out_store[2][512] __attribute__((aligned(128)));
static unsigned char weight_raw[48] __attribute__((aligned(16)));

typedef struct {
  v4f w0, w1, w2, w3, w4, w5, w6, w7, w8;
} Weights;

static inline void wait_tag(unsigned int tag)
{
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
}

static inline void fetch_row(uint32_t r, uint32_t width, uint64_t image,
                             unsigned char skips[4])
{
  const unsigned int slot = r & 3u;
  const uint64_t ea = image + (uint64_t)r * width * sizeof(float);
  const unsigned int skip = (unsigned int)ea & 15u;
  const unsigned int bytes = (width * 4u + skip + 15u) & ~15u;
  skips[slot] = (unsigned char)skip;
  mfc_get(row_store[slot], ea - skip, bytes, slot, 0, 0);
}

static inline __attribute__((always_inline)) v4f dot9(
    v4f x00, v4f x01, v4f x02,
    v4f x10, v4f x11, v4f x12,
    v4f x20, v4f x21, v4f x22, const Weights *w)
{
  /* Three independent accumulation chains hide most of the FMA latency. */
  v4f a = spu_madd(x10, w->w3, spu_mul(x00, w->w0));
  v4f b = spu_madd(x11, w->w4, spu_mul(x01, w->w1));
  v4f d = spu_madd(x12, w->w5, spu_mul(x02, w->w2));
  a = spu_madd(x20, w->w6, a);
  b = spu_madd(x21, w->w7, b);
  d = spu_madd(x22, w->w8, d);
  return spu_add(spu_add(a, b), d);
}

/* Fast path for the usual case in which all three input rows are aligned. */
static inline __attribute__((always_inline)) void conv_aligned(
    const unsigned char *r0, const unsigned char *r1,
    const unsigned char *r2, v4f *out, uint32_t nv, const Weights *w)
{
  const v16uc m4 = (v16uc){4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19};
  const v16uc m8 = (v16uc){8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23};
  const v4f *p0 = (const v4f *)(const void *)r0;
  const v4f *p1 = (const v4f *)(const void *)r1;
  const v4f *p2 = (const v4f *)(const void *)r2;
  v4f a0 = p0[0], b0 = p0[1];
  v4f a1 = p1[0], b1 = p1[1];
  v4f a2 = p2[0], b2 = p2[1];

#pragma GCC unroll 2
  for (uint32_t v = 0; v < nv; ++v) {
    const v4f x00 = a0;
    const v4f x01 = spu_shuffle(a0, b0, m4);
    const v4f x02 = spu_shuffle(a0, b0, m8);
    const v4f x10 = a1;
    const v4f x11 = spu_shuffle(a1, b1, m4);
    const v4f x12 = spu_shuffle(a1, b1, m8);
    const v4f x20 = a2;
    const v4f x21 = spu_shuffle(a2, b2, m4);
    const v4f x22 = spu_shuffle(a2, b2, m8);
    out[v] = dot9(x00,x01,x02,x10,x11,x12,x20,x21,x22,w);
    a0 = b0; b0 = p0[v + 2];
    a1 = b1; b1 = p1[v + 2];
    a2 = b2; b2 = p2[v + 2];
  }
}

static inline __attribute__((always_inline)) v16uc shuffle_mask(unsigned int s)
{
  const v16uc seq = (v16uc){0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};
  return spu_add(seq, spu_splats((unsigned char)s));
}

static inline __attribute__((always_inline)) void conv_generic(
    const unsigned char *r0, unsigned int s0,
    const unsigned char *r1, unsigned int s1,
    const unsigned char *r2, unsigned int s2,
    v4f *out, uint32_t nv, const Weights *w)
{
  const v16uc m00 = shuffle_mask(s0),     m01 = shuffle_mask(s0 + 4);
  const v16uc m02 = shuffle_mask(s0 == 12 ? 4 : s0 + 8);
  const v16uc m10 = shuffle_mask(s1),     m11 = shuffle_mask(s1 + 4);
  const v16uc m12 = shuffle_mask(s1 == 12 ? 4 : s1 + 8);
  const v16uc m20 = shuffle_mask(s2),     m21 = shuffle_mask(s2 + 4);
  const v16uc m22 = shuffle_mask(s2 == 12 ? 4 : s2 + 8);
  const v4f *p0 = (const v4f *)(const void *)r0;
  const v4f *p1 = (const v4f *)(const void *)r1;
  const v4f *p2 = (const v4f *)(const void *)r2;
  v4f a0 = p0[0], b0 = p0[1], c0 = p0[2];
  v4f a1 = p1[0], b1 = p1[1], c1 = p1[2];
  v4f a2 = p2[0], b2 = p2[1], c2 = p2[2];

#pragma GCC unroll 2
  for (uint32_t v = 0; v < nv; ++v) {
    const v4f x00 = spu_shuffle(a0, b0, m00);
    const v4f x01 = spu_shuffle(a0, b0, m01);
    const v4f x02 = s0 == 12 ? spu_shuffle(b0, c0, m02)
                             : spu_shuffle(a0, b0, m02);
    const v4f x10 = spu_shuffle(a1, b1, m10);
    const v4f x11 = spu_shuffle(a1, b1, m11);
    const v4f x12 = s1 == 12 ? spu_shuffle(b1, c1, m12)
                             : spu_shuffle(a1, b1, m12);
    const v4f x20 = spu_shuffle(a2, b2, m20);
    const v4f x21 = spu_shuffle(a2, b2, m21);
    const v4f x22 = s2 == 12 ? spu_shuffle(b2, c2, m22)
                             : spu_shuffle(a2, b2, m22);
    out[v] = dot9(x00,x01,x02,x10,x11,x12,x20,x21,x22,w);
    a0 = b0; b0 = c0; c0 = p0[v + 3];
    a1 = b1; b1 = c1; c1 = p1[v + 3];
    a2 = b2; b2 = c2; c2 = p2[v + 3];
  }
}

int cb_kernel(const cb_ctrl_t *c)
{
  const uint32_t width = (uint32_t)c->n;
  const uint32_t height = (uint32_t)c->m;
  const uint32_t out_h = height - 2u;
  const uint32_t out_w = width - 2u;
  const uint32_t stride = (out_w + 3u) & ~3u;
  const uint32_t nv = stride >> 2;
  const uint32_t nspe = c->spe_count;
  const uint32_t spe = c->spe_index;
  const uint32_t base = out_h / nspe;
  const uint32_t rem = out_h % nspe;
  const uint32_t count = base + (spe < rem ? 1u : 0u);
  const uint32_t first = spe * base + (spe < rem ? spe : rem);
  unsigned char skips[4] = {0,0,0,0};
  Weights w;

  if (count == 0)
    return 0;

  /* Fetch the enclosing quadword(s) for the possibly unaligned weights. */
  {
    const uint64_t ea = c->ea_in[1];
    const unsigned int skip = (unsigned int)ea & 15u;
    const unsigned int bytes = (36u + skip + 15u) & ~15u;
    mfc_get(weight_raw, ea - skip, bytes, 6, 0, 0);
    fetch_row(first, width, c->ea_in[0], skips);
    fetch_row(first + 1, width, c->ea_in[0], skips);
    fetch_row(first + 2, width, c->ea_in[0], skips);
    wait_tag(6);
    {
      const float *wp = (const float *)(const void *)(weight_raw + skip);
      w.w0 = spu_splats(wp[0]); w.w1 = spu_splats(wp[1]);
      w.w2 = spu_splats(wp[2]); w.w3 = spu_splats(wp[3]);
      w.w4 = spu_splats(wp[4]); w.w5 = spu_splats(wp[5]);
      w.w6 = spu_splats(wp[6]); w.w7 = spu_splats(wp[7]);
      w.w8 = spu_splats(wp[8]);
    }
  }

  wait_tag(first & 3u);
  wait_tag((first + 1u) & 3u);
  wait_tag((first + 2u) & 3u);

  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t r = first + i;
    const unsigned int parity = i & 1u;

    if (i != 0)
      wait_tag((r + 2u) & 3u);

    /* Keep the next row transfer in flight throughout this row's arithmetic. */
    if (i + 1u < count)
      fetch_row(r + 3u, width, c->ea_in[0], skips);

    if (i >= 2u)
      wait_tag(4u + parity);

    {
      const unsigned int s0 = skips[r & 3u];
      const unsigned int s1 = skips[(r + 1u) & 3u];
      const unsigned int s2 = skips[(r + 2u) & 3u];
      if ((s0 | s1 | s2) == 0) {
        conv_aligned(row_store[r & 3u], row_store[(r + 1u) & 3u],
                     row_store[(r + 2u) & 3u], out_store[parity], nv, &w);
      } else {
        conv_generic(row_store[r & 3u], s0,
                     row_store[(r + 1u) & 3u], s1,
                     row_store[(r + 2u) & 3u], s2,
                     out_store[parity], nv, &w);
      }
    }

    mfc_put(out_store[parity],
            c->ea_out[0] + (uint64_t)r * stride * sizeof(float),
            stride * 4u, 4u + parity, 0, 0);
  }

  wait_tag(4);
  wait_tag(5);
  return 0;
}
