#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

#define MAX_J_PARTICLES 8192u
#define MAX_J_QUADS     (MAX_J_PARTICLES >> 2)
#define TILE_PAIRS      64u
#define OUT_BATCH_SIZE  64u

typedef struct {
  vec_float4 v0;
  vec_float4 v1;
  vec_float4 v2;
  vec_float4 v3;
} jquad_t;

static jquad_t     j_buf[MAX_J_QUADS] __attribute__((aligned(128)));
static vec_float4  out_buf[2][OUT_BATCH_SIZE] __attribute__((aligned(128)));
static jquad_t     i_batch_buf[16] __attribute__((aligned(128)));
static vec_double2 d_acc_batch[16][6] __attribute__((aligned(128)));

static const vec_uchar16 pat_splat0 = {
  0, 1, 2, 3,  0, 1, 2, 3,  0, 1, 2, 3,  0, 1, 2, 3
};
static const vec_uchar16 pat_splat1 = {
  4, 5, 6, 7,  4, 5, 6, 7,  4, 5, 6, 7,  4, 5, 6, 7
};
static const vec_uchar16 pat_splat2 = {
  8, 9, 10, 11,  8, 9, 10, 11,  8, 9, 10, 11,  8, 9, 10, 11
};
static const vec_uchar16 pat_splat3 = {
  12, 13, 14, 15,  12, 13, 14, 15,  12, 13, 14, 15,  12, 13, 14, 15
};

static const vec_uchar16 pat_hi_interleave = {
  0, 1, 2, 3,  16, 17, 18, 19,  4, 5, 6, 7,  20, 21, 22, 23
};
static const vec_uchar16 pat_lo_interleave = {
  8, 9, 10, 11,  24, 25, 26, 27,  12, 13, 14, 15,  28, 29, 30, 31
};
static const vec_uchar16 pat_w01_cat = {
  0, 1, 2, 3,  4, 5, 6, 7,  16, 17, 18, 19,  20, 21, 22, 23
};
static const vec_uchar16 pat_w23_cat = {
  8, 9, 10, 11,  12, 13, 14, 15,  24, 25, 26, 27,  28, 29, 30, 31
};

static const vec_uchar16 pat_w0_to_02 = {
  0, 1, 2, 3,  0, 1, 2, 3,  16, 17, 18, 19,  16, 17, 18, 19
};

static const vec_uchar16 pat_xy0 = {
  0, 1, 2, 3,  16, 17, 18, 19,  0x80, 0x80, 0x80, 0x80,  0x80, 0x80, 0x80, 0x80
};
static const vec_uchar16 pat_xyz0 = {
  0, 1, 2, 3,  4, 5, 6, 7,  16, 17, 18, 19,  0x80, 0x80, 0x80, 0x80
};
static const vec_uchar16 pat_xy1 = {
  8, 9, 10, 11,  24, 25, 26, 27,  0x80, 0x80, 0x80, 0x80,  0x80, 0x80, 0x80, 0x80
};
static const vec_uchar16 pat_xyz1 = {
  0, 1, 2, 3,  4, 5, 6, 7,  24, 25, 26, 27,  0x80, 0x80, 0x80, 0x80
};

static inline void transpose_quads_inplace(jquad_t * restrict q, uint32_t n_quads) {
  const vec_float4 v_1_5 = spu_splats(1.5f);
  const vec_uchar16 hi = pat_hi_interleave;
  const vec_uchar16 lo = pat_lo_interleave;
  const vec_uchar16 c01 = pat_w01_cat;
  const vec_uchar16 c23 = pat_w23_cat;

  for (uint32_t i = 0; i < n_quads; i++) {
    vec_float4 p0 = q[i].v0;
    vec_float4 p1 = q[i].v1;
    vec_float4 p2 = q[i].v2;
    vec_float4 p3 = q[i].v3;

    vec_float4 t0 = spu_shuffle(p0, p1, hi);
    vec_float4 t1 = spu_shuffle(p2, p3, hi);
    vec_float4 t2 = spu_shuffle(p0, p1, lo);
    vec_float4 t3 = spu_shuffle(p2, p3, lo);

    vec_float4 vx = spu_shuffle(t0, t1, c01);
    vec_float4 vy = spu_shuffle(t0, t1, c23);
    vec_float4 vz = spu_shuffle(t2, t3, c01);
    vec_float4 vm = spu_shuffle(t2, t3, c23);

    q[i].v0 = vx;
    q[i].v1 = vy;
    q[i].v2 = vz;
    q[i].v3 = spu_mul(vm, v_1_5);
  }
}

