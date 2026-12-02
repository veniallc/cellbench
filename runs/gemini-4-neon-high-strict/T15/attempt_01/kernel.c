#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

#define CHUNK_FLOATS 2048u
#define CHUNK_BYTES  (CHUNK_FLOATS * 4u)

#define TAG_GET0 2u
#define TAG_GET1 3u
#define TAG_PUT0 4u
#define TAG_PUT1 5u
#define TAG_TAIL 6u

static float buf_S[2][CHUNK_FLOATS] __attribute__((aligned(128)));
static float buf_K[2][CHUNK_FLOATS] __attribute__((aligned(128)));
static float buf_T[2][CHUNK_FLOATS] __attribute__((aligned(128)));
static float buf_C[2][CHUNK_FLOATS] __attribute__((aligned(128)));
static float buf_P[2][CHUNK_FLOATS] __attribute__((aligned(128)));

static float tail_C[4] __attribute__((aligned(128)));
static float tail_P[4] __attribute__((aligned(128)));

typedef struct {
  vector float r;
  vector float neg_r;
  vector float half_s2;
  vector float inv_sigma_s2;
} bs_params_t;

/* 1 / sqrt(x) for positive normal float x (~1 ULP via 2 Newton-Raphson steps) */
static inline vector float v_rsqrt(vector float x) {
  const vector float half = spu_splats(0.5f);
  const vector float three_half = spu_splats(1.5f);
  vector float hx = spu_mul(half, x);
  vector float y = spu_rsqrte(x);
  y = spu_mul(y, spu_nmsub(spu_mul(hx, y), y, three_half));
  y = spu_mul(y, spu_nmsub(spu_mul(hx, y), y, three_half));
  return y;
}

/* log(S / K) for positive normal floats S, K (~1-2 ULP, exact at S == K) */
static inline vector float v_log_ratio(vector float S, vector float K) {
  const vector float v_one = spu_splats(1.0f);
  const vector unsigned int v_off = spu_splats(0x004afb0du);
  const vector unsigned int v_exp_mask = spu_splats(0xff800000u);
  const vector unsigned int v_exp_one = spu_splats(0x3f800000u);
  const vector signed int v_127 = spu_splats(127);

  const vector float c3 = spu_splats(2.0f / 3.0f);
  const vector float c5 = spu_splats(2.0f / 5.0f);
  const vector float c7 = spu_splats(2.0f / 7.0f);
  const vector float c9 = spu_splats(2.0f / 9.0f);
  const vector float v_ln2 = spu_splats(0.6931471805599453f);

  vector float invK = spu_re(K);
  invK = spu_madd(spu_nmsub(K, invK, v_one), invK, invK);
  vector float q = spu_mul(S, invK);

  vector unsigned int qi = (vector unsigned int)q;
  vector unsigned int t = spu_add(qi, v_off);
  vector unsigned int t_exp = spu_and(t, v_exp_mask);
  vector float m = (vector float)spu_sub(spu_add(qi, v_exp_one), t_exp);
  vector signed int e_int = spu_sub((vector signed int)spu_rlmask(t, -23), v_127);
  vector float ef = spu_convtf(e_int, 0);

  /* When e == 0 (sqrt(0.5) <= S/K < sqrt(2)), use exact Sterbenz (S-K)/(S+K) */
  vector unsigned int is_e0 = spu_cmpeq(t_exp, v_exp_one);
  vector float num = spu_sel(spu_sub(m, v_one), spu_sub(S, K), is_e0);
  vector float den = spu_sel(spu_add(m, v_one), spu_add(S, K), is_e0);

  vector float inv_d = spu_re(den);
  inv_d = spu_madd(spu_nmsub(den, inv_d, v_one), inv_d, inv_d);
  vector float u = spu_mul(num, inv_d);
  vector float s = spu_mul(u, u);

  vector float p = spu_madd(s, c9, c7);
  p = spu_madd(s, p, c5);
  p = spu_madd(s, p, c3);
  vector float log_m = spu_madd(spu_mul(u, s), p, spu_add(u, u));
  return spu_madd(ef, v_ln2, log_m);
}

