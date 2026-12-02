#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

typedef __vector float v4f;
typedef __vector unsigned char v16u8;

#define MAX_FAST_W     2048u
#define MAX_BATCH_ROWS 64u
#define IN_SLOT_BYTES  33024u /* 258 * 128: 112 align + 32800 max DMA + 64 overhang */
#define OUT_SLOT_BYTES 32896u /* 257 * 128: 112 align + 32768 max DMA */
#define FALLBACK_TILE  2044u  /* multiple of 4, input tile <= 2046 floats */

static unsigned char in_buf[3][IN_SLOT_BYTES] __attribute__((aligned(128)));
static unsigned char out_buf[2][OUT_SLOT_BYTES] __attribute__((aligned(128)));
static unsigned char w_buf[256] __attribute__((aligned(128)));

static const v16u8 SHUF_PAT[4] = {
  {  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15 },
  {  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19 },
  {  8,  9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23 },
  { 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27 }
};

static inline void dma_get_async(void *ls, uint64_t ea, uint32_t bytes, uint32_t tag) {
  unsigned char *p = (unsigned char *)ls;
  while (bytes > 0u) {
    uint32_t chunk = bytes > 16384u ? 16384u : bytes;
    mfc_get(p, ea, chunk, tag, 0, 0);
    p += chunk;
    ea += chunk;
    bytes -= chunk;
  }
}

static inline void dma_put_async(void *ls, uint64_t ea, uint32_t bytes, uint32_t tag) {
  unsigned char *p = (unsigned char *)ls;
  while (bytes > 0u) {
    uint32_t chunk = bytes > 16384u ? 16384u : bytes;
    mfc_put(p, ea, chunk, tag, 0, 0);
    p += chunk;
    ea += chunk;
    bytes -= chunk;
  }
}

static inline unsigned char *dma_get_span_async(unsigned char *slot_buf,
                                                uint64_t ea_start,
                                                uint32_t live_bytes,
                                                uint32_t tag) {
  uint64_t ea_base = ea_start & ~15ULL;
  uint32_t lead_skip = (uint32_t)(ea_start - ea_base);
  uint32_t xfer_bytes = (live_bytes + lead_skip + 15u) & ~15u;
  uint32_t ea_off128 = (uint32_t)(ea_base & 112ULL);
  unsigned char *ls_base = slot_buf + ea_off128;
  dma_get_async(ls_base, ea_base, xfer_bytes, tag);
  return ls_base + lead_skip;
}

static inline void dma_wait_mask(uint32_t mask) {
  mfc_write_tag_mask(mask);
  mfc_read_tag_status_all();
}