/* Load count <= 8192 particles from ea_base into j_buf in AoSoA4 format.
 * Uses DMA tags 1..8 and waits for all issued tags before returning.
 * Returns number of jquad_t pairs (each pair = 8 particles, padded with m=0).
 */
static uint32_t load_j_chunk(uint64_t ea_base, uint32_t count) {
  uint32_t total_bytes = count << 4;
  uint32_t n_chunks = (total_bytes + 16383u) >> 14;
  unsigned char *dst = (unsigned char *)j_buf;
  uint32_t off = 0u;

  for (uint32_t ch = 0u; ch < n_chunks; ch++) {
    uint32_t sz = total_bytes - off;
    if (sz > 16384u) sz = 16384u;
    mfc_get(dst + off, ea_base + (uint64_t)off, sz, ch + 1u, 0, 0);
    off += sz;
  }

  uint32_t total_quads = (count + 3u) >> 2;
  uint32_t q_off = 0u;

  for (uint32_t ch = 0u; ch < n_chunks; ch++) {
    mfc_write_tag_mask(1u << (ch + 1u));
    mfc_read_tag_status_all();

    uint32_t q_end = q_off + 256u;
    if (q_end > total_quads) q_end = total_quads;

    if (ch + 1u == n_chunks && (count & 3u) != 0u) {
      uint32_t rem = count & 3u;
      jquad_t *last = &j_buf[total_quads - 1u];
      vec_float4 z = spu_splats(0.0f);
      if (rem < 2u) last->v1 = z;
      if (rem < 3u) last->v2 = z;
      last->v3 = z;
    }

    transpose_quads_inplace(&j_buf[q_off], q_end - q_off);
    q_off = q_end;
  }

  if (total_quads & 1u) {
    vec_float4 z = spu_splats(0.0f);
    j_buf[total_quads].v0 = z;
    j_buf[total_quads].v1 = z;
    j_buf[total_quads].v2 = z;
    j_buf[total_quads].v3 = z;
  }

  return (total_quads + 1u) >> 1;
}

static inline vec_double2 hsum_pair_to_double(vec_float4 a, vec_float4 b,
                                              vec_uchar16 p02) {
  vec_float4 sa = spu_add(a, spu_rlqwbyte(a, 8));
  vec_float4 sb = spu_add(b, spu_rlqwbyte(b, 8));
  sa = spu_add(sa, spu_slqwbyte(sa, 4));
  sb = spu_add(sb, spu_slqwbyte(sb, 4));
  return spu_extend(spu_shuffle(sa, sb, p02));
}