/* General exp(x) (~1 ULP via Cody-Waite reduction + degree-7 Taylor) */
static inline vector float v_exp(vector float x) {
  const vector float v_zero = spu_splats(0.0f);
  const vector float v_one = spu_splats(1.0f);
  const vector float v_half = spu_splats(0.5f);
  const vector float v_min_x = spu_splats(-87.33f);
  const vector float v_max_x = spu_splats(88.0f);
  const vector float v_inv_ln2 = spu_splats(1.4426950408889634f);
  const vector float v_ln2_hi = spu_splats(0.693145751953125f);
  const vector float v_ln2_lo = spu_splats(1.4286068203094172e-6f);
  const vector unsigned int v_sign_mask = spu_splats(0x80000000u);
  const vector signed int v_127 = spu_splats(127);

  const vector float c2 = spu_splats(0.5f);
  const vector float c3 = spu_splats(1.0f / 6.0f);
  const vector float c4 = spu_splats(1.0f / 24.0f);
  const vector float c5 = spu_splats(1.0f / 120.0f);
  const vector float c6 = spu_splats(1.0f / 720.0f);
  const vector float c7 = spu_splats(1.0f / 5040.0f);

  vector unsigned int mask_under = spu_cmpgt(v_min_x, x);
  vector float xc = spu_sel(x, v_min_x, mask_under);
  xc = spu_sel(xc, v_max_x, spu_cmpgt(xc, v_max_x));

  vector float t = spu_mul(xc, v_inv_ln2);
  vector float half_s = spu_sel(v_half, t, v_sign_mask);
  vector signed int k_int = spu_convts(spu_add(t, half_s), 0);
  vector float kf = spu_convtf(k_int, 0);

  vector float r = spu_nmsub(kf, v_ln2_hi, xc);
  r = spu_nmsub(kf, v_ln2_lo, r);

  vector float p = spu_madd(r, c7, c6);
  p = spu_madd(r, p, c5);
  p = spu_madd(r, p, c4);
  p = spu_madd(r, p, c3);
  p = spu_madd(r, p, c2);
  vector float er = spu_madd(spu_mul(r, r), p, spu_add(v_one, r));

  vector float pow2k = (vector float)spu_sl((vector unsigned int)spu_add(k_int, v_127), 23);
  vector float res = spu_mul(er, pow2k);
  return spu_sel(res, v_zero, mask_under);
}

/* Specialized exp(neg_x) for neg_x <= 0.0f */
static inline vector float v_exp_neg(vector float neg_x) {
  const vector float v_zero = spu_splats(0.0f);
  const vector float v_one = spu_splats(1.0f);
  const vector float v_half = spu_splats(0.5f);
  const vector float v_min_x = spu_splats(-87.33f);
  const vector float v_inv_ln2 = spu_splats(1.4426950408889634f);
  const vector float v_ln2_hi = spu_splats(0.693145751953125f);
  const vector float v_ln2_lo = spu_splats(1.4286068203094172e-6f);
  const vector signed int v_127 = spu_splats(127);

  const vector float c2 = spu_splats(0.5f);
  const vector float c3 = spu_splats(1.0f / 6.0f);
  const vector float c4 = spu_splats(1.0f / 24.0f);
  const vector float c5 = spu_splats(1.0f / 120.0f);
  const vector float c6 = spu_splats(1.0f / 720.0f);
  const vector float c7 = spu_splats(1.0f / 5040.0f);

  vector unsigned int mask_under = spu_cmpgt(v_min_x, neg_x);
  vector float xc = spu_sel(neg_x, v_min_x, mask_under);

  vector float t = spu_mul(xc, v_inv_ln2);
  vector signed int k_int = spu_convts(spu_sub(t, v_half), 0);
  vector float kf = spu_convtf(k_int, 0);

  vector float r = spu_nmsub(kf, v_ln2_hi, xc);
  r = spu_nmsub(kf, v_ln2_lo, r);

  vector float p = spu_madd(r, c7, c6);
  p = spu_madd(r, p, c5);
  p = spu_madd(r, p, c4);
  p = spu_madd(r, p, c3);
  p = spu_madd(r, p, c2);
  vector float er = spu_madd(spu_mul(r, r), p, spu_add(v_one, r));

  vector float pow2k = (vector float)spu_sl((vector unsigned int)spu_add(k_int, v_127), 23);
  vector float res = spu_mul(er, pow2k);
  return spu_sel(res, v_zero, mask_under);
}

