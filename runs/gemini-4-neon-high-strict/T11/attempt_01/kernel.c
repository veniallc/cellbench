#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

typedef __vector unsigned char  v16u8;
typedef __vector unsigned short v8u16;
typedef __vector unsigned int   v4u32;

#define TAG_IN0 2u
#define TAG_IN1 3u
#define TAG_OUT 4u

/*
 * 2-byte pair histogram: 65,536 uint16_t counters = 8,192 quadwords (128 KiB).
 * Indexed as pair_hist[b0 * 32 + (b1 >> 3)], halfword lane (b1 & 7),
 * where (b0, b1) is a big-endian 16-bit pair (b0 << 8) | b1.
 * Invariant: always all-zero upon entry and exit of cb_kernel().
 */
static v8u16 pair_hist[8192] __attribute__((aligned(128)));

/* Double-buffered 16 KiB DMA input buffers (32 KiB total). */
static union {
  uint8_t u8[16384];
  v16u8   v16[1024];
} dma_buf[2] __attribute__((aligned(128)));

/* 4-way 1-byte histogram tables (4 KiB total); table 0 also holds final output. */
static union {
  uint32_t u32[4][256];
  v4u32    v4[4][64];
} hist_tab __attribute__((aligned(128)));

static inline uint64_t split_ea(uint64_t ea0, uint64_t n, uint32_t k, uint32_t nspe) {
  if (k == 0u) return ea0;
  if (k >= nspe) return ea0 + n;
  uint64_t base = n / (uint64_t)nspe;
  uint64_t rem  = n % (uint64_t)nspe;
  uint64_t off  = base * (uint64_t)k + (rem * (uint64_t)k) / (uint64_t)nspe;
  uint64_t pos  = (ea0 + off) & ~127ULL;
  if (pos < ea0) pos = ea0;
  return pos;
}

static inline uint32_t next_chunk_size(uint64_t ea, uint64_t rem) {
  uint32_t mis = (uint32_t)(ea & 127ULL);
  if (mis != 0u && rem > (uint64_t)(128u - mis)) {
    return 128u - mis;
  }
  return (rem > 16384ULL) ? 16384u : (uint32_t)rem;
}

static inline void count_quad_4tab(v16u8 q) {
  uint32_t w0 = spu_extract((v4u32)q, 0);
  uint32_t w1 = spu_extract((v4u32)q, 1);
  uint32_t w2 = spu_extract((v4u32)q, 2);
  uint32_t w3 = spu_extract((v4u32)q, 3);

  uint32_t *t0 = hist_tab.u32[0];
  uint32_t *t1 = hist_tab.u32[1];
  uint32_t *t2 = hist_tab.u32[2];
  uint32_t *t3 = hist_tab.u32[3];

  t0[w0 >> 24]++;
  t1[(w0 >> 16) & 0xFFu]++;
  t2[(w0 >> 8)  & 0xFFu]++;
  t3[w0 & 0xFFu]++;

  t0[w1 >> 24]++;
  t1[(w1 >> 16) & 0xFFu]++;
  t2[(w1 >> 8)  & 0xFFu]++;
  t3[w1 & 0xFFu]++;

  t0[w2 >> 24]++;
  t1[(w2 >> 16) & 0xFFu]++;
  t2[(w2 >> 8)  & 0xFFu]++;
  t3[w2 & 0xFFu]++;

  t0[w3 >> 24]++;
  t1[(w3 >> 16) & 0xFFu]++;
  t2[(w3 >> 8)  & 0xFFu]++;
  t3[w3 & 0xFFu]++;
}

/*
 * Fold pair_hist[256][32] into hist_tab.u32[0][0..255] and zero pair_hist
 * in a single streaming pass. Caller guarantees <= 65,535 pairs accumulated,
 * so every uint16_t row/column sum fits without overflow.
 */