static __attribute__((noinline)) void conv4(const unsigned char * const *in_rows,
                                            unsigned char *out_base,
                                            uint32_t stride,
                                            const v4f *w) {
  const v4f w0 = w[0], w1 = w[1], w2 = w[2];
  const v4f w3 = w[3], w4 = w[4], w5 = w[5];
  const v4f w6 = w[6], w7 = w[7], w8 = w[8];
  const v16u8 s1 = SHUF_PAT[1];
  const v16u8 s2 = SHUF_PAT[2];

  uintptr_t a0_addr = (uintptr_t)in_rows[0];
  uintptr_t a1_addr = (uintptr_t)in_rows[1];
  uintptr_t a2_addr = (uintptr_t)in_rows[2];
  uintptr_t a3_addr = (uintptr_t)in_rows[3];
  uintptr_t a4_addr = (uintptr_t)in_rows[4];
  uintptr_t a5_addr = (uintptr_t)in_rows[5];

  const v4f * restrict p0 = (const v4f *)(a0_addr & ~(uintptr_t)15u);
  const v4f * restrict p1 = (const v4f *)(a1_addr & ~(uintptr_t)15u);
  const v4f * restrict p2 = (const v4f *)(a2_addr & ~(uintptr_t)15u);
  const v4f * restrict p3 = (const v4f *)(a3_addr & ~(uintptr_t)15u);
  const v4f * restrict p4 = (const v4f *)(a4_addr & ~(uintptr_t)15u);
  const v4f * restrict p5 = (const v4f *)(a5_addr & ~(uintptr_t)15u);

  const v16u8 pat0 = SHUF_PAT[(a0_addr & 15u) >> 2];
  const v16u8 pat1 = SHUF_PAT[(a1_addr & 15u) >> 2];
  const v16u8 pat2 = SHUF_PAT[(a2_addr & 15u) >> 2];
  const v16u8 pat3 = SHUF_PAT[(a3_addr & 15u) >> 2];
  const v16u8 pat4 = SHUF_PAT[(a4_addr & 15u) >> 2];
  const v16u8 pat5 = SHUF_PAT[(a5_addr & 15u) >> 2];

  v4f q0 = p0[1], c0 = spu_shuffle(p0[0], q0, pat0);
  v4f q1 = p1[1], c1 = spu_shuffle(p1[0], q1, pat1);
  v4f q2 = p2[1], c2 = spu_shuffle(p2[0], q2, pat2);
  v4f q3 = p3[1], c3 = spu_shuffle(p3[0], q3, pat3);
  v4f q4 = p4[1], c4 = spu_shuffle(p4[0], q4, pat4);
  v4f q5 = p5[1], c5 = spu_shuffle(p5[0], q5, pat5);

  p0 += 2; p1 += 2; p2 += 2; p3 += 2; p4 += 2; p5 += 2;

  const uint32_t nvec = stride >> 2;
  const uint32_t nvec_even = nvec & ~1u;
  v4f * restrict o0 = (v4f *)out_base;
  v4f * restrict o1 = o0 + nvec;
  v4f * restrict o2 = o1 + nvec;
  v4f * restrict o3 = o2 + nvec;

  for (uint32_t j = 0; j < nvec_even; j += 2u) {
    v4f n0a = p0[j], n0b = p0[j + 1u];
    v4f n1a = p1[j], n1b = p1[j + 1u];
    v4f n2a = p2[j], n2b = p2[j + 1u];
    v4f n3a = p3[j], n3b = p3[j + 1u];
    v4f n4a = p4[j], n4b = p4[j + 1u];
    v4f n5a = p5[j], n5b = p5[j + 1u];

    v4f m0 = spu_shuffle(q0, n0a, pat0), x0 = spu_shuffle(n0a, n0b, pat0);
    v4f m1 = spu_shuffle(q1, n1a, pat1), x1 = spu_shuffle(n1a, n1b, pat1);
    v4f m2 = spu_shuffle(q2, n2a, pat2), x2 = spu_shuffle(n2a, n2b, pat2);
    v4f m3 = spu_shuffle(q3, n3a, pat3), x3 = spu_shuffle(n3a, n3b, pat3);
    v4f m4 = spu_shuffle(q4, n4a, pat4), x4 = spu_shuffle(n4a, n4b, pat4);
    v4f m5 = spu_shuffle(q5, n5a, pat5), x5 = spu_shuffle(n5a, n5b, pat5);

    q0 = n0b; q1 = n1b; q2 = n2b; q3 = n3b; q4 = n4b; q5 = n5b;

    v4f a0 = spu_mul(w0, c0);
    v4f b0 = spu_mul(w0, m0);
    v4f a1 = spu_mul(w0, c1);
    v4f b1 = spu_mul(w0, m1);
    v4f a2 = spu_mul(w0, c2);
    v4f b2 = spu_mul(w0, m2);
    v4f a3 = spu_mul(w0, c3);
    v4f b3 = spu_mul(w0, m3);

    v4f r0a1 = spu_shuffle(c0, m0, s1), r0b1 = spu_shuffle(m0, x0, s1);
    v4f r1a1 = spu_shuffle(c1, m1, s1), r1b1 = spu_shuffle(m1, x1, s1);
    v4f r2a1 = spu_shuffle(c2, m2, s1), r2b1 = spu_shuffle(m2, x2, s1);
    v4f r3a1 = spu_shuffle(c3, m3, s1), r3b1 = spu_shuffle(m3, x3, s1);

    a0 = spu_madd(w1, r0a1, a0);
    b0 = spu_madd(w1, r0b1, b0);
    a1 = spu_madd(w1, r1a1, a1);
    b1 = spu_madd(w1, r1b1, b1);
    a2 = spu_madd(w1, r2a1, a2);
    b2 = spu_madd(w1, r2b1, b2);
    a3 = spu_madd(w1, r3a1, a3);
    b3 = spu_madd(w1, r3b1, b3);

    v4f r0a2 = spu_shuffle(c0, m0, s2), r0b2 = spu_shuffle(m0, x0, s2);
    v4f r1a2 = spu_shuffle(c1, m1, s2), r1b2 = spu_shuffle(m1, x1, s2);
    v4f r2a2 = spu_shuffle(c2, m2, s2), r2b2 = spu_shuffle(m2, x2, s2);
    v4f r3a2 = spu_shuffle(c3, m3, s2), r3b2 = spu_shuffle(m3, x3, s2);

    a0 = spu_madd(w2, r0a2, a0);
    b0 = spu_madd(w2, r0b2, b0);
    a1 = spu_madd(w2, r1a2, a1);
    b1 = spu_madd(w2, r1b2, b1);
    a2 = spu_madd(w2, r2a2, a2);
    b2 = spu_madd(w2, r2b2, b2);
    a3 = spu_madd(w2, r3a2, a3);
    b3 = spu_madd(w2, r3b2, b3);

    a0 = spu_madd(w3, c1, a0);
    b0 = spu_madd(w3, m1, b0);
    a1 = spu_madd(w3, c2, a1);
    b1 = spu_madd(w3, m2, b1);
    a2 = spu_madd(w3, c3, a2);
    b2 = spu_madd(w3, m3, b2);
    a3 = spu_madd(w3, c4, a3);
    b3 = spu_madd(w3, m4, b3);

    v4f r4a1 = spu_shuffle(c4, m4, s1), r4b1 = spu_shuffle(m4, x4, s1);

    a0 = spu_madd(w4, r1a1, a0);
    b0 = spu_madd(w4, r1b1, b0);
    a1 = spu_madd(w4, r2a1, a1);
    b1 = spu_madd(w4, r2b1, b1);
    a2 = spu_madd(w4, r3a1, a2);
    b2 = spu_madd(w4, r3b1, b2);
    a3 = spu_madd(w4, r4a1, a3);
    b3 = spu_madd(w4, r4b1, b3);

    v4f r4a2 = spu_shuffle(c4, m4, s2), r4b2 = spu_shuffle(m4, x4, s2);

    a0 = spu_madd(w5, r1a2, a0);
    b0 = spu_madd(w5, r1b2, b0);
    a1 = spu_madd(w5, r2a2, a1);
    b1 = spu_madd(w5, r2b2, b1);
    a2 = spu_madd(w5, r3a2, a2);
    b2 = spu_madd(w5, r3b2, b2);
    a3 = spu_madd(w5, r4a2, a3);
    b3 = spu_madd(w5, r4b2, b3);

    a0 = spu_madd(w6, c2, a0);
    b0 = spu_madd(w6, m2, b0);
    a1 = spu_madd(w6, c3, a1);
    b1 = spu_madd(w6, m3, b1);
    a2 = spu_madd(w6, c4, a2);
    b2 = spu_madd(w6, m4, b2);
    a3 = spu_madd(w6, c5, a3);
    b3 = spu_madd(w6, m5, b3);

    v4f r5a1 = spu_shuffle(c5, m5, s1), r5b1 = spu_shuffle(m5, x5, s1);

    a0 = spu_madd(w7, r2a1, a0);
    b0 = spu_madd(w7, r2b1, b0);
    a1 = spu_madd(w7, r3a1, a1);
    b1 = spu_madd(w7, r3b1, b1);
    a2 = spu_madd(w7, r4a1, a2);
    b2 = spu_madd(w7, r4b1, b2);
    a3 = spu_madd(w7, r5a1, a3);
    b3 = spu_madd(w7, r5b1, b3);

    v4f r5a2 = spu_shuffle(c5, m5, s2), r5b2 = spu_shuffle(m5, x5, s2);

    a0 = spu_madd(w8, r2a2, a0);
    b0 = spu_madd(w8, r2b2, b0);
    a1 = spu_madd(w8, r3a2, a1);
    b1 = spu_madd(w8, r3b2, b1);
    a2 = spu_madd(w8, r4a2, a2);
    b2 = spu_madd(w8, r4b2, b2);
    a3 = spu_madd(w8, r5a2, a3);
    b3 = spu_madd(w8, r5b2, b3);

    o0[j] = a0; o0[j + 1u] = b0;
    o1[j] = a1; o1[j + 1u] = b1;
    o2[j] = a2; o2[j + 1u] = b2;
    o3[j] = a3; o3[j + 1u] = b3;

    c0 = x0; c1 = x1; c2 = x2; c3 = x3; c4 = x4; c5 = x5;
  }

  if (nvec & 1u) {
    uint32_t j = nvec_even;
    v4f m0 = spu_shuffle(q0, p0[j], pat0);
    v4f m1 = spu_shuffle(q1, p1[j], pat1);
    v4f m2 = spu_shuffle(q2, p2[j], pat2);
    v4f m3 = spu_shuffle(q3, p3[j], pat3);
    v4f m4 = spu_shuffle(q4, p4[j], pat4);
    v4f m5 = spu_shuffle(q5, p5[j], pat5);

    v4f r0a1 = spu_shuffle(c0, m0, s1), r0a2 = spu_shuffle(c0, m0, s2);
    v4f r1a1 = spu_shuffle(c1, m1, s1), r1a2 = spu_shuffle(c1, m1, s2);
    v4f r2a1 = spu_shuffle(c2, m2, s1), r2a2 = spu_shuffle(c2, m2, s2);
    v4f r3a1 = spu_shuffle(c3, m3, s1), r3a2 = spu_shuffle(c3, m3, s2);
    v4f r4a1 = spu_shuffle(c4, m4, s1), r4a2 = spu_shuffle(c4, m4, s2);
    v4f r5a1 = spu_shuffle(c5, m5, s1), r5a2 = spu_shuffle(c5, m5, s2);

    v4f a0 = spu_mul(w0, c0);
    v4f a1 = spu_mul(w0, c1);
    v4f a2 = spu_mul(w0, c2);
    v4f a3 = spu_mul(w0, c3);

    a0 = spu_madd(w1, r0a1, a0); a1 = spu_madd(w1, r1a1, a1);
    a2 = spu_madd(w1, r2a1, a2); a3 = spu_madd(w1, r3a1, a3);
    a0 = spu_madd(w2, r0a2, a0); a1 = spu_madd(w2, r1a2, a1);
    a2 = spu_madd(w2, r2a2, a2); a3 = spu_madd(w2, r3a2, a3);

    a0 = spu_madd(w3, c1, a0);   a1 = spu_madd(w3, c2, a1);
    a2 = spu_madd(w3, c3, a2);   a3 = spu_madd(w3, c4, a3);
    a0 = spu_madd(w4, r1a1, a0); a1 = spu_madd(w4, r2a1, a1);
    a2 = spu_madd(w4, r3a1, a2); a3 = spu_madd(w4, r4a1, a3);
    a0 = spu_madd(w5, r1a2, a0); a1 = spu_madd(w5, r2a2, a1);
    a2 = spu_madd(w5, r3a2, a2); a3 = spu_madd(w5, r4a2, a3);

    a0 = spu_madd(w6, c2, a0);   a1 = spu_madd(w6, c3, a1);
    a2 = spu_madd(w6, c4, a2);   a3 = spu_madd(w6, c5, a3);
    a0 = spu_madd(w7, r2a1, a0); a1 = spu_madd(w7, r3a1, a1);
    a2 = spu_madd(w7, r4a1, a2); a3 = spu_madd(w7, r5a1, a3);
    a0 = spu_madd(w8, r2a2, a0); a1 = spu_madd(w8, r3a2, a1);
    a2 = spu_madd(w8, r4a2, a2); a3 = spu_madd(w8, r5a2, a3);

    o0[j] = a0; o1[j] = a1; o2[j] = a2; o3[j] = a3;
  }
}