/* 0.5 * erf(y) for 0 <= y <= 1.5 (error <= 6e-8 abs, <= 1.7e-6 rel on erfc) */
static inline vector float v_half_erf(vector float y) {
  const vector float v_inv_sqrt_pi = spu_splats(0.5641895835477563f);

  const vector float c0  = spu_splats( 1.0f);
  const vector float c1  = spu_splats(-1.0f / 3.0f);
  const vector float c2  = spu_splats( 1.0f / 10.0f);
  const vector float c3  = spu_splats(-1.0f / 42.0f);
  const vector float c4  = spu_splats( 1.0f / 216.0f);
  const vector float c5  = spu_splats(-1.0f / 1320.0f);
  const vector float c6  = spu_splats( 1.0f / 9360.0f);
  const vector float c7  = spu_splats(-1.0f / 75600.0f);
  const vector float c8  = spu_splats( 1.0f / 685440.0f);
  const vector float c9  = spu_splats(-1.0f / 6894720.0f);
  const vector float c10 = spu_splats( 1.0f / 76204800.0f);
  const vector float c11 = spu_splats(-1.0f / 918086400.0f);
  const vector float c12 = spu_splats( 1.0f / 11975040000.0f);
  const vector float c13 = spu_splats(-1.0f / 168129561600.0f);

  vector float z = spu_mul(y, y);
  vector float z2 = spu_mul(z, z);

  vector float pe = spu_madd(z2, c12, c10);
  vector float po = spu_madd(z2, c13, c11);
  pe = spu_madd(z2, pe, c8);
  po = spu_madd(z2, po, c9);
  pe = spu_madd(z2, pe, c6);
  po = spu_madd(z2, po, c7);
  pe = spu_madd(z2, pe, c4);
  po = spu_madd(z2, po, c5);
  pe = spu_madd(z2, pe, c2);
  po = spu_madd(z2, po, c3);
  pe = spu_madd(z2, pe, c0);
  po = spu_madd(z2, po, c1);

  vector float p = spu_madd(z, po, pe);
  return spu_mul(spu_mul(y, v_inv_sqrt_pi), p);
}

/* R(y) = sqrt(pi) * exp(y^2) * erfc(y) for y >= 1.5 via 14th Laplace CF convergent */
static inline vector float v_erfc_scaled(vector float y) {
  const vector float v_one = spu_splats(1.0f);
  const vector float v_half = spu_splats(0.5f);

  const vector float a1 = spu_splats(90.0f);
  const vector float a2 = spu_splats(2915.0f);
  const vector float a3 = spu_splats(42300.0f);
  const vector float a4 = spu_splats(278019.0f);
  const vector float a5 = spu_splats(729330.0f);
  const vector float a6 = spu_splats(509985.0f);

  const vector float b1 = spu_splats(91.0f);
  const vector float b2 = spu_splats(3003.0f);
  const vector float b3 = spu_splats(45045.0f);
  const vector float b4 = spu_splats(315315.0f);
  const vector float b5 = spu_splats(945945.0f);
  const vector float b6 = spu_splats(945945.0f);
  const vector float b7 = spu_splats(135135.0f);

  vector float y2 = spu_mul(y, y);
  vector float inv_y2 = spu_re(y2);
  inv_y2 = spu_madd(spu_nmsub(y2, inv_y2, v_one), inv_y2, inv_y2);
  vector float s = spu_mul(v_half, inv_y2);
  vector float s2 = spu_mul(s, s);

  vector float ae = spu_madd(s2, a6, a4);
  vector float ao = spu_madd(s2, a5, a3);
  vector float be = spu_madd(s2, b6, b4);
  vector float bo = spu_madd(s2, b7, b5);

  ae = spu_madd(s2, ae, a2);
  ao = spu_madd(s2, ao, a1);
  be = spu_madd(s2, be, b2);
  bo = spu_madd(s2, bo, b3);

  ae = spu_madd(s2, ae, v_one);
  be = spu_madd(s2, be, v_one);
  bo = spu_madd(s2, bo, b1);

  vector float A = spu_madd(s, ao, ae);
  vector float B = spu_madd(s, bo, be);

  vector float den = spu_mul(y, B);
  vector float inv_den = spu_re(den);
  inv_den = spu_madd(spu_nmsub(den, inv_den, v_one), inv_den, inv_den);
  return spu_mul(A, inv_den);
}