static void __attribute__((noinline)) flush_and_zero_pair_hist(void) {
  const v8u16 vzero = spu_splats((unsigned short)0);
  v8u16 c0  = vzero, c1  = vzero, c2  = vzero, c3  = vzero;
  v8u16 c4  = vzero, c5  = vzero, c6  = vzero, c7  = vzero;
  v8u16 c8  = vzero, c9  = vzero, c10 = vzero, c11 = vzero;
  v8u16 c12 = vzero, c13 = vzero, c14 = vzero, c15 = vzero;
  v8u16 c16 = vzero, c17 = vzero, c18 = vzero, c19 = vzero;
  v8u16 c20 = vzero, c21 = vzero, c22 = vzero, c23 = vzero;
  v8u16 c24 = vzero, c25 = vzero, c26 = vzero, c27 = vzero;
  v8u16 c28 = vzero, c29 = vzero, c30 = vzero, c31 = vzero;

  v8u16 *row = pair_hist;
  for (uint32_t b0 = 0u; b0 < 256u; b0++, row += 32) {
    v8u16 rs0 = vzero, rs1 = vzero, rs2 = vzero, rs3 = vzero;
    v8u16 v;
#define ACC(j, cj, rs) do { \
      v = row[(j)]; \
      row[(j)] = vzero; \
      (cj) = spu_add((cj), v); \
      (rs) = spu_add((rs), v); \
    } while (0)
    ACC( 0, c0,  rs0); ACC( 1, c1,  rs1); ACC( 2, c2,  rs2); ACC( 3, c3,  rs3);
    ACC( 4, c4,  rs0); ACC( 5, c5,  rs1); ACC( 6, c6,  rs2); ACC( 7, c7,  rs3);
    ACC( 8, c8,  rs0); ACC( 9, c9,  rs1); ACC(10, c10, rs2); ACC(11, c11, rs3);
    ACC(12, c12, rs0); ACC(13, c13, rs1); ACC(14, c14, rs2); ACC(15, c15, rs3);
    ACC(16, c16, rs0); ACC(17, c17, rs1); ACC(18, c18, rs2); ACC(19, c19, rs3);
    ACC(20, c20, rs0); ACC(21, c21, rs1); ACC(22, c22, rs2); ACC(23, c23, rs3);
    ACC(24, c24, rs0); ACC(25, c25, rs1); ACC(26, c26, rs2); ACC(27, c27, rs3);
    ACC(28, c28, rs0); ACC(29, c29, rs1); ACC(30, c30, rs2); ACC(31, c31, rs3);
#undef ACC

    v8u16 rs = spu_add(spu_add(rs0, rs1), spu_add(rs2, rs3));
    v8u16 s1 = spu_add(rs, spu_rlqwbyte(rs, 8));
    v8u16 s2 = spu_add(s1, spu_rlqwbyte(s1, 4));
    v8u16 s3 = spu_add(s2, spu_rlqwbyte(s2, 2));
    hist_tab.u32[0][b0] += (uint32_t)spu_extract(s3, 0);
  }

  const v16u8 pat_lo = {
    0x80, 0x80, 0, 1,  0x80, 0x80, 2, 3,
    0x80, 0x80, 4, 5,  0x80, 0x80, 6, 7
  };
  const v16u8 pat_hi = {
    0x80, 0x80,  8,  9,  0x80, 0x80, 10, 11,
    0x80, 0x80, 12, 13,  0x80, 0x80, 14, 15
  };

#define FLUSH_COL(j, cj) do { \
    hist_tab.v4[0][2u * (j) + 0u] = spu_add(hist_tab.v4[0][2u * (j) + 0u], \
                                            (v4u32)spu_shuffle((cj), (cj), pat_lo)); \
    hist_tab.v4[0][2u * (j) + 1u] = spu_add(hist_tab.v4[0][2u * (j) + 1u], \
                                            (v4u32)spu_shuffle((cj), (cj), pat_hi)); \
  } while (0)
  FLUSH_COL( 0, c0);  FLUSH_COL( 1, c1);  FLUSH_COL( 2, c2);  FLUSH_COL( 3, c3);
  FLUSH_COL( 4, c4);  FLUSH_COL( 5, c5);  FLUSH_COL( 6, c6);  FLUSH_COL( 7, c7);
  FLUSH_COL( 8, c8);  FLUSH_COL( 9, c9);  FLUSH_COL(10, c10); FLUSH_COL(11, c11);
  FLUSH_COL(12, c12); FLUSH_COL(13, c13); FLUSH_COL(14, c14); FLUSH_COL(15, c15);
  FLUSH_COL(16, c16); FLUSH_COL(17, c17); FLUSH_COL(18, c18); FLUSH_COL(19, c19);
  FLUSH_COL(20, c20); FLUSH_COL(21, c21); FLUSH_COL(22, c22); FLUSH_COL(23, c23);
  FLUSH_COL(24, c24); FLUSH_COL(25, c25); FLUSH_COL(26, c26); FLUSH_COL(27, c27);
  FLUSH_COL(28, c28); FLUSH_COL(29, c29); FLUSH_COL(30, c30); FLUSH_COL(31, c31);