static __attribute__((noinline)) void conv1(const unsigned char *r0,
                                            const unsigned char *r1,
                                            const unsigned char *r2,
                                            unsigned char *out_base,
                                            uint32_t stride,
                                            const v4f *w) {
  const v4f w0 = w[0], w1 = w[1], w2 = w[2];
  const v4f w3 = w[3], w4 = w[4], w5 = w[5];
  const v4f w6 = w[6], w7 = w[7], w8 = w[8];
  const v16u8 s1 = SHUF_PAT[1];
  const v16u8 s2 = SHUF_PAT[2];

  uintptr_t a0_addr = (uintptr_t)r0;
  uintptr_t a1_addr = (uintptr_t)r1;
  uintptr_t a2_addr = (uintptr_t)r2;

  const v4f * restrict p0 = (const v4f *)(a0_addr & ~(uintptr_t)15u);
  const v4f * restrict p1 = (const v4f *)(a1_addr & ~(uintptr_t)15u);
  const v4f * restrict p2 = (const v4f *)(a2_addr & ~(uintptr_t)15u);

  const v16u8 pat0 = SHUF_PAT[(a0_addr & 15u) >> 2];
  const v16u8 pat1 = SHUF_PAT[(a1_addr & 15u) >> 2];
  const v16u8 pat2 = SHUF_PAT[(a2_addr & 15u) >> 2];

  v4f q0 = p0[1], c0 = spu_shuffle(p0[0], q0, pat0);
  v4f q1 = p1[1], c1 = spu_shuffle(p1[0], q1, pat1);
  v4f q2 = p2[1], c2 = spu_shuffle(p2[0], q2, pat2);

  p0 += 2; p1 += 2; p2 += 2;

  const uint32_t nvec = stride >> 2;
  const uint32_t nvec_even = nvec & ~1u;
  v4f * restrict o0 = (v4f *)out_base;

  for (uint32_t j = 0; j < nvec_even; j += 2u) {
    v4f n0a = p0[j], n0b = p0[j + 1u];
    v4f n1a = p1[j], n1b = p1[j + 1u];
    v4f n2a = p2[j], n2b = p2[j + 1u];

    v4f m0 = spu_shuffle(q0, n0a, pat0), x0 = spu_shuffle(n0a, n0b, pat0);
    v4f m1 = spu_shuffle(q1, n1a, pat1), x1 = spu_shuffle(n1a, n1b, pat1);
    v4f m2 = spu_shuffle(q2, n2a, pat2), x2 = spu_shuffle(n2a, n2b, pat2);

    q0 = n0b; q1 = n1b; q2 = n2b;

    v4f r0a1 = spu_shuffle(c0, m0, s1), r0b1 = spu_shuffle(m0, x0, s1);
    v4f r1a1 = spu_shuffle(c1, m1, s1), r1b1 = spu_shuffle(m1, x1, s1);
    v4f r2a1 = spu_shuffle(c2, m2, s1), r2b1 = spu_shuffle(m2, x2, s1);

    v4f r0a2 = spu_shuffle(c0, m0, s2), r0b2 = spu_shuffle(m0, x0, s2);
    v4f r1a2 = spu_shuffle(c1, m1, s2), r1b2 = spu_shuffle(m1, x1, s2);
    v4f r2a2 = spu_shuffle(c2, m2, s2), r2b2 = spu_shuffle(m2, x2, s2);

    v4f ar0 = spu_mul(w0, c0), br0 = spu_mul(w0, m0);
    v4f ar1 = spu_mul(w3, c1), br1 = spu_mul(w3, m1);
    v4f ar2 = spu_mul(w6, c2), br2 = spu_mul(w6, m2);

    ar0 = spu_madd(w1, r0a1, ar0); br0 = spu_madd(w1, r0b1, br0);
    ar1 = spu_madd(w4, r1a1, ar1); br1 = spu_madd(w4, r1b1, br1);
    ar2 = spu_madd(w7, r2a1, ar2); br2 = spu_madd(w7, r2b1, br2);

    ar0 = spu_madd(w2, r0a2, ar0); br0 = spu_madd(w2, r0b2, br0);
    ar1 = spu_madd(w5, r1a2, ar1); br1 = spu_madd(w5, r1b2, br1);
    ar2 = spu_madd(w8, r2a2, ar2); br2 = spu_madd(w8, r2b2, br2);

    o0[j]      = spu_add(spu_add(ar0, ar1), ar2);
    o0[j + 1u] = spu_add(spu_add(br0, br1), br2);

    c0 = x0; c1 = x1; c2 = x2;
  }

  if (nvec & 1u) {
    uint32_t j = nvec_even;
    v4f m0 = spu_shuffle(q0, p0[j], pat0);
    v4f m1 = spu_shuffle(q1, p1[j], pat1);
    v4f m2 = spu_shuffle(q2, p2[j], pat2);

    v4f ar0 = spu_mul(w0, c0);
    v4f ar1 = spu_mul(w3, c1);
    v4f ar2 = spu_mul(w6, c2);

    ar0 = spu_madd(w1, spu_shuffle(c0, m0, s1), ar0);
    ar1 = spu_madd(w4, spu_shuffle(c1, m1, s1), ar1);
    ar2 = spu_madd(w7, spu_shuffle(c2, m2, s1), ar2);

    ar0 = spu_madd(w2, spu_shuffle(c0, m0, s2), ar0);
    ar1 = spu_madd(w5, spu_shuffle(c1, m1, s2), ar1);
    ar2 = spu_madd(w8, spu_shuffle(c2, m2, s2), ar2);

    o0[j] = spu_add(spu_add(ar0, ar1), ar2);
  }
}