/* Complete normcdf + Black-Scholes combination for one 4-wide vector */
static inline void bs_finish_vec(
    vector float S, vector float Kdf, vector float diff_SK,
    vector float x1, vector float x2, vector unsigned int valid,
    vector float *out_C, vector float *out_P) {
  const vector float v_zero = spu_splats(0.0f);
  const vector float v_half = spu_splats(0.5f);
  const vector float v_1p5 = spu_splats(1.5f);
  const vector float v_0p3536 = spu_splats(0.3536f);
  const vector float v_87p33 = spu_splats(87.33f);
  const vector float v_inv_2sqrtpi = spu_splats(0.28209479177387814f);
  const vector unsigned int v_sign_mask = spu_splats(0x80000000u);

  vector float y1 = spu_sel(x1, v_zero, v_sign_mask);
  vector float y2 = spu_sel(x2, v_zero, v_sign_mask);

  vector unsigned int gt1 = spu_cmpgt(y1, v_1p5);
  vector unsigned int gt2 = spu_cmpgt(y2, v_1p5);

  unsigned int any_gt = spu_extract(spu_gather(spu_or(gt1, gt2)), 0);
  unsigned int any_le = spu_extract(spu_gather(spu_nand(gt1, gt2)), 0);

  vector float e1 = v_zero;
  vector float e2 = v_zero;
  vector float Sq1_le = v_zero;
  vector float Kdfq2_le = v_zero;
  vector float Sq1_gt = v_zero;
  vector float Kdfq2_gt = v_zero;

  if (__builtin_expect(any_le != 0u, 1)) {
    vector float ye1 = spu_sel(y1, v_zero, gt1);
    vector float ye2 = spu_sel(y2, v_zero, gt2);
    e1 = v_half_erf(ye1);
    e2 = v_half_erf(ye2);
    Sq1_le = spu_mul(S, spu_sub(v_half, e1));
    Kdfq2_le = spu_mul(Kdf, spu_sub(v_half, e2));
  }

  if (__builtin_expect(any_gt != 0u, 1)) {
    vector float y1_sq = spu_mul(y1, y1);
    vector float y2_sq = spu_mul(y2, y2);
    vector unsigned int y1_smaller = spu_cmpgt(y2_sq, y1_sq);
    vector float ym_sq = spu_sel(y2_sq, y1_sq, y1_smaller);
    unsigned int any_active = spu_extract(spu_gather(spu_cmpgt(v_87p33, ym_sq)), 0);
    if (__builtin_expect(any_active != 0u, 1)) {
      vector float M = spu_sel(Kdf, S, y1_smaller);
      vector float neg_ym_sq = (vector float)spu_xor((vector unsigned int)ym_sq, v_sign_mask);
      vector float W = spu_mul(spu_mul(M, v_inv_2sqrtpi), v_exp_neg(neg_ym_sq));
      vector float ys1 = spu_sel(v_1p5, y1, gt1);
      vector float ys2 = spu_sel(v_1p5, y2, gt2);
      vector float R1 = v_erfc_scaled(ys1);
      vector float R2 = v_erfc_scaled(ys2);
      Sq1_gt = spu_mul(W, R1);
      Kdfq2_gt = spu_mul(W, R2);
    }
  }

  vector float Sq1 = spu_sel(Sq1_le, Sq1_gt, gt1);
  vector float Kdfq2 = spu_sel(Kdfq2_le, Kdfq2_gt, gt2);

  vector unsigned int m_x1_gt0 = spu_cmpgt(x1, v_zero);
  vector unsigned int m_x2_lt0 = spu_cmpgt(v_zero, x2);
  vector unsigned int m_caseC = spu_and(m_x1_gt0, m_x2_lt0);

  /* Case A (x2 >= 0): P = Kdf*q2 - S*q1, C = (S - Kdf) + P */
  vector float Pa = spu_sub(Kdfq2, Sq1);
  Pa = spu_sel(Pa, v_zero, spu_cmpgt(v_zero, Pa));
  vector float Ca = spu_add(diff_SK, Pa);

  /* Case B (x1 <= 0): C = S*q1 - Kdf*q2, P = (Kdf - S) + C */
  vector float Cb = spu_sub(Sq1, Kdfq2);
  Cb = spu_sel(Cb, v_zero, spu_cmpgt(v_zero, Cb));
  vector float Pb = spu_sub(Cb, diff_SK);

  vector float C = spu_sel(Cb, Ca, m_x1_gt0);
  vector float P = spu_sel(Pb, Pa, m_x1_gt0);

  /* Case C (x1 > 0 && x2 < 0): C1 for small |x1|,|x2| avoids ATM cancellation */
  vector float sum_q = spu_add(Sq1, Kdfq2);
  vector float Cc2 = spu_sub(S, sum_q);
  vector float Pc2 = spu_sub(Kdf, sum_q);

  vector unsigned int m_c1 = spu_and(spu_cmpgt(v_0p3536, y1), spu_cmpgt(v_0p3536, y2));
  vector float A_c1 = spu_madd(S, e1, spu_mul(Kdf, e2));
  vector float D_c1 = spu_mul(v_half, diff_SK);
  vector float Cc1 = spu_add(A_c1, D_c1);
  vector float Pc1 = spu_sub(A_c1, D_c1);

  vector float Cc = spu_sel(Cc2, Cc1, m_c1);
  vector float Pc = spu_sel(Pc2, Pc1, m_c1);

  C = spu_sel(C, Cc, m_caseC);
  P = spu_sel(P, Pc, m_caseC);

  C = spu_sel(C, v_zero, spu_cmpgt(v_zero, C));
  P = spu_sel(P, v_zero, spu_cmpgt(v_zero, P));

  *out_C = spu_sel(v_zero, C, valid);
  *out_P = spu_sel(v_zero, P, valid);
}