#undef FLUSH_COL
}

static void __attribute__((noinline)) process_vec_body(const v16u8 *restrict in,
                                                       uint32_t nvec,
                                                       uint32_t *pairs_in_table) {
  const v4u32 c15    = spu_splats(15u);
  const v4u32 c1fff0 = spu_splats(0x1FFF0u);
  const v8u16 c7     = spu_splats((unsigned short)7);
  const v8u16 lanes_0_7 = { 0, 1, 2, 3, 4, 5, 6, 7 };

  const v16u8 pat1  = { 0x80,  1, 0x80,  1, 0x80,  1, 0x80,  1, 0x80,  1, 0x80,  1, 0x80,  1, 0x80,  1 };
  const v16u8 pat3  = { 0x80,  3, 0x80,  3, 0x80,  3, 0x80,  3, 0x80,  3, 0x80,  3, 0x80,  3, 0x80,  3 };
  const v16u8 pat5  = { 0x80,  5, 0x80,  5, 0x80,  5, 0x80,  5, 0x80,  5, 0x80,  5, 0x80,  5, 0x80,  5 };
  const v16u8 pat7  = { 0x80,  7, 0x80,  7, 0x80,  7, 0x80,  7, 0x80,  7, 0x80,  7, 0x80,  7, 0x80,  7 };
  const v16u8 pat9  = { 0x80,  9, 0x80,  9, 0x80,  9, 0x80,  9, 0x80,  9, 0x80,  9, 0x80,  9, 0x80,  9 };
  const v16u8 pat11 = { 0x80, 11, 0x80, 11, 0x80, 11, 0x80, 11, 0x80, 11, 0x80, 11, 0x80, 11, 0x80, 11 };
  const v16u8 pat13 = { 0x80, 13, 0x80, 13, 0x80, 13, 0x80, 13, 0x80, 13, 0x80, 13, 0x80, 13, 0x80, 13 };
  const v16u8 pat15 = { 0x80, 15, 0x80, 15, 0x80, 15, 0x80, 15, 0x80, 15, 0x80, 15, 0x80, 15, 0x80, 15 };

  char *ph_base = (char *)pair_hist;
  uint32_t i = 0u;
  uint32_t pairs_added = 0u;

  while (i + 2u <= nvec) {
    v16u8 q0 = in[i];
    v16u8 q1 = in[i + 1u];

    v4u32 ae0_0 = spu_andc(spu_rlmask((v4u32)q0, -15), c15);
    v4u32 ao0_0 = spu_and(spu_sl((v4u32)q0, 1u), c1fff0);
    v4u32 ae1_0 = spu_rlqwbyte(ae0_0, 4);
    v4u32 ae2_0 = spu_rlqwbyte(ae0_0, 8);
    v4u32 ao1_0 = spu_rlqwbyte(ao0_0, 4);
    v4u32 ao2_0 = spu_rlqwbyte(ao0_0, 8);

    v4u32 ae0_1 = spu_andc(spu_rlmask((v4u32)q1, -15), c15);
    v4u32 ao0_1 = spu_and(spu_sl((v4u32)q1, 1u), c1fff0);
    v4u32 ae1_1 = spu_rlqwbyte(ae0_1, 4);
    v4u32 ae2_1 = spu_rlqwbyte(ae0_1, 8);
    v4u32 ao1_1 = spu_rlqwbyte(ao0_1, 4);
    v4u32 ao2_1 = spu_rlqwbyte(ao0_1, 8);

    v4u32 col0 = spu_or(spu_or(spu_cmpeq(ae0_0, ae1_0), spu_cmpeq(ae0_0, ae2_0)),
                        spu_or(spu_cmpeq(ao0_0, ao1_0), spu_cmpeq(ao0_0, ao2_0)));
    v4u32 col1 = spu_or(spu_or(spu_cmpeq(ae0_1, ae1_1), spu_cmpeq(ae0_1, ae2_1)),
                        spu_or(spu_cmpeq(ao0_1, ao1_1), spu_cmpeq(ao0_1, ao2_1)));
    uint32_t has_col = spu_extract(spu_orx(spu_or(col0, col1)), 0);

    if (__builtin_expect(has_col == 0u, 1)) {
      v8u16 q0_lane = spu_and((v8u16)q0, c7);
      v8u16 q1_lane = spu_and((v8u16)q1, c7);

      v4u32 ae3_0 = spu_rlqwbyte(ae0_0, 12);
      v4u32 ao3_0 = spu_rlqwbyte(ao0_0, 12);
      v4u32 ae3_1 = spu_rlqwbyte(ae0_1, 12);
      v4u32 ao3_1 = spu_rlqwbyte(ao0_1, 12);

      /* Batch 0: q0 even pairs (0, 2, 4, 6) */
      v8u16 h00 = spu_cmpeq(spu_shuffle(q0_lane, q0_lane, pat1),  lanes_0_7);
      v8u16 h02 = spu_cmpeq(spu_shuffle(q0_lane, q0_lane, pat5),  lanes_0_7);
      v8u16 h04 = spu_cmpeq(spu_shuffle(q0_lane, q0_lane, pat9),  lanes_0_7);
      v8u16 h06 = spu_cmpeq(spu_shuffle(q0_lane, q0_lane, pat13), lanes_0_7);

      v8u16 *p00 = (v8u16 *)(ph_base + spu_extract(ae0_0, 0));
      v8u16 *p02 = (v8u16 *)(ph_base + spu_extract(ae1_0, 0));
      v8u16 *p04 = (v8u16 *)(ph_base + spu_extract(ae2_0, 0));
      v8u16 *p06 = (v8u16 *)(ph_base + spu_extract(ae3_0, 0));
      v8u16 v00 = *p00;
      v8u16 v02 = *p02;
      v8u16 v04 = *p04;
      v8u16 v06 = *p06;
      *p00 = spu_sub(v00, h00);
      *p02 = spu_sub(v02, h02);
      *p04 = spu_sub(v04, h04);
      *p06 = spu_sub(v06, h06);

      /* Batch 1: q0 odd pairs (1, 3, 5, 7) */
      v8u16 h01 = spu_cmpeq(spu_shuffle(q0_lane, q0_lane, pat3),  lanes_0_7);
      v8u16 h03 = spu_cmpeq(spu_shuffle(q0_lane, q0_lane, pat7),  lanes_0_7);
      v8u16 h05 = spu_cmpeq(spu_shuffle(q0_lane, q0_lane, pat11), lanes_0_7);
      v8u16 h07 = spu_cmpeq(spu_shuffle(q0_lane, q0_lane, pat15), lanes_0_7);

      v8u16 *p01 = (v8u16 *)(ph_base + spu_extract(ao0_0, 0));
      v8u16 *p03 = (v8u16 *)(ph_base + spu_extract(ao1_0, 0));
      v8u16 *p05 = (v8u16 *)(ph_base + spu_extract(ao2_0, 0));
      v8u16 *p07 = (v8u16 *)(ph_base + spu_extract(ao3_0, 0));
      v8u16 v01 = *p01;
      v8u16 v03 = *p03;
      v8u16 v05 = *p05;
      v8u16 v07 = *p07;
      *p01 = spu_sub(v01, h01);
      *p03 = spu_sub(v03, h03);
      *p05 = spu_sub(v05, h05);
      *p07 = spu_sub(v07, h07);

      /* Batch 2: q1 even pairs (0, 2, 4, 6) */
      v8u16 h10 = spu_cmpeq(spu_shuffle(q1_lane, q1_lane, pat1),  lanes_0_7);
      v8u16 h12 = spu_cmpeq(spu_shuffle(q1_lane, q1_lane, pat5),  lanes_0_7);
      v8u16 h14 = spu_cmpeq(spu_shuffle(q1_lane, q1_lane, pat9),  lanes_0_7);
      v8u16 h16 = spu_cmpeq(spu_shuffle(q1_lane, q1_lane, pat13), lanes_0_7);

      v8u16 *p10 = (v8u16 *)(ph_base + spu_extract(ae0_1, 0));
      v8u16 *p12 = (v8u16 *)(ph_base + spu_extract(ae1_1, 0));
      v8u16 *p14 = (v8u16 *)(ph_base + spu_extract(ae2_1, 0));
      v8u16 *p16 = (v8u16 *)(ph_base + spu_extract(ae3_1, 0));
      v8u16 v10 = *p10;
      v8u16 v12 = *p12;
      v8u16 v14 = *p14;
      v8u16 v16 = *p16;
      *p10 = spu_sub(v10, h10);
      *p12 = spu_sub(v12, h12);
      *p14 = spu_sub(v14, h14);
      *p16 = spu_sub(v16, h16);

      /* Batch 3: q1 odd pairs (1, 3, 5, 7) */
      v8u16 h11 = spu_cmpeq(spu_shuffle(q1_lane, q1_lane, pat3),  lanes_0_7);
      v8u16 h13 = spu_cmpeq(spu_shuffle(q1_lane, q1_lane, pat7),  lanes_0_7);
      v8u16 h15 = spu_cmpeq(spu_shuffle(q1_lane, q1_lane, pat11), lanes_0_7);
      v8u16 h17 = spu_cmpeq(spu_shuffle(q1_lane, q1_lane, pat15), lanes_0_7);

      v8u16 *p11 = (v8u16 *)(ph_base + spu_extract(ao0_1, 0));
      v8u16 *p13 = (v8u16 *)(ph_base + spu_extract(ao1_1, 0));
      v8u16 *p15 = (v8u16 *)(ph_base + spu_extract(ao2_1, 0));
      v8u16 *p17 = (v8u16 *)(ph_base + spu_extract(ao3_1, 0));
      v8u16 v11 = *p11;
      v8u16 v13 = *p13;
      v8u16 v15 = *p15;
      v8u16 v17 = *p17;
      *p11 = spu_sub(v11, h11);
      *p13 = spu_sub(v13, h13);
      *p15 = spu_sub(v15, h15);
      *p17 = spu_sub(v17, h17);

      pairs_added += 16u;
      i += 2u;
    } else {
      /* Slow path: first check for uniform 2-byte repeating run (covers repeated byte). */
      if (spu_extract(spu_orx((v4u32)spu_xor(q0, spu_rlqwbyte(q0, 2))), 0) == 0u) {
        uint32_t b0 = (uint32_t)spu_extract(q0, 0);
        uint32_t b1 = (uint32_t)spu_extract(q0, 1);
        uint32_t run_vecs = 1u;
        i += 1u;
        while (i + 4u <= nvec) {
          v16u8 d0 = spu_xor(in[i + 0u], q0);
          v16u8 d1 = spu_xor(in[i + 1u], q0);
          v16u8 d2 = spu_xor(in[i + 2u], q0);
          v16u8 d3 = spu_xor(in[i + 3u], q0);
          v16u8 d  = spu_or(spu_or(d0, d1), spu_or(d2, d3));
          if (__builtin_expect(spu_extract(spu_orx((v4u32)d), 0) != 0u, 0)) break;
          run_vecs += 4u;
          i += 4u;
        }
        while (i < nvec) {
          if (spu_extract(spu_orx((v4u32)spu_xor(in[i], q0)), 0) != 0u) break;
          run_vecs += 1u;
          i += 1u;
        }
        uint32_t run_pairs = run_vecs << 3;
        hist_tab.u32[0][b0] += run_pairs;
        hist_tab.u32[0][b1] += run_pairs;
      } else if (spu_extract(spu_orx((v4u32)spu_xor(q1, spu_rlqwbyte(q1, 2))), 0) == 0u) {
        count_quad_4tab(q0);
        i += 1u;
      } else {
        count_quad_4tab(q0);
        count_quad_4tab(q1);
        i += 2u;
      }
    }
  }

  if (i < nvec) {
    count_quad_4tab(in[i]);
  }

  *pairs_in_table += pairs_added;
}