static inline void pack_out_4i(vec_double2 d_ax01, vec_double2 d_ax23,
                               vec_double2 d_ay01, vec_double2 d_ay23,
                               vec_double2 d_az01, vec_double2 d_az23,
                               vec_float4 *out0, vec_float4 *out1,
                               vec_float4 *out2, vec_float4 *out3) {
  vec_float4 fx01 = spu_roundtf(d_ax01);
  vec_float4 fy01 = spu_roundtf(d_ay01);
  vec_float4 fz01 = spu_roundtf(d_az01);

  vec_float4 fx23 = spu_roundtf(d_ax23);
  vec_float4 fy23 = spu_roundtf(d_ay23);
  vec_float4 fz23 = spu_roundtf(d_az23);

  vec_float4 xy0 = spu_shuffle(fx01, fy01, pat_xy0);
  vec_float4 xy1 = spu_shuffle(fx01, fy01, pat_xy1);
  vec_float4 xy2 = spu_shuffle(fx23, fy23, pat_xy0);
  vec_float4 xy3 = spu_shuffle(fx23, fy23, pat_xy1);

  *out0 = spu_shuffle(xy0, fz01, pat_xyz0);
  *out1 = spu_shuffle(xy1, fz01, pat_xyz1);
  *out2 = spu_shuffle(xy2, fz23, pat_xyz0);
  *out3 = spu_shuffle(xy3, fz23, pat_xyz1);
}