static void bs_compute_chunk(
    const float *restrict pS, const float *restrict pK, const float *restrict pT,
    float *restrict pC, float *restrict pP,
    uint32_t n_floats, const bs_params_t *p) {
  const vector float v_zero = spu_splats(0.0f);
  const vector float v_one = spu_splats(1.0f);
  const vector float v_r = p->r;
  const vector float v_neg_r = p->neg_r;
  const vector float v_half_s2 = p->half_s2;
  const vector float v_inv_sigma_s2 = p->inv_sigma_s2;

  const vector float *vS = (const vector float *)pS;
  const vector float *vK = (const vector float *)pK;
  const vector float *vT = (const vector float *)pT;
  vector float *vC = (vector float *)pC;
  vector float *vP = (vector float *)pP;

  uint32_t nvec = (n_floats + 3u) >> 2;
  uint32_t i = 0u;

  for (; i + 1u < nvec; i += 2u) {
    vector float S0 = vS[i];
    vector float K0 = vK[i];
    vector float T0 = vT[i];
    vector float S1 = vS[i + 1u];
    vector float K1 = vK[i + 1u];
    vector float T1 = vT[i + 1u];

    vector unsigned int val0 = spu_and(spu_cmpgt(S0, v_zero),
                               spu_and(spu_cmpgt(K0, v_zero), spu_cmpgt(T0, v_zero)));
    vector unsigned int val1 = spu_and(spu_cmpgt(S1, v_zero),
                               spu_and(spu_cmpgt(K1, v_zero), spu_cmpgt(T1, v_zero)));

    S0 = spu_sel(v_one, S0, val0);
    K0 = spu_sel(v_one, K0, val0);
    T0 = spu_sel(v_one, T0, val0);
    S1 = spu_sel(v_one, S1, val1);
    K1 = spu_sel(v_one, K1, val1);
    T1 = spu_sel(v_one, T1, val1);

    vector float inv_sqrt_T0 = v_rsqrt(T0);
    vector float inv_sqrt_T1 = v_rsqrt(T1);

    vector float log_sk0 = v_log_ratio(S0, K0);
    vector float log_sk1 = v_log_ratio(S1, K1);

    vector float df0 = v_exp(spu_mul(v_neg_r, T0));
    vector float df1 = v_exp(spu_mul(v_neg_r, T1));

    vector float inv_v0 = spu_mul(v_inv_sigma_s2, inv_sqrt_T0);
    vector float inv_v1 = spu_mul(v_inv_sigma_s2, inv_sqrt_T1);

    vector float a0 = spu_madd(v_r, T0, log_sk0);
    vector float h0 = spu_mul(v_half_s2, T0);
    vector float a1 = spu_madd(v_r, T1, log_sk1);
    vector float h1 = spu_mul(v_half_s2, T1);

    vector float x1_0 = spu_mul(spu_add(a0, h0), inv_v0);
    vector float x2_0 = spu_mul(spu_sub(a0, h0), inv_v0);
    vector float x1_1 = spu_mul(spu_add(a1, h1), inv_v1);
    vector float x2_1 = spu_mul(spu_sub(a1, h1), inv_v1);

    vector float Kdf0 = spu_mul(K0, df0);
    vector float diff0 = spu_nmsub(K0, df0, S0);
    vector float Kdf1 = spu_mul(K1, df1);
    vector float diff1 = spu_nmsub(K1, df1, S1);

    bs_finish_vec(S0, Kdf0, diff0, x1_0, x2_0, val0, &vC[i], &vP[i]);
    bs_finish_vec(S1, Kdf1, diff1, x1_1, x2_1, val1, &vC[i + 1u], &vP[i + 1u]);
  }

  if (i < nvec) {
    vector float S0 = vS[i];
    vector float K0 = vK[i];
    vector float T0 = vT[i];
    vector unsigned int val0 = spu_and(spu_cmpgt(S0, v_zero),
                               spu_and(spu_cmpgt(K0, v_zero), spu_cmpgt(T0, v_zero)));
    S0 = spu_sel(v_one, S0, val0);
    K0 = spu_sel(v_one, K0, val0);
    T0 = spu_sel(v_one, T0, val0);

    vector float inv_sqrt_T0 = v_rsqrt(T0);
    vector float log_sk0 = v_log_ratio(S0, K0);
    vector float df0 = v_exp(spu_mul(v_neg_r, T0));
    vector float inv_v0 = spu_mul(v_inv_sigma_s2, inv_sqrt_T0);

    vector float a0 = spu_madd(v_r, T0, log_sk0);
    vector float h0 = spu_mul(v_half_s2, T0);
    vector float x1_0 = spu_mul(spu_add(a0, h0), inv_v0);
    vector float x2_0 = spu_mul(spu_sub(a0, h0), inv_v0);

    vector float Kdf0 = spu_mul(K0, df0);
    vector float diff0 = spu_nmsub(K0, df0, S0);

    bs_finish_vec(S0, Kdf0, diff0, x1_0, x2_0, val0, &vC[i], &vP[i]);
  }
}