static inline void process_chunk(const uint8_t *buf_u8, const v16u8 *buf_v16,
                                 uint64_t chunk_ea, uint32_t chunk_sz,
                                 uint64_t my_begin, uint64_t my_end,
                                 uint32_t *pairs_in_table) {
  uint32_t live_start = (chunk_ea < my_begin) ? (uint32_t)(my_begin - chunk_ea) : 0u;
  uint32_t live_end   = (chunk_ea + (uint64_t)chunk_sz > my_end)
                          ? (uint32_t)(my_end - chunk_ea)
                          : chunk_sz;

  uint32_t aligned_start = (live_start + 15u) & ~15u;
  if (aligned_start > live_end) aligned_start = live_end;

  for (uint32_t i = live_start; i < aligned_start; i++) {
    hist_tab.u32[0][buf_u8[i]]++;
  }

  uint32_t rem_bytes = live_end - aligned_start;
  uint32_t nvec = rem_bytes >> 4;
  if (nvec > 0u) {
    process_vec_body(buf_v16 + (aligned_start >> 4), nvec, pairs_in_table);
  }

  uint32_t tail_start = aligned_start + (nvec << 4);
  for (uint32_t i = tail_start; i < live_end; i++) {
    hist_tab.u32[0][buf_u8[i]]++;
  }
}