static void run_wide_fallback(uint64_t ea_in0,
                              uint64_t ea_out0,
                              uint64_t W,
                              uint64_t stride,
                              uint64_t out_row_start,
                              uint64_t my_out_rows,
                              const v4f *vw) {
  unsigned char *row_slot[4] = {
    in_buf[0],
    in_buf[0] + 16384u,
    in_buf[1],
    in_buf[1] + 16384u
  };
  const uint64_t in_row_bytes = W * 4ULL;
  const uint64_t out_row_bytes = stride * 4ULL;

  for (uint64_t col0 = 0; col0 < stride; col0 += FALLBACK_TILE) {
    uint32_t tile_out_w = (uint32_t)((stride - col0 > FALLBACK_TILE)
                                         ? (uint64_t)FALLBACK_TILE
                                         : (stride - col0));
    uint32_t tile_out_bytes = tile_out_w * 4u;
    uint32_t tile_in_w = (uint32_t)((W - col0 > (uint64_t)tile_out_w + 2ULL)
                                        ? ((uint64_t)tile_out_w + 2ULL)
                                        : (W - col0));
    uint32_t tile_in_bytes = tile_in_w * 4u;

    unsigned char *ptrs[4];
    ptrs[0] = dma_get_span_async(row_slot[0],
                                 ea_in0 + out_row_start * in_row_bytes + col0 * 4ULL,
                                 tile_in_bytes, 0u);
    ptrs[1] = dma_get_span_async(row_slot[1],
                                 ea_in0 + (out_row_start + 1ULL) * in_row_bytes + col0 * 4ULL,
                                 tile_in_bytes, 1u);
    ptrs[2] = dma_get_span_async(row_slot[2],
                                 ea_in0 + (out_row_start + 2ULL) * in_row_bytes + col0 * 4ULL,
                                 tile_in_bytes, 2u);
    dma_wait_mask((1u << 0) | (1u << 1));

    uint32_t oslot = 0u;
    uint32_t out_busy[2] = { 0u, 0u };

    for (uint64_t r = 0; r < my_out_rows; ++r) {
      uint32_t s0 = (uint32_t)(r & 3u);
      uint32_t s1 = (uint32_t)((r + 1u) & 3u);
      uint32_t s2 = (uint32_t)((r + 2u) & 3u);
      uint32_t sn = (uint32_t)((r + 3u) & 3u);

      if (r + 1ULL < my_out_rows) {
        ptrs[sn] = dma_get_span_async(row_slot[sn],
                                      ea_in0 + (out_row_start + r + 3ULL) * in_row_bytes + col0 * 4ULL,
                                      tile_in_bytes, sn);
      }

      uint32_t wmask = (1u << s2) | (out_busy[oslot] ? (1u << (4u + oslot)) : 0u);
      dma_wait_mask(wmask);
      out_busy[oslot] = 0u;

      uint64_t out_ea = ea_out0 + (out_row_start + r) * out_row_bytes + col0 * 4ULL;
      unsigned char *ls_out = out_buf[oslot] + (uint32_t)(out_ea & 112ULL);

      conv1(ptrs[s0], ptrs[s1], ptrs[s2], ls_out, tile_out_w, vw);

      dma_put_async(ls_out, out_ea, tile_out_bytes, 4u + oslot);
      out_busy[oslot] = 1u;
      oslot ^= 1u;
    }

    uint32_t fmask = (out_busy[0] ? (1u << 4) : 0u) | (out_busy[1] ? (1u << 5) : 0u);
    if (fmask) dma_wait_mask(fmask);
  }
}