static inline void dma_wait_mask(uint32_t mask) {
  mfc_write_tag_mask(mask);
  mfc_read_tag_status_all();
}

static void put_tail_rmw(uint64_t ea_C, uint64_t ea_P,
                         const float *src_C, const float *src_P,
                         uint32_t rem_floats) {
  mfc_get(tail_C, ea_C, 16u, TAG_TAIL, 0u, 0u);
  mfc_get(tail_P, ea_P, 16u, TAG_TAIL, 0u, 0u);
  dma_wait_mask(1u << TAG_TAIL);
  for (uint32_t j = 0u; j < rem_floats; ++j) {
    tail_C[j] = src_C[j];
    tail_P[j] = src_P[j];
  }
  mfc_put(tail_C, ea_C, 16u, TAG_TAIL, 0u, 0u);
  mfc_put(tail_P, ea_P, 16u, TAG_TAIL, 0u, 0u);
  dma_wait_mask(1u << TAG_TAIL);
}

static void span_get_staged(void *dst, void *stage, uint64_t ea, uint32_t bytes) {
  uint64_t base = ea & ~15ull;
  uint32_t skip = (uint32_t)(ea - base);
  uint32_t need = (bytes + skip + 15u) & ~15u;
  mfc_get(stage, base, need, TAG_TAIL, 0u, 0u);
  dma_wait_mask(1u << TAG_TAIL);
  memcpy(dst, (const unsigned char *)stage + skip, bytes);
}

static void span_put_staged(const void *src, void *stage, uint64_t ea, uint32_t bytes) {
  uint64_t base = ea & ~15ull;
  uint32_t skip = (uint32_t)(ea - base);
  uint32_t need = (bytes + skip + 15u) & ~15u;
  if (skip || (bytes & 15u)) {
    mfc_get(stage, base, need, TAG_TAIL, 0u, 0u);
    dma_wait_mask(1u << TAG_TAIL);
  }
  memcpy((unsigned char *)stage + skip, src, bytes);
  mfc_put(stage, base, need, TAG_TAIL, 0u, 0u);
  dma_wait_mask(1u << TAG_TAIL);
}