int cb_kernel(const cb_ctrl_t *c) {
  const uint32_t spe  = c->spe_index;
  const uint32_t nspe = c->spe_count;
  if (nspe == 0u || spe >= nspe) return 0;

  /* Zero 4-way 1-byte histogram tables (4 KiB = 256 quadwords). */
  const v4u32 z4 = spu_splats(0u);
  for (uint32_t j = 0u; j < 64u; j++) {
    hist_tab.v4[0][j] = z4;
    hist_tab.v4[1][j] = z4;
    hist_tab.v4[2][j] = z4;
    hist_tab.v4[3][j] = z4;
  }

  const uint64_t n   = c->n;
  const uint64_t ea0 = c->ea_in[0];
  const uint64_t my_begin = split_ea(ea0, n, spe, nspe);
  const uint64_t my_end   = split_ea(ea0, n, spe + 1u, nspe);

  uint32_t pairs_in_table = 0u;

  if (my_end > my_begin) {
    const uint64_t dma_begin = my_begin & ~15ULL;
    const uint64_t dma_end   = (my_end + 15ULL) & ~15ULL;
    uint64_t next_ea = dma_begin;
    uint64_t rem_dma = dma_end - dma_begin;

    uint32_t cur    = 0u;
    uint64_t cur_ea = next_ea;
    uint32_t cur_sz = next_chunk_size(next_ea, rem_dma);
    mfc_get(dma_buf[0].u8, cur_ea, cur_sz, TAG_IN0, 0, 0);
    next_ea += (uint64_t)cur_sz;
    rem_dma -= (uint64_t)cur_sz;

    while (cur_sz > 0u) {
      uint32_t nxt    = cur ^ 1u;
      uint64_t nxt_ea = next_ea;
      uint32_t nxt_sz = 0u;
      if (rem_dma > 0ULL) {
        nxt_sz = next_chunk_size(nxt_ea, rem_dma);
        mfc_get(dma_buf[nxt].u8, nxt_ea, nxt_sz, TAG_IN0 + nxt, 0, 0);
        next_ea += (uint64_t)nxt_sz;
        rem_dma -= (uint64_t)nxt_sz;
      }

      mfc_write_tag_mask(1u << (TAG_IN0 + cur));
      mfc_read_tag_status_all();

      process_chunk(dma_buf[cur].u8, dma_buf[cur].v16,
                    cur_ea, cur_sz, my_begin, my_end, &pairs_in_table);

      /* Flush before next 16 KiB chunk (<= 8,192 pairs) could exceed 65,535. */
      if (pairs_in_table > (65535u - 8192u)) {
        flush_and_zero_pair_hist();
        pairs_in_table = 0u;
      }

      cur    = nxt;
      cur_ea = nxt_ea;
      cur_sz = nxt_sz;
    }

    if (pairs_in_table > 0u) {
      flush_and_zero_pair_hist();
      pairs_in_table = 0u;
    }
  }

  /* Merge the 4 1-byte tables into hist_tab.u32[0]. */
  for (uint32_t j = 0u; j < 64u; j++) {
    v4u32 s01 = spu_add(hist_tab.v4[0][j], hist_tab.v4[1][j]);
    v4u32 s23 = spu_add(hist_tab.v4[2][j], hist_tab.v4[3][j]);
    hist_tab.v4[0][j] = spu_add(s01, s23);
  }

  /* Write this SPE's 256 uint32_t counts (1024 bytes) to its output slot. */
  const uint64_t ea_out_slot = c->ea_out[0] + (uint64_t)spe * 1024ULL;
  mfc_put(hist_tab.u32[0], ea_out_slot, 1024u, TAG_OUT, 0, 0);
  mfc_write_tag_mask(1u << TAG_OUT);
  mfc_read_tag_status_all();

  return 0;
}