int cb_kernel(const cb_ctrl_t *c) {
  const uint64_t H = c->m;
  const uint64_t W = c->n;
  if (H < 3ULL || W < 3ULL || c->spe_count == 0u) return 0;

  uint64_t out_row_start = 0ULL, my_out_rows = 0ULL;
  cb_slice(H - 2ULL, c->spe_index, c->spe_count, &out_row_start, &my_out_rows);
  if (my_out_rows == 0ULL) return 0;

  const uint64_t ea_in0 = c->ea_in[0];
  const uint64_t ea_w = c->ea_in[1];
  const uint64_t ea_out0 = c->ea_out[0];
  const uint64_t stride = ((W - 2ULL) + 3ULL) & ~3ULL;

  /* Fetch 9 weights (36 bytes) via enclosing 16-byte aligned block */
  unsigned char *w_ptr = dma_get_span_async(w_buf, ea_w, 36u, 5u);

  if (W > MAX_FAST_W) {
    float w_scalar[9];
    v4f vw[9];
    dma_wait_mask(1u << 5);
    memcpy(w_scalar, w_ptr, 36u);
    for (uint32_t i = 0; i < 9u; ++i) vw[i] = spu_splats(w_scalar[i]);
    run_wide_fallback(ea_in0, ea_out0, W, stride, out_row_start, my_out_rows, vw);
    return 0;
  }

  const uint32_t in_row_bytes = (uint32_t)(W * 4ULL);
  const uint32_t out_row_bytes = (uint32_t)(stride * 4ULL);
  const uint32_t max_row_bytes = in_row_bytes > out_row_bytes ? in_row_bytes : out_row_bytes;

  uint32_t B = (32768u / max_row_bytes) & ~3u;
  if (B > MAX_BATCH_ROWS) B = MAX_BATCH_ROWS;

  unsigned char *slot_ptr[3];
  uint32_t slot_nrows[3];

  /* Prefetch initial 2 overlap rows into slot 2, and first batch into slot 0 */
  slot_nrows[2] = 2u;
  slot_ptr[2] = dma_get_span_async(in_buf[2],
                                   ea_in0 + out_row_start * (uint64_t)in_row_bytes,
                                   2u * in_row_bytes, 2u);

  uint32_t n0 = (uint32_t)(my_out_rows < (uint64_t)B ? my_out_rows : (uint64_t)B);
  slot_nrows[0] = n0;
  slot_ptr[0] = dma_get_span_async(in_buf[0],
                                   ea_in0 + (out_row_start + 2ULL) * (uint64_t)in_row_bytes,
                                   n0 * in_row_bytes, 0u);

  /* Wait for weights and initial 2 overlap rows */
  dma_wait_mask((1u << 5) | (1u << 2));

  float w_scalar[9];
  v4f vw[9];
  memcpy(w_scalar, w_ptr, 36u);
  for (uint32_t i = 0; i < 9u; ++i) vw[i] = spu_splats(w_scalar[i]);

  const unsigned char *in_rows[MAX_BATCH_ROWS + 2u];
  uint32_t prev_slot = 2u;
  uint32_t curr_slot = 0u;
  uint32_t oslot = 0u;
  uint32_t out_busy[2] = { 0u, 0u };
  uint64_t out_r = 0ULL;

  while (out_r < my_out_rows) {
    uint32_t cur_n = slot_nrows[curr_slot];
    uint64_t next_r = out_r + (uint64_t)cur_n;
    uint32_t next_slot = curr_slot + 1u;
    if (next_slot == 3u) next_slot = 0u;

    /* Prefetch next batch while computing current batch */
    if (next_r < my_out_rows) {
      uint64_t rem = my_out_rows - next_r;
      uint32_t next_n = (uint32_t)(rem < (uint64_t)B ? rem : (uint64_t)B);
      slot_nrows[next_slot] = next_n;
      slot_ptr[next_slot] = dma_get_span_async(
          in_buf[next_slot],
          ea_in0 + (out_row_start + 2ULL + next_r) * (uint64_t)in_row_bytes,
          next_n * in_row_bytes,
          next_slot);
    }

    /* Wait for current input batch and target output buffer */
    uint32_t wait_mask = (1u << curr_slot) | (out_busy[oslot] ? (1u << (3u + oslot)) : 0u);
    dma_wait_mask(wait_mask);
    out_busy[oslot] = 0u;

    /* Assemble row pointers: 2 overlap rows from prev_slot + cur_n new rows from curr_slot */
    in_rows[0] = slot_ptr[prev_slot] + (slot_nrows[prev_slot] - 2u) * in_row_bytes;
    in_rows[1] = slot_ptr[prev_slot] + (slot_nrows[prev_slot] - 1u) * in_row_bytes;
    unsigned char *cur_p = slot_ptr[curr_slot];
    for (uint32_t i = 0; i < cur_n; ++i) {
      in_rows[2u + i] = cur_p;
      cur_p += in_row_bytes;
    }

    uint64_t out_ea = ea_out0 + (out_row_start + out_r) * (uint64_t)out_row_bytes;
    unsigned char *ls_out = out_buf[oslot] + (uint32_t)(out_ea & 112ULL);

    uint32_t i = 0u;
    for (; i + 4u <= cur_n; i += 4u) {
      conv4(&in_rows[i], ls_out + i * out_row_bytes, (uint32_t)stride, vw);
    }
    for (; i < cur_n; ++i) {
      conv1(in_rows[i], in_rows[i + 1u], in_rows[i + 2u],
            ls_out + i * out_row_bytes, (uint32_t)stride, vw);
    }

    dma_put_async(ls_out, out_ea, cur_n * out_row_bytes, 3u + oslot);
    out_busy[oslot] = 1u;

    prev_slot = curr_slot;
    curr_slot = next_slot;
    oslot ^= 1u;
    out_r = next_r;
  }

  uint32_t final_mask = (out_busy[0] ? (1u << 3) : 0u) | (out_busy[1] ? (1u << 4) : 0u);
  if (final_mask) dma_wait_mask(final_mask);

  return 0;
}