static void zero_outputs_aligned(uint64_t ea_C, uint64_t ea_P, uint64_t count) {
  memset(buf_C[0], 0, CHUNK_BYTES);
  uint64_t done = 0u;
  uint32_t b = 0u;
  uint32_t pending = 0u;
  while (done < count) {
    uint64_t rem_all = count - done;
    uint32_t cn = rem_all > CHUNK_FLOATS ? CHUNK_FLOATS : (uint32_t)rem_all;
    uint32_t full_bytes = (cn & ~3u) * 4u;
    uint32_t rem_floats = cn & 3u;
    uint64_t byte_off = done * 4u;
    uint32_t tag = (b == 0u) ? TAG_PUT0 : TAG_PUT1;
    uint32_t tmask = 1u << tag;
    if (pending & tmask) {
      dma_wait_mask(tmask);
      pending &= ~tmask;
    }
    if (full_bytes > 0u) {
      mfc_put(buf_C[0], ea_C + byte_off, full_bytes, tag, 0u, 0u);
      mfc_put(buf_C[0], ea_P + byte_off, full_bytes, tag, 0u, 0u);
      pending |= tmask;
    }
    if (rem_floats > 0u) {
      put_tail_rmw(ea_C + byte_off + full_bytes,
                   ea_P + byte_off + full_bytes,
                   buf_C[0], buf_C[0], rem_floats);
    }
    done += cn;
    b ^= 1u;
  }
  if (pending) dma_wait_mask(pending);
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t n = c->n;
  uint32_t nspe = c->spe_count;
  uint32_t spe = c->spe_index;
  if (n == 0u || nspe == 0u || spe >= nspe) return 0;

  uint64_t ea_S = c->ea_in[0];
  uint64_t ea_K = c->ea_in[1];
  uint64_t ea_T = c->ea_in[2];
  uint64_t ea_C = c->ea_out[0];
  uint64_t ea_P = c->ea_out[1];

  double dr = (double)c->fparam[0];
  double dsigma = (double)c->fparam[1];
  int sigma_ok = (dsigma > 0.0);

  bs_params_t params;
  if (sigma_ok) {
    params.r = spu_splats((float)dr);
    params.neg_r = spu_splats((float)(-dr));
    params.half_s2 = spu_splats((float)(0.5 * dsigma * dsigma));
    params.inv_sigma_s2 = spu_splats((float)(0.70710678118654752440 / dsigma));
  }

  /* Safe fallback if any base effective address is not 16-byte aligned */
  if (((ea_S | ea_K | ea_T | ea_C | ea_P) & 15ull) != 0ull) {
    if (spe != 0u) return 0;
    const uint32_t safe_chunk = 1024u;
    if (!sigma_ok) {
      memset(buf_C[0], 0, safe_chunk * 4u);
      for (uint64_t off = 0u; off < n; off += safe_chunk) {
        uint32_t cn = (n - off > safe_chunk) ? safe_chunk : (uint32_t)(n - off);
        span_put_staged(buf_C[0], buf_C[1], ea_C + off * 4u, cn * 4u);
        span_put_staged(buf_C[0], buf_P[1], ea_P + off * 4u, cn * 4u);
      }
      return 0;
    }
    for (uint64_t off = 0u; off < n; off += safe_chunk) {
      uint32_t cn = (n - off > safe_chunk) ? safe_chunk : (uint32_t)(n - off);
      span_get_staged(buf_S[0], buf_S[1], ea_S + off * 4u, cn * 4u);
      span_get_staged(buf_K[0], buf_K[1], ea_K + off * 4u, cn * 4u);
      span_get_staged(buf_T[0], buf_T[1], ea_T + off * 4u, cn * 4u);
      bs_compute_chunk(buf_S[0], buf_K[0], buf_T[0], buf_C[0], buf_P[0], cn, &params);
      span_put_staged(buf_C[0], buf_C[1], ea_C + off * 4u, cn * 4u);
      span_put_staged(buf_P[0], buf_P[1], ea_P + off * 4u, cn * 4u);
    }
    return 0;
  }

  /* Partition in 32-float (128-byte cacheline) blocks so SPE slices never share a 16B DMA block */
  uint64_t num_blocks = (n + 31ull) >> 5;
  uint64_t b_begin = 0u, b_count = 0u;
  cb_slice(num_blocks, spe, nspe, &b_begin, &b_count);
  if (b_count == 0u) return 0;

  uint64_t i_begin = b_begin << 5;
  uint64_t i_end = (b_begin + b_count) << 5;
  if (i_end > n) i_end = n;
  if (i_begin >= i_end) return 0;

  uint64_t count = i_end - i_begin;
  uint64_t base_off = i_begin * 4u;
  ea_S += base_off;
  ea_K += base_off;
  ea_T += base_off;
  ea_C += base_off;
  ea_P += base_off;

  if (!sigma_ok) {
    zero_outputs_aligned(ea_C, ea_P, count);
    return 0;
  }

  /* Double-buffered DMA pipeline: overlap GET(k+1) and PUT(k-1) with compute(k) */
  uint64_t num_chunks = (count + (uint64_t)CHUNK_FLOATS - 1ull) / (uint64_t)CHUNK_FLOATS;
  uint32_t put_pending[2] = {0u, 0u};

  /* Issue initial GET for chunk 0 into buffer 0 */
  {
    uint32_t cn0 = (count > CHUNK_FLOATS) ? CHUNK_FLOATS : (uint32_t)count;
    uint32_t gbytes0 = ((cn0 * 4u) + 15u) & ~15u;
    mfc_get(buf_S[0], ea_S, gbytes0, TAG_GET0, 0u, 0u);
    mfc_get(buf_K[0], ea_K, gbytes0, TAG_GET0, 0u, 0u);
    mfc_get(buf_T[0], ea_T, gbytes0, TAG_GET0, 0u, 0u);
  }

  for (uint64_t k = 0u; k < num_chunks; ++k) {
    uint32_t b = (uint32_t)(k & 1u);
    uint32_t nb = b ^ 1u;
    uint32_t get_tag_b = (b == 0u) ? TAG_GET0 : TAG_GET1;
    uint32_t get_tag_nb = (nb == 0u) ? TAG_GET0 : TAG_GET1;
    uint32_t put_tag_b = (b == 0u) ? TAG_PUT0 : TAG_PUT1;

    uint64_t off_k = k * (uint64_t)CHUNK_FLOATS;
    uint64_t rem_k = count - off_k;
    uint32_t cn = (rem_k > CHUNK_FLOATS) ? CHUNK_FLOATS : (uint32_t)rem_k;

    /* Prefetch next chunk into the other input buffer (already consumed) */
    if (k + 1u < num_chunks) {
      uint64_t off_n = (k + 1u) * (uint64_t)CHUNK_FLOATS;
      uint64_t rem_n = count - off_n;
      uint32_t cn_n = (rem_n > CHUNK_FLOATS) ? CHUNK_FLOATS : (uint32_t)rem_n;
      uint32_t gbytes_n = ((cn_n * 4u) + 15u) & ~15u;
      uint64_t boff_n = off_n * 4u;
      mfc_get(buf_S[nb], ea_S + boff_n, gbytes_n, get_tag_nb, 0u, 0u);
      mfc_get(buf_K[nb], ea_K + boff_n, gbytes_n, get_tag_nb, 0u, 0u);
      mfc_get(buf_T[nb], ea_T + boff_n, gbytes_n, get_tag_nb, 0u, 0u);
    }

    /* Wait for current GET and any prior PUT from output buffer b */
    uint32_t wait_mask = 1u << get_tag_b;
    if (put_pending[b]) {
      wait_mask |= (1u << put_tag_b);
      put_pending[b] = 0u;
    }
    dma_wait_mask(wait_mask);

    /* Compute Black-Scholes call and put for chunk k */
    bs_compute_chunk(buf_S[b], buf_K[b], buf_T[b], buf_C[b], buf_P[b], cn, &params);

    /* Issue PUT for chunk k */
    uint32_t full_floats = cn & ~3u;
    uint32_t full_bytes = full_floats * 4u;
    uint32_t rem_floats = cn & 3u;
    uint64_t boff_k = off_k * 4u;

    if (full_bytes > 0u) {
      mfc_put(buf_C[b], ea_C + boff_k, full_bytes, put_tag_b, 0u, 0u);
      mfc_put(buf_P[b], ea_P + boff_k, full_bytes, put_tag_b, 0u, 0u);
      put_pending[b] = 1u;
    }
    if (rem_floats > 0u) {
      put_tail_rmw(ea_C + boff_k + full_bytes,
                   ea_P + boff_k + full_bytes,
                   buf_C[b] + full_floats,
                   buf_P[b] + full_floats,
                   rem_floats);
    }
  }

  uint32_t final_mask = (put_pending[0] ? (1u << TAG_PUT0) : 0u) |
                        (put_pending[1] ? (1u << TAG_PUT1) : 0u);
  if (final_mask) dma_wait_mask(final_mask);

  return 0;
}