static void __attribute__((noinline))
accum_quad_4i(vec_float4 xi0, vec_float4 xi1, vec_float4 xi2, vec_float4 xi3,
              vec_float4 yi0, vec_float4 yi1, vec_float4 yi2, vec_float4 yi3,
              vec_float4 zi0, vec_float4 zi1, vec_float4 zi2, vec_float4 zi3,
              const jquad_t * restrict jbuf, uint32_t n_pairs,
              vec_double2 *d_ax01, vec_double2 *d_ax23,
              vec_double2 *d_ay01, vec_double2 *d_ay23,
              vec_double2 *d_az01, vec_double2 *d_az23) {
  const vec_float4 v_eps2 = spu_splats(0.01f);
  const vec_float4 v_5_3  = spu_splats(5.0f / 3.0f);
  const vec_float4 v_zero = spu_splats(0.0f);
  const vec_uchar16 p02   = pat_w0_to_02;

  vec_double2 dax01 = *d_ax01;
  vec_double2 dax23 = *d_ax23;
  vec_double2 day01 = *d_ay01;
  vec_double2 day23 = *d_ay23;
  vec_double2 daz01 = *d_az01;
  vec_double2 daz23 = *d_az23;

  const jquad_t * restrict jp = jbuf;
  uint32_t rem_pairs = n_pairs;

  while (rem_pairs > 0u) {
    uint32_t cnt = rem_pairs > TILE_PAIRS ? TILE_PAIRS : rem_pairs;
    rem_pairs -= cnt;

    vec_float4 ax0 = v_zero, ax1 = v_zero, ax2 = v_zero, ax3 = v_zero;
    vec_float4 ay0 = v_zero, ay1 = v_zero, ay2 = v_zero, ay3 = v_zero;
    vec_float4 az0 = v_zero, az1 = v_zero, az2 = v_zero, az3 = v_zero;

    do {
      vec_float4 xjA = jp[0].v0;
      vec_float4 yjA = jp[0].v1;
      vec_float4 zjA = jp[0].v2;
      vec_float4 mjA = jp[0].v3;

      vec_float4 xjB = jp[1].v0;
      vec_float4 yjB = jp[1].v1;
      vec_float4 zjB = jp[1].v2;
      vec_float4 mjB = jp[1].v3;
      jp += 2;

      vec_float4 dxA0 = spu_sub(xjA, xi0);
      vec_float4 dxA1 = spu_sub(xjA, xi1);
      vec_float4 dxA2 = spu_sub(xjA, xi2);
      vec_float4 dxA3 = spu_sub(xjA, xi3);

      vec_float4 dyA0 = spu_sub(yjA, yi0);
      vec_float4 dyA1 = spu_sub(yjA, yi1);
      vec_float4 dyA2 = spu_sub(yjA, yi2);
      vec_float4 dyA3 = spu_sub(yjA, yi3);

      vec_float4 dzA0 = spu_sub(zjA, zi0);
      vec_float4 dzA1 = spu_sub(zjA, zi1);
      vec_float4 dzA2 = spu_sub(zjA, zi2);
      vec_float4 dzA3 = spu_sub(zjA, zi3);

      vec_float4 r2A0 = spu_madd(dxA0, dxA0, v_eps2);
      vec_float4 r2A1 = spu_madd(dxA1, dxA1, v_eps2);
      vec_float4 r2A2 = spu_madd(dxA2, dxA2, v_eps2);
      vec_float4 r2A3 = spu_madd(dxA3, dxA3, v_eps2);

      vec_float4 dxB0 = spu_sub(xjB, xi0);
      vec_float4 dxB1 = spu_sub(xjB, xi1);
      vec_float4 dxB2 = spu_sub(xjB, xi2);
      vec_float4 dxB3 = spu_sub(xjB, xi3);

      r2A0 = spu_madd(dyA0, dyA0, r2A0);
      r2A1 = spu_madd(dyA1, dyA1, r2A1);
      r2A2 = spu_madd(dyA2, dyA2, r2A2);
      r2A3 = spu_madd(dyA3, dyA3, r2A3);

      vec_float4 dyB0 = spu_sub(yjB, yi0);
      vec_float4 dyB1 = spu_sub(yjB, yi1);
      vec_float4 dyB2 = spu_sub(yjB, yi2);
      vec_float4 dyB3 = spu_sub(yjB, yi3);

      r2A0 = spu_madd(dzA0, dzA0, r2A0);
      r2A1 = spu_madd(dzA1, dzA1, r2A1);
      r2A2 = spu_madd(dzA2, dzA2, r2A2);
      r2A3 = spu_madd(dzA3, dzA3, r2A3);

      vec_float4 y0A0 = spu_rsqrte(r2A0);
      vec_float4 y0A1 = spu_rsqrte(r2A1);
      vec_float4 y0A2 = spu_rsqrte(r2A2);
      vec_float4 y0A3 = spu_rsqrte(r2A3);

      vec_float4 dzB0 = spu_sub(zjB, zi0);
      vec_float4 dzB1 = spu_sub(zjB, zi1);
      vec_float4 dzB2 = spu_sub(zjB, zi2);
      vec_float4 dzB3 = spu_sub(zjB, zi3);

      vec_float4 r2B0 = spu_madd(dxB0, dxB0, v_eps2);
      vec_float4 r2B1 = spu_madd(dxB1, dxB1, v_eps2);
      vec_float4 r2B2 = spu_madd(dxB2, dxB2, v_eps2);
      vec_float4 r2B3 = spu_madd(dxB3, dxB3, v_eps2);

      vec_float4 y0A2_0 = spu_mul(y0A0, y0A0);
      vec_float4 y0A2_1 = spu_mul(y0A1, y0A1);
      vec_float4 y0A2_2 = spu_mul(y0A2, y0A2);
      vec_float4 y0A2_3 = spu_mul(y0A3, y0A3);

      r2B0 = spu_madd(dyB0, dyB0, r2B0);
      r2B1 = spu_madd(dyB1, dyB1, r2B1);
      r2B2 = spu_madd(dyB2, dyB2, r2B2);
      r2B3 = spu_madd(dyB3, dyB3, r2B3);

      vec_float4 y0Am0 = spu_mul(y0A0, mjA);
      vec_float4 y0Am1 = spu_mul(y0A1, mjA);
      vec_float4 y0Am2 = spu_mul(y0A2, mjA);
      vec_float4 y0Am3 = spu_mul(y0A3, mjA);

      r2B0 = spu_madd(dzB0, dzB0, r2B0);
      r2B1 = spu_madd(dzB1, dzB1, r2B1);
      r2B2 = spu_madd(dzB2, dzB2, r2B2);
      r2B3 = spu_madd(dzB3, dzB3, r2B3);

      vec_float4 y0B0 = spu_rsqrte(r2B0);
      vec_float4 y0B1 = spu_rsqrte(r2B1);
      vec_float4 y0B2 = spu_rsqrte(r2B2);
      vec_float4 y0B3 = spu_rsqrte(r2B3);

      vec_float4 tA0 = spu_nmsub(r2A0, y0A2_0, v_5_3);
      vec_float4 tA1 = spu_nmsub(r2A1, y0A2_1, v_5_3);
      vec_float4 tA2 = spu_nmsub(r2A2, y0A2_2, v_5_3);
      vec_float4 tA3 = spu_nmsub(r2A3, y0A2_3, v_5_3);

      vec_float4 y0A3m0 = spu_mul(y0A2_0, y0Am0);
      vec_float4 y0A3m1 = spu_mul(y0A2_1, y0Am1);
      vec_float4 y0A3m2 = spu_mul(y0A2_2, y0Am2);
      vec_float4 y0A3m3 = spu_mul(y0A2_3, y0Am3);

      vec_float4 y0B2_0 = spu_mul(y0B0, y0B0);
      vec_float4 y0B2_1 = spu_mul(y0B1, y0B1);
      vec_float4 y0B2_2 = spu_mul(y0B2, y0B2);
      vec_float4 y0B2_3 = spu_mul(y0B3, y0B3);

      vec_float4 sA0 = spu_mul(y0A3m0, tA0);
      vec_float4 sA1 = spu_mul(y0A3m1, tA1);
      vec_float4 sA2 = spu_mul(y0A3m2, tA2);
      vec_float4 sA3 = spu_mul(y0A3m3, tA3);

      vec_float4 y0Bm0 = spu_mul(y0B0, mjB);
      vec_float4 y0Bm1 = spu_mul(y0B1, mjB);
      vec_float4 y0Bm2 = spu_mul(y0B2, mjB);
      vec_float4 y0Bm3 = spu_mul(y0B3, mjB);

      ax0 = spu_madd(sA0, dxA0, ax0);
      ax1 = spu_madd(sA1, dxA1, ax1);
      ax2 = spu_madd(sA2, dxA2, ax2);
      ax3 = spu_madd(sA3, dxA3, ax3);

      vec_float4 tB0 = spu_nmsub(r2B0, y0B2_0, v_5_3);
      vec_float4 tB1 = spu_nmsub(r2B1, y0B2_1, v_5_3);
      vec_float4 tB2 = spu_nmsub(r2B2, y0B2_2, v_5_3);
      vec_float4 tB3 = spu_nmsub(r2B3, y0B2_3, v_5_3);

      vec_float4 y0B3m0 = spu_mul(y0B2_0, y0Bm0);
      vec_float4 y0B3m1 = spu_mul(y0B2_1, y0Bm1);
      vec_float4 y0B3m2 = spu_mul(y0B2_2, y0Bm2);
      vec_float4 y0B3m3 = spu_mul(y0B2_3, y0Bm3);

      ay0 = spu_madd(sA0, dyA0, ay0);
      ay1 = spu_madd(sA1, dyA1, ay1);
      ay2 = spu_madd(sA2, dyA2, ay2);
      ay3 = spu_madd(sA3, dyA3, ay3);

      vec_float4 sB0 = spu_mul(y0B3m0, tB0);
      vec_float4 sB1 = spu_mul(y0B3m1, tB1);
      vec_float4 sB2 = spu_mul(y0B3m2, tB2);
      vec_float4 sB3 = spu_mul(y0B3m3, tB3);

      az0 = spu_madd(sA0, dzA0, az0);
      az1 = spu_madd(sA1, dzA1, az1);
      az2 = spu_madd(sA2, dzA2, az2);
      az3 = spu_madd(sA3, dzA3, az3);

      ax0 = spu_madd(sB0, dxB0, ax0);
      ax1 = spu_madd(sB1, dxB1, ax1);
      ax2 = spu_madd(sB2, dxB2, ax2);
      ax3 = spu_madd(sB3, dxB3, ax3);

      ay0 = spu_madd(sB0, dyB0, ay0);
      ay1 = spu_madd(sB1, dyB1, ay1);
      ay2 = spu_madd(sB2, dyB2, ay2);
      ay3 = spu_madd(sB3, dyB3, ay3);

      az0 = spu_madd(sB0, dzB0, az0);
      az1 = spu_madd(sB1, dzB1, az1);
      az2 = spu_madd(sB2, dzB2, az2);
      az3 = spu_madd(sB3, dzB3, az3);
    } while (--cnt != 0u);

    dax01 = spu_add(dax01, hsum_pair_to_double(ax0, ax1, p02));
    dax23 = spu_add(dax23, hsum_pair_to_double(ax2, ax3, p02));
    day01 = spu_add(day01, hsum_pair_to_double(ay0, ay1, p02));
    day23 = spu_add(day23, hsum_pair_to_double(ay2, ay3, p02));
    daz01 = spu_add(daz01, hsum_pair_to_double(az0, az1, p02));
    daz23 = spu_add(daz23, hsum_pair_to_double(az2, az3, p02));
  }

  *d_ax01 = dax01;
  *d_ax23 = dax23;
  *d_ay01 = day01;
  *d_ay23 = day23;
  *d_az01 = daz01;
  *d_az23 = daz23;
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t n = c->n;
  if (n == 0u || c->spe_count == 0u || c->spe_index >= c->spe_count) {
    return 0;
  }

  uint64_t total_quads = (n + 3u) >> 2;
  uint64_t q_begin = 0u, q_count = 0u;
  cb_slice(total_quads, c->spe_index, c->spe_count, &q_begin, &q_count);

  uint64_t i_begin = q_begin << 2;
  uint64_t i_end   = (q_begin + q_count) << 2;
  if (i_begin >= n || q_count == 0u) {
    return 0;
  }
  if (i_end > n) {
    i_end = n;
  }

  uint64_t ea_in  = c->ea_in[0];
  uint64_t ea_out = c->ea_out[0];

  uint32_t cur = 0u;
  uint32_t pending[2] = { 0u, 0u };

  if (n <= (uint64_t)MAX_J_PARTICLES) {
    /* Fast path: all particles fit in Local Store (loaded once via pipelined DMA). */
    uint32_t n_pairs = load_j_chunk(ea_in, (uint32_t)n);
    uint32_t buf_cnt = 0u;
    uint64_t flush_ea = ea_out + (i_begin << 4);

    for (uint64_t q = q_begin; q < q_begin + q_count; q++) {
      vec_float4 vx = j_buf[q].v0;
      vec_float4 vy = j_buf[q].v1;
      vec_float4 vz = j_buf[q].v2;

      vec_float4 xi0 = spu_shuffle(vx, vx, pat_splat0);
      vec_float4 xi1 = spu_shuffle(vx, vx, pat_splat1);
      vec_float4 xi2 = spu_shuffle(vx, vx, pat_splat2);
      vec_float4 xi3 = spu_shuffle(vx, vx, pat_splat3);

      vec_float4 yi0 = spu_shuffle(vy, vy, pat_splat0);
      vec_float4 yi1 = spu_shuffle(vy, vy, pat_splat1);
      vec_float4 yi2 = spu_shuffle(vy, vy, pat_splat2);
      vec_float4 yi3 = spu_shuffle(vy, vy, pat_splat3);

      vec_float4 zi0 = spu_shuffle(vz, vz, pat_splat0);
      vec_float4 zi1 = spu_shuffle(vz, vz, pat_splat1);
      vec_float4 zi2 = spu_shuffle(vz, vz, pat_splat2);
      vec_float4 zi3 = spu_shuffle(vz, vz, pat_splat3);

      vec_double2 d_ax01 = spu_splats(0.0);
      vec_double2 d_ax23 = spu_splats(0.0);
      vec_double2 d_ay01 = spu_splats(0.0);
      vec_double2 d_ay23 = spu_splats(0.0);
      vec_double2 d_az01 = spu_splats(0.0);
      vec_double2 d_az23 = spu_splats(0.0);

      accum_quad_4i(xi0, xi1, xi2, xi3,
                    yi0, yi1, yi2, yi3,
                    zi0, zi1, zi2, zi3,
                    j_buf, n_pairs,
                    &d_ax01, &d_ax23,
                    &d_ay01, &d_ay23,
                    &d_az01, &d_az23);

      if (buf_cnt == 0u && pending[cur]) {
        mfc_write_tag_mask(1u << (9u + cur));
        mfc_read_tag_status_all();
        pending[cur] = 0u;
      }

      vec_float4 out0, out1, out2, out3;
      pack_out_4i(d_ax01, d_ax23, d_ay01, d_ay23, d_az01, d_az23,
                  &out0, &out1, &out2, &out3);

      uint64_t idx = q << 2;
      uint32_t valid = (idx + 4u <= i_end) ? 4u : (uint32_t)(i_end - idx);
      if (valid == 4u) {
        out_buf[cur][buf_cnt + 0u] = out0;
        out_buf[cur][buf_cnt + 1u] = out1;
        out_buf[cur][buf_cnt + 2u] = out2;
        out_buf[cur][buf_cnt + 3u] = out3;
        buf_cnt += 4u;
      } else {
        if (valid > 0u) out_buf[cur][buf_cnt++] = out0;
        if (valid > 1u) out_buf[cur][buf_cnt++] = out1;
        if (valid > 2u) out_buf[cur][buf_cnt++] = out2;
      }

      if (buf_cnt == OUT_BATCH_SIZE) {
        mfc_put(out_buf[cur], flush_ea, OUT_BATCH_SIZE << 4, 9u + cur, 0, 0);
        pending[cur] = 1u;
        flush_ea += (uint64_t)(OUT_BATCH_SIZE << 4);
        buf_cnt = 0u;
        cur ^= 1u;
      }
    }

    if (buf_cnt > 0u) {
      mfc_put(out_buf[cur], flush_ea, buf_cnt << 4, 9u + cur, 0, 0);
      pending[cur] = 1u;
    }
  } else {
    /* Streaming fallback for n > 8192: process 64 i-particles per batch across 8192-particle j-chunks. */
    for (uint64_t b_q = q_begin; b_q < q_begin + q_count; b_q += 16u) {
      uint64_t b_quads_64 = (q_begin + q_count) - b_q;
      uint32_t b_quads = b_quads_64 > 16u ? 16u : (uint32_t)b_quads_64;
      uint64_t b_i_start = b_q << 2;
      uint64_t b_i_end   = (b_q + (uint64_t)b_quads) << 2;
      if (b_i_end > i_end) b_i_end = i_end;
      uint32_t b_cnt = (uint32_t)(b_i_end - b_i_start);

      mfc_get(i_batch_buf, ea_in + (b_i_start << 4), b_cnt << 4, 1u, 0, 0);
      mfc_write_tag_mask(1u << 1);
      mfc_read_tag_status_all();

      if ((b_cnt & 3u) != 0u) {
        uint32_t rem = b_cnt & 3u;
        jquad_t *last = &i_batch_buf[b_quads - 1u];
        vec_float4 z = spu_splats(0.0f);
        if (rem < 2u) last->v1 = z;
        if (rem < 3u) last->v2 = z;
        last->v3 = z;
      }
      transpose_quads_inplace(i_batch_buf, b_quads);

      vec_double2 dz = spu_splats(0.0);
      for (uint32_t iq = 0u; iq < b_quads; iq++) {
        d_acc_batch[iq][0] = dz;
        d_acc_batch[iq][1] = dz;
        d_acc_batch[iq][2] = dz;
        d_acc_batch[iq][3] = dz;
        d_acc_batch[iq][4] = dz;
        d_acc_batch[iq][5] = dz;
      }

      for (uint64_t j_off = 0u; j_off < n; j_off += (uint64_t)MAX_J_PARTICLES) {
        uint64_t j_rem = n - j_off;
        uint32_t j_cnt = j_rem > (uint64_t)MAX_J_PARTICLES ? MAX_J_PARTICLES : (uint32_t)j_rem;
        uint32_t n_pairs = load_j_chunk(ea_in + (j_off << 4), j_cnt);

        for (uint32_t iq = 0u; iq < b_quads; iq++) {
          vec_float4 vx = i_batch_buf[iq].v0;
          vec_float4 vy = i_batch_buf[iq].v1;
          vec_float4 vz = i_batch_buf[iq].v2;

          vec_float4 xi0 = spu_shuffle(vx, vx, pat_splat0);
          vec_float4 xi1 = spu_shuffle(vx, vx, pat_splat1);
          vec_float4 xi2 = spu_shuffle(vx, vx, pat_splat2);
          vec_float4 xi3 = spu_shuffle(vx, vx, pat_splat3);

          vec_float4 yi0 = spu_shuffle(vy, vy, pat_splat0);
          vec_float4 yi1 = spu_shuffle(vy, vy, pat_splat1);
          vec_float4 yi2 = spu_shuffle(vy, vy, pat_splat2);
          vec_float4 yi3 = spu_shuffle(vy, vy, pat_splat3);

          vec_float4 zi0 = spu_shuffle(vz, vz, pat_splat0);
          vec_float4 zi1 = spu_shuffle(vz, vz, pat_splat1);
          vec_float4 zi2 = spu_shuffle(vz, vz, pat_splat2);
          vec_float4 zi3 = spu_shuffle(vz, vz, pat_splat3);

          accum_quad_4i(xi0, xi1, xi2, xi3,
                        yi0, yi1, yi2, yi3,
                        zi0, zi1, zi2, zi3,
                        j_buf, n_pairs,
                        &d_acc_batch[iq][0], &d_acc_batch[iq][1],
                        &d_acc_batch[iq][2], &d_acc_batch[iq][3],
                        &d_acc_batch[iq][4], &d_acc_batch[iq][5]);
        }
      }

      if (pending[cur]) {
        mfc_write_tag_mask(1u << (9u + cur));
        mfc_read_tag_status_all();
        pending[cur] = 0u;
      }

      uint32_t out_idx = 0u;
      for (uint32_t iq = 0u; iq < b_quads; iq++) {
        vec_float4 out0, out1, out2, out3;
        pack_out_4i(d_acc_batch[iq][0], d_acc_batch[iq][1],
                    d_acc_batch[iq][2], d_acc_batch[iq][3],
                    d_acc_batch[iq][4], d_acc_batch[iq][5],
                    &out0, &out1, &out2, &out3);
        uint32_t valid = (out_idx + 4u <= b_cnt) ? 4u : (b_cnt - out_idx);
        if (valid == 4u) {
          out_buf[cur][out_idx + 0u] = out0;
          out_buf[cur][out_idx + 1u] = out1;
          out_buf[cur][out_idx + 2u] = out2;
          out_buf[cur][out_idx + 3u] = out3;
          out_idx += 4u;
        } else {
          if (valid > 0u) out_buf[cur][out_idx++] = out0;
          if (valid > 1u) out_buf[cur][out_idx++] = out1;
          if (valid > 2u) out_buf[cur][out_idx++] = out2;
        }
      }

      mfc_put(out_buf[cur], ea_out + (b_i_start << 4), b_cnt << 4, 9u + cur, 0, 0);
      pending[cur] = 1u;
      cur ^= 1u;
    }
  }

  uint32_t wait_mask = (pending[0] ? (1u << 9) : 0u) | (pending[1] ? (1u << 10) : 0u);
  if (wait_mask != 0u) {
    mfc_write_tag_mask(wait_mask);
    mfc_read_tag_status_all();
  }

  return 0;
}
