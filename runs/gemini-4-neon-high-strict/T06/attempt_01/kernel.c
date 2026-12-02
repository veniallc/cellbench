#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

/* ============================================================================
 * Static Local Store Buffers (total static BSS + data ~ 154 KiB)
 *   dma_pool   : 128 KiB (3x32 KiB triple-buf for N<=4096, 2x64 KiB for N=8192)
 *   tmp_re/im  :   4 KiB (scratch for fft32 / fft64 / fft128)
 *   tw128_re/im:   4 KiB (pre-splatted W_128^k shared by fft32/fft64/fft128)
 *   tw_base    :  16 KiB (W_{N/4}^k for Four-Step twiddle factorization)
 *   tw_lane    :   2 KiB (W_N^{l*kr} for l=0..3, kr=0..R-1)
 * ============================================================================ */

static vec_float4 dma_pool[8192] __attribute__((aligned(128)));
static vec_float4 tmp_re[128] __attribute__((aligned(128)));
static vec_float4 tmp_im[128] __attribute__((aligned(128)));

static vec_float4 tw128_re[128] __attribute__((aligned(128)));
static vec_float4 tw128_im[128] __attribute__((aligned(128)));

static float tw_base_re[2048] __attribute__((aligned(128)));
static float tw_base_im[2048] __attribute__((aligned(128)));

static union {
  vec_float4 v[64];
  float f[64][4];
} tw_lane_re_u __attribute__((aligned(128))),
  tw_lane_im_u __attribute__((aligned(128)));

static int small_tw_ready = 0;
static uint64_t cached_n = 0;

/* Shuffle patterns (big-endian SPU byte indexing) */
static const vec_uchar16 SHUF_RE  = { 0,1,2,3, 8,9,10,11, 16,17,18,19, 24,25,26,27 };
static const vec_uchar16 SHUF_IM  = { 4,5,6,7, 12,13,14,15, 20,21,22,23, 28,29,30,31 };
static const vec_uchar16 SHUF_LO  = { 0,1,2,3, 16,17,18,19, 4,5,6,7, 20,21,22,23 };
static const vec_uchar16 SHUF_HI  = { 8,9,10,11, 24,25,26,27, 12,13,14,15, 28,29,30,31 };
static const vec_uchar16 SHUF_W01 = { 0,1,2,3, 4,5,6,7, 16,17,18,19, 20,21,22,23 };
static const vec_uchar16 SHUF_W23 = { 8,9,10,11, 12,13,14,15, 24,25,26,27, 28,29,30,31 };

/* ============================================================================
 * Exact Double-Precision Trig & Twiddle Generation (zero libm calls)
 * ============================================================================ */

static double poly_cos(double x) {
  double x2 = x * x;
  double p = 1.0 / 20922789888000.0;
  p = p * x2 - 1.0 / 87178291200.0;
  p = p * x2 + 1.0 / 479001600.0;
  p = p * x2 - 1.0 / 3628800.0;
  p = p * x2 + 1.0 / 40320.0;
  p = p * x2 - 1.0 / 720.0;
  p = p * x2 + 1.0 / 24.0;
  p = p * x2 - 0.5;
  return p * x2 + 1.0;
}

static double poly_sin(double x) {
  double x2 = x * x;
  double p = 1.0 / 355687428096000.0;
  p = p * x2 - 1.0 / 1307674368000.0;
  p = p * x2 + 1.0 / 6227020800.0;
  p = p * x2 - 1.0 / 39916800.0;
  p = p * x2 + 1.0 / 362880.0;
  p = p * x2 - 1.0 / 5040.0;
  p = p * x2 + 1.0 / 120.0;
  p = p * x2 - 1.0 / 6.0;
  return x * (p * x2 + 1.0);
}

/* Compute W_M^k = exp(-2*pi*i*k/M) in IEEE double precision for power-of-2 M >= 4 */
static void twiddle_exact(uint32_t k, uint32_t M, double *out_re, double *out_im) {
  k &= (M - 1u);
  uint32_t q = M >> 2;
  uint32_t oct = M >> 3;
  uint32_t quad = k / q;
  uint32_t rem = k & (q - 1u);
  double c, s;
  if (rem == 0u) {
    c = 1.0;
    s = 0.0;
  } else if (rem <= oct) {
    double x = (6.283185307179586476925286766559 * (double)rem) / (double)M;
    c = poly_cos(x);
    s = poly_sin(x);
  } else {
    double x = (6.283185307179586476925286766559 * (double)(q - rem)) / (double)M;
    c = poly_sin(x);
    s = poly_cos(x);
  }
  double cv, sv;
  switch (quad) {
    case 0u: cv =  c; sv =  s; break;
    case 1u: cv = -s; sv =  c; break;
    case 2u: cv = -c; sv = -s; break;
    default: cv =  s; sv = -c; break;
  }
  *out_re = cv;
  *out_im = -sv;
}

static void init_small_twiddles(void) {
  if (small_tw_ready) return;
  for (uint32_t k = 0; k < 128u; ++k) {
    double re, im;
    twiddle_exact(k, 128u, &re, &im);
    tw128_re[k] = spu_splats((float)re);
    tw128_im[k] = spu_splats((float)im);
  }
  small_tw_ready = 1;
}

static void init_n_twiddles(uint64_t N) {
  if (N == cached_n) return;
  uint32_t n32 = (uint32_t)N;
  uint32_t m_base = n32 >> 2;
  uint32_t R;
  if (n32 <= 512u) R = 16u;
  else if (n32 <= 2048u) R = 32u;
  else R = 64u;

  for (uint32_t k = 0; k < m_base; ++k) {
    double re, im;
    twiddle_exact(k, m_base, &re, &im);
    tw_base_re[k] = (float)re;
    tw_base_im[k] = (float)im;
  }
  for (uint32_t kr = 0; kr < R; ++kr) {
    tw_lane_re_u.f[kr][0] = 1.0f;
    tw_lane_im_u.f[kr][0] = 0.0f;
    for (uint32_t l = 1u; l < 4u; ++l) {
      double re, im;
      twiddle_exact(kr * l, n32, &re, &im);
      tw_lane_re_u.f[kr][l] = (float)re;
      tw_lane_im_u.f[kr][l] = (float)im;
    }
  }
  cached_n = N;
}

/* ============================================================================
 * SIMD Butterfly & Matrix Macros
 * ============================================================================ */

#define CMUL(yr, yi, ar, ai, br, bi) do { \
  vec_float4 _cm_t1 = spu_mul((ai), (bi)); \
  vec_float4 _cm_t2 = spu_mul((ai), (br)); \
  vec_float4 _cm_yr = spu_msub((ar), (br), _cm_t1); \
  (yi) = spu_madd((ar), (bi), _cm_t2); \
  (yr) = _cm_yr; \
} while (0)

#define MUL_W8_1(r, i) do { \
  const vec_float4 _w81_c8 = spu_splats(0.70710678118654752440f); \
  vec_float4 _w81_r = spu_mul(_w81_c8, spu_add((r), (i))); \
  vec_float4 _w81_i = spu_mul(_w81_c8, spu_sub((i), (r))); \
  (r) = _w81_r; \
  (i) = _w81_i; \
} while (0)

#define MUL_W8_3(r, i) do { \
  const vec_float4 _w83_c8  = spu_splats(0.70710678118654752440f); \
  const vec_float4 _w83_nc8 = spu_splats(-0.70710678118654752440f); \
  vec_float4 _w83_r = spu_mul(_w83_c8, spu_sub((i), (r))); \
  vec_float4 _w83_i = spu_mul(_w83_nc8, spu_add((r), (i))); \
  (r) = _w83_r; \
  (i) = _w83_i; \
} while (0)

#define MUL_NEG_I(r, i) do { \
  const vec_float4 _ni_z = spu_splats(0.0f); \
  vec_float4 _ni_r = (i); \
  vec_float4 _ni_i = spu_sub(_ni_z, (r)); \
  (r) = _ni_r; \
  (i) = _ni_i; \
} while (0)

#define RADIX4(x0r, x0i, x1r, x1i, x2r, x2i, x3r, x3i, \
               y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i) do { \
  vec_float4 _r4_t0r = spu_add((x0r), (x2r)); \
  vec_float4 _r4_t0i = spu_add((x0i), (x2i)); \
  vec_float4 _r4_t1r = spu_sub((x0r), (x2r)); \
  vec_float4 _r4_t1i = spu_sub((x0i), (x2i)); \
  vec_float4 _r4_t2r = spu_add((x1r), (x3r)); \
  vec_float4 _r4_t2i = spu_add((x1i), (x3i)); \
  vec_float4 _r4_t3r = spu_sub((x1r), (x3r)); \
  vec_float4 _r4_t3i = spu_sub((x1i), (x3i)); \
  (y0r) = spu_add(_r4_t0r, _r4_t2r); \
  (y0i) = spu_add(_r4_t0i, _r4_t2i); \
  (y2r) = spu_sub(_r4_t0r, _r4_t2r); \
  (y2i) = spu_sub(_r4_t0i, _r4_t2i); \
  (y1r) = spu_add(_r4_t1r, _r4_t3i); \
  (y1i) = spu_sub(_r4_t1i, _r4_t3r); \
  (y3r) = spu_sub(_r4_t1r, _r4_t3i); \
  (y3i) = spu_add(_r4_t1i, _r4_t3r); \
} while (0)

#define RADIX8(x0r, x0i, x1r, x1i, x2r, x2i, x3r, x3i, \
               x4r, x4i, x5r, x5i, x6r, x6i, x7r, x7i, \
               y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i, \
               y4r, y4i, y5r, y5i, y6r, y6i, y7r, y7i) do { \
  vec_float4 _r8_e0r, _r8_e0i, _r8_e1r, _r8_e1i, _r8_e2r, _r8_e2i, _r8_e3r, _r8_e3i; \
  vec_float4 _r8_o0r, _r8_o0i, _r8_o1r, _r8_o1i, _r8_o2r, _r8_o2i, _r8_o3r, _r8_o3i; \
  RADIX4((x0r), (x0i), (x2r), (x2i), (x4r), (x4i), (x6r), (x6i), \
         _r8_e0r, _r8_e0i, _r8_e1r, _r8_e1i, _r8_e2r, _r8_e2i, _r8_e3r, _r8_e3i); \
  RADIX4((x1r), (x1i), (x3r), (x3i), (x5r), (x5i), (x7r), (x7i), \
         _r8_o0r, _r8_o0i, _r8_o1r, _r8_o1i, _r8_o2r, _r8_o2i, _r8_o3r, _r8_o3i); \
  const vec_float4 _r8_c8  = spu_splats(0.70710678118654752440f); \
  const vec_float4 _r8_nc8 = spu_splats(-0.70710678118654752440f); \
  vec_float4 _r8_u1r = spu_mul(_r8_c8,  spu_add(_r8_o1r, _r8_o1i)); \
  vec_float4 _r8_u1i = spu_mul(_r8_c8,  spu_sub(_r8_o1i, _r8_o1r)); \
  vec_float4 _r8_u3r = spu_mul(_r8_c8,  spu_sub(_r8_o3i, _r8_o3r)); \
  vec_float4 _r8_u3i = spu_mul(_r8_nc8, spu_add(_r8_o3r, _r8_o3i)); \
  (y0r) = spu_add(_r8_e0r, _r8_o0r); (y0i) = spu_add(_r8_e0i, _r8_o0i); \
  (y4r) = spu_sub(_r8_e0r, _r8_o0r); (y4i) = spu_sub(_r8_e0i, _r8_o0i); \
  (y1r) = spu_add(_r8_e1r, _r8_u1r); (y1i) = spu_add(_r8_e1i, _r8_u1i); \
  (y5r) = spu_sub(_r8_e1r, _r8_u1r); (y5i) = spu_sub(_r8_e1i, _r8_u1i); \
  (y2r) = spu_add(_r8_e2r, _r8_o2i); (y2i) = spu_sub(_r8_e2i, _r8_o2r); \
  (y6r) = spu_sub(_r8_e2r, _r8_o2i); (y6i) = spu_add(_r8_e2i, _r8_o2r); \
  (y3r) = spu_add(_r8_e3r, _r8_u3r); (y3i) = spu_add(_r8_e3i, _r8_u3i); \
  (y7r) = spu_sub(_r8_e3r, _r8_u3r); (y7i) = spu_sub(_r8_e3i, _r8_u3i); \
} while (0)

#define TRANSPOSE4X4(a0, a1, a2, a3, b0, b1, b2, b3) do { \
  vec_float4 _tr_t0 = spu_shuffle((a0), (a1), SHUF_LO); \
  vec_float4 _tr_t1 = spu_shuffle((a0), (a1), SHUF_HI); \
  vec_float4 _tr_t2 = spu_shuffle((a2), (a3), SHUF_LO); \
  vec_float4 _tr_t3 = spu_shuffle((a2), (a3), SHUF_HI); \
  (b0) = spu_shuffle(_tr_t0, _tr_t2, SHUF_W01); \
  (b1) = spu_shuffle(_tr_t0, _tr_t2, SHUF_W23); \
  (b2) = spu_shuffle(_tr_t1, _tr_t3, SHUF_W01); \
  (b3) = spu_shuffle(_tr_t1, _tr_t3, SHUF_W23); \
} while (0)

#define LOAD_AOS(ptr, r_out, i_out) do { \
  vec_float4 _la_v0 = (ptr)[0]; \
  vec_float4 _la_v1 = (ptr)[1]; \
  (r_out) = spu_shuffle(_la_v0, _la_v1, SHUF_RE); \
  (i_out) = spu_shuffle(_la_v0, _la_v1, SHUF_IM); \
} while (0)

#define STORE_AOS(ptr, r_in, i_in) do { \
  (ptr)[0] = spu_shuffle((r_in), (i_in), SHUF_LO); \
  (ptr)[1] = spu_shuffle((r_in), (i_in), SHUF_HI); \
} while (0)

#define APPLY_TW_4STEP(kr, idx, mask, xr, xi) do { \
  vec_float4 _tw_br = spu_splats(tw_base_re[(idx) & (mask)]); \
  vec_float4 _tw_bi = spu_splats(tw_base_im[(idx) & (mask)]); \
  vec_float4 _tw_wr, _tw_wi; \
  CMUL(_tw_wr, _tw_wi, _tw_br, _tw_bi, tw_lane_re_u.v[(kr)], tw_lane_im_u.v[(kr)]); \
  CMUL((xr), (xi), (xr), (xi), _tw_wr, _tw_wi); \
} while (0)

/* ============================================================================
 * In-Register 16-Point 4-Way SIMD FFT (4x4 Radix-4)
 * ============================================================================ */

static inline void fft16_inplace_vecs(vec_float4 *re, vec_float4 *im) {
  vec_float4 a0r, a0i, a1r, a1i, a2r, a2i, a3r, a3i;
  vec_float4 b0r, b0i, b1r, b1i, b2r, b2i, b3r, b3i;
  vec_float4 c0r, c0i, c1r, c1i, c2r, c2i, c3r, c3i;
  vec_float4 d0r, d0i, d1r, d1i, d2r, d2i, d3r, d3i;

  RADIX4(re[0], im[0], re[4], im[4], re[8],  im[8],  re[12], im[12],
         a0r, a0i, a1r, a1i, a2r, a2i, a3r, a3i);
  RADIX4(re[1], im[1], re[5], im[5], re[9],  im[9],  re[13], im[13],
         b0r, b0i, b1r, b1i, b2r, b2i, b3r, b3i);
  RADIX4(re[2], im[2], re[6], im[6], re[10], im[10], re[14], im[14],
         c0r, c0i, c1r, c1i, c2r, c2i, c3r, c3i);
  RADIX4(re[3], im[3], re[7], im[7], re[11], im[11], re[15], im[15],
         d0r, d0i, d1r, d1i, d2r, d2i, d3r, d3i);

  const vec_float4 c1  = spu_splats(0.92387953251128675613f);
  const vec_float4 ns1 = spu_splats(-0.38268343236508977173f);
  const vec_float4 s1  = spu_splats(0.38268343236508977173f);
  const vec_float4 nc1 = spu_splats(-0.92387953251128675613f);

  /* q = 1: W_16^1, W_16^2 = W_8^1, W_16^3 */
  CMUL(b1r, b1i, b1r, b1i, c1, ns1);
  MUL_W8_1(b2r, b2i);
  CMUL(b3r, b3i, b3r, b3i, s1, nc1);

  /* q = 2: W_16^2 = W_8^1, W_16^4 = -i, W_16^6 = W_8^3 */
  MUL_W8_1(c1r, c1i);
  MUL_NEG_I(c2r, c2i);
  MUL_W8_3(c3r, c3i);

  /* q = 3: W_16^3, W_16^6 = W_8^3, W_16^9 = -W_16^1 */
  CMUL(d1r, d1i, d1r, d1i, s1, nc1);
  MUL_W8_3(d2r, d2i);
  CMUL(d3r, d3i, d3r, d3i, nc1, s1);

  RADIX4(a0r, a0i, b0r, b0i, c0r, c0i, d0r, d0i,
         re[0], im[0], re[4], im[4], re[8],  im[8],  re[12], im[12]);
  RADIX4(a1r, a1i, b1r, b1i, c1r, c1i, d1r, d1i,
         re[1], im[1], re[5], im[5], re[9],  im[9],  re[13], im[13]);
  RADIX4(a2r, a2i, b2r, b2i, c2r, c2i, d2r, d2i,
         re[2], im[2], re[6], im[6], re[10], im[10], re[14], im[14]);
  RADIX4(a3r, a3i, b3r, b3i, c3r, c3i, d3r, d3i,
         re[3], im[3], re[7], im[7], re[11], im[11], re[15], im[15]);
}

/* ============================================================================
 * Step 2: In-Place Square AoSoA-4 Matrix Transpose (4x4 Complex Blocks)
 * ============================================================================ */

static void transpose_square_in_place(vec_float4 *base, uint32_t dim, uint32_t s) {
  uint32_t nb = dim >> 2;
  uint32_t s2 = s + s;
  uint32_t s3 = s2 + s;

  for (uint32_t br = 0; br < nb; ++br) {
    /* Diagonal block (br, br) */
    vec_float4 *pd = base + (4u * br) * s + 2u * br;
    vec_float4 dr0 = pd[0],      di0 = pd[1];
    vec_float4 dr1 = pd[s],      di1 = pd[s + 1];
    vec_float4 dr2 = pd[s2],     di2 = pd[s2 + 1];
    vec_float4 dr3 = pd[s3],     di3 = pd[s3 + 1];
    vec_float4 tdr0, tdr1, tdr2, tdr3, tdi0, tdi1, tdi2, tdi3;
    TRANSPOSE4X4(dr0, dr1, dr2, dr3, tdr0, tdr1, tdr2, tdr3);
    TRANSPOSE4X4(di0, di1, di2, di3, tdi0, tdi1, tdi2, tdi3);
    pd[0]      = tdr0; pd[1]      = tdi0;
    pd[s]      = tdr1; pd[s + 1]  = tdi1;
    pd[s2]     = tdr2; pd[s2 + 1] = tdi2;
    pd[s3]     = tdr3; pd[s3 + 1] = tdi3;

    /* Off-diagonal pairs (br, bc) <-> (bc, br) */
    for (uint32_t bc = br + 1u; bc < nb; ++bc) {
      vec_float4 *pa = base + (4u * br) * s + 2u * bc;
      vec_float4 *pb = base + (4u * bc) * s + 2u * br;

      vec_float4 ar0 = pa[0],  ai0 = pa[1];
      vec_float4 ar1 = pa[s],  ai1 = pa[s + 1];
      vec_float4 ar2 = pa[s2], ai2 = pa[s2 + 1];
      vec_float4 ar3 = pa[s3], ai3 = pa[s3 + 1];

      vec_float4 br0 = pb[0],  bi0 = pb[1];
      vec_float4 br1 = pb[s],  bi1 = pb[s + 1];
      vec_float4 br2 = pb[s2], bi2 = pb[s2 + 1];
      vec_float4 br3 = pb[s3], bi3 = pb[s3 + 1];

      vec_float4 tar0, tar1, tar2, tar3, tai0, tai1, tai2, tai3;
      vec_float4 tbr0, tbr1, tbr2, tbr3, tbi0, tbi1, tbi2, tbi3;

      TRANSPOSE4X4(ar0, ar1, ar2, ar3, tar0, tar1, tar2, tar3);
      TRANSPOSE4X4(ai0, ai1, ai2, ai3, tai0, tai1, tai2, tai3);
      TRANSPOSE4X4(br0, br1, br2, br3, tbr0, tbr1, tbr2, tbr3);
      TRANSPOSE4X4(bi0, bi1, bi2, bi3, tbi0, tbi1, tbi2, tbi3);

      pb[0]      = tar0; pb[1]      = tai0;
      pb[s]      = tar1; pb[s + 1]  = tai1;
      pb[s2]     = tar2; pb[s2 + 1] = tai2;
      pb[s3]     = tar3; pb[s3 + 1] = tai3;

      pa[0]      = tbr0; pa[1]      = tbi0;
      pa[s]      = tbr1; pa[s + 1]  = tbi1;
      pa[s2]     = tbr2; pa[s2 + 1] = tbi2;
      pa[s3]     = tbr3; pa[s3 + 1] = tbi3;
    }
  }
}

/* ============================================================================
 * Step 1 Kernels: AoS Load -> R-point Column FFT -> Four-Step Twiddle -> AoSoA-4
 * ============================================================================ */

static void step1_r16(vec_float4 *buf, uint32_t C, uint32_t base_mask) {
  uint32_t stride = C >> 1;
  uint32_t nb = C >> 2;
  vec_float4 re[16], im[16];

  for (uint32_t b = 0; b < nb; ++b) {
    vec_float4 *col = buf + 2u * b;
    for (uint32_t r = 0; r < 16u; ++r) {
      LOAD_AOS(col + r * stride, re[r], im[r]);
    }
    fft16_inplace_vecs(re, im);

    col[0] = re[0];
    col[1] = im[0];
    if (b == 0u) {
      for (uint32_t kr = 1u; kr < 16u; ++kr) {
        vec_float4 xr = re[kr], xi = im[kr];
        CMUL(xr, xi, xr, xi, tw_lane_re_u.v[kr], tw_lane_im_u.v[kr]);
        col[kr * stride + 0] = xr;
        col[kr * stride + 1] = xi;
      }
    } else {
      uint32_t idx = b;
      for (uint32_t kr = 1u; kr < 16u; ++kr) {
        vec_float4 xr = re[kr], xi = im[kr];
        APPLY_TW_4STEP(kr, idx, base_mask, xr, xi);
        col[kr * stride + 0] = xr;
        col[kr * stride + 1] = xi;
        idx += b;
      }
    }
  }
}

static void step1_r32(vec_float4 *buf, uint32_t C, uint32_t base_mask) {
  uint32_t stride = C >> 1;
  uint32_t nb = C >> 2;
  uint32_t s8 = 8u * stride;
  uint32_t s16 = 16u * stride;
  uint32_t s24 = 24u * stride;

  for (uint32_t b = 0; b < nb; ++b) {
    vec_float4 *col = buf + 2u * b;

    /* Pass 1: 8 x radix-4 + W_32^{q * kp} */
    for (uint32_t q = 0; q < 8u; ++q) {
      vec_float4 *p = col + q * stride;
      vec_float4 x0r, x0i, x1r, x1i, x2r, x2i, x3r, x3i;
      vec_float4 y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i;
      LOAD_AOS(p,       x0r, x0i);
      LOAD_AOS(p + s8,  x1r, x1i);
      LOAD_AOS(p + s16, x2r, x2i);
      LOAD_AOS(p + s24, x3r, x3i);
      RADIX4(x0r, x0i, x1r, x1i, x2r, x2i, x3r, x3i,
             y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i);
      if (q > 0u) {
        uint32_t w1 = 4u * q;
        uint32_t w2 = 8u * q;
        uint32_t w3 = 12u * q;
        CMUL(y1r, y1i, y1r, y1i, tw128_re[w1], tw128_im[w1]);
        CMUL(y2r, y2i, y2r, y2i, tw128_re[w2], tw128_im[w2]);
        CMUL(y3r, y3i, y3r, y3i, tw128_re[w3], tw128_im[w3]);
      }
      tmp_re[q]      = y0r; tmp_im[q]      = y0i;
      tmp_re[8u + q] = y1r; tmp_im[8u + q] = y1i;
      tmp_re[16u + q]= y2r; tmp_im[16u + q]= y2i;
      tmp_re[24u + q]= y3r; tmp_im[24u + q]= y3i;
    }

    /* Pass 2: 4 x radix-8 + Four-Step twiddle */
    uint32_t step4 = 4u * b;
    for (uint32_t kp = 0; kp < 4u; ++kp) {
      vec_float4 *tr = tmp_re + 8u * kp;
      vec_float4 *ti = tmp_im + 8u * kp;
      vec_float4 z0r, z0i, z1r, z1i, z2r, z2i, z3r, z3i;
      vec_float4 z4r, z4i, z5r, z5i, z6r, z6i, z7r, z7i;
      RADIX8(tr[0], ti[0], tr[1], ti[1], tr[2], ti[2], tr[3], ti[3],
             tr[4], ti[4], tr[5], ti[5], tr[6], ti[6], tr[7], ti[7],
             z0r, z0i, z1r, z1i, z2r, z2i, z3r, z3i,
             z4r, z4i, z5r, z5i, z6r, z6i, z7r, z7i);

      vec_float4 zr[8] = { z0r, z1r, z2r, z3r, z4r, z5r, z6r, z7r };
      vec_float4 zi[8] = { z0i, z1i, z2i, z3i, z4i, z5i, z6i, z7i };

      if (b == 0u) {
        for (uint32_t kq = 0; kq < 8u; ++kq) {
          uint32_t kr = 4u * kq + kp;
          vec_float4 xr = zr[kq], xi = zi[kq];
          if (kr > 0u) {
            CMUL(xr, xi, xr, xi, tw_lane_re_u.v[kr], tw_lane_im_u.v[kr]);
          }
          col[kr * stride + 0] = xr;
          col[kr * stride + 1] = xi;
        }
      } else {
        uint32_t idx = b * kp;
        for (uint32_t kq = 0; kq < 8u; ++kq) {
          uint32_t kr = 4u * kq + kp;
          vec_float4 xr = zr[kq], xi = zi[kq];
          if (kr > 0u) {
            APPLY_TW_4STEP(kr, idx, base_mask, xr, xi);
          }
          col[kr * stride + 0] = xr;
          col[kr * stride + 1] = xi;
          idx += step4;
        }
      }
    }
  }
}

static void step1_r64(vec_float4 *buf, uint32_t C, uint32_t base_mask) {
  uint32_t stride = C >> 1;
  uint32_t nb = C >> 2;
  uint32_t s8  = 8u * stride;
  uint32_t s16 = 16u * stride;
  uint32_t s24 = 24u * stride;
  uint32_t s32 = 32u * stride;
  uint32_t s40 = 40u * stride;
  uint32_t s48 = 48u * stride;
  uint32_t s56 = 56u * stride;

  for (uint32_t b = 0; b < nb; ++b) {
    vec_float4 *col = buf + 2u * b;

    /* Pass 1: 8 x radix-8 + W_64^{q * kp} */
    for (uint32_t q = 0; q < 8u; ++q) {
      vec_float4 *p = col + q * stride;
      vec_float4 x0r, x0i, x1r, x1i, x2r, x2i, x3r, x3i;
      vec_float4 x4r, x4i, x5r, x5i, x6r, x6i, x7r, x7i;
      vec_float4 y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i;
      vec_float4 y4r, y4i, y5r, y5i, y6r, y6i, y7r, y7i;

      LOAD_AOS(p,       x0r, x0i);
      LOAD_AOS(p + s8,  x1r, x1i);
      LOAD_AOS(p + s16, x2r, x2i);
      LOAD_AOS(p + s24, x3r, x3i);
      LOAD_AOS(p + s32, x4r, x4i);
      LOAD_AOS(p + s40, x5r, x5i);
      LOAD_AOS(p + s48, x6r, x6i);
      LOAD_AOS(p + s56, x7r, x7i);

      RADIX8(x0r, x0i, x1r, x1i, x2r, x2i, x3r, x3i,
             x4r, x4i, x5r, x5i, x6r, x6i, x7r, x7i,
             y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i,
             y4r, y4i, y5r, y5i, y6r, y6i, y7r, y7i);

      if (q > 0u) {
        uint32_t q2 = 2u * q;
        CMUL(y1r, y1i, y1r, y1i, tw128_re[q2],       tw128_im[q2]);
        CMUL(y2r, y2i, y2r, y2i, tw128_re[2u * q2],  tw128_im[2u * q2]);
        CMUL(y3r, y3i, y3r, y3i, tw128_re[3u * q2],  tw128_im[3u * q2]);
        CMUL(y4r, y4i, y4r, y4i, tw128_re[4u * q2],  tw128_im[4u * q2]);
        CMUL(y5r, y5i, y5r, y5i, tw128_re[5u * q2],  tw128_im[5u * q2]);
        CMUL(y6r, y6i, y6r, y6i, tw128_re[6u * q2],  tw128_im[6u * q2]);
        CMUL(y7r, y7i, y7r, y7i, tw128_re[7u * q2],  tw128_im[7u * q2]);
      }

      tmp_re[q]       = y0r; tmp_im[q]       = y0i;
      tmp_re[8u + q]  = y1r; tmp_im[8u + q]  = y1i;
      tmp_re[16u + q] = y2r; tmp_im[16u + q] = y2i;
      tmp_re[24u + q] = y3r; tmp_im[24u + q] = y3i;
      tmp_re[32u + q] = y4r; tmp_im[32u + q] = y4i;
      tmp_re[40u + q] = y5r; tmp_im[40u + q] = y5i;
      tmp_re[48u + q] = y6r; tmp_im[48u + q] = y6i;
      tmp_re[56u + q] = y7r; tmp_im[56u + q] = y7i;
    }

    /* Pass 2: 8 x radix-8 + Four-Step twiddle */
    uint32_t step8 = 8u * b;
    for (uint32_t kp = 0; kp < 8u; ++kp) {
      vec_float4 *tr = tmp_re + 8u * kp;
      vec_float4 *ti = tmp_im + 8u * kp;
      vec_float4 z0r, z0i, z1r, z1i, z2r, z2i, z3r, z3i;
      vec_float4 z4r, z4i, z5r, z5i, z6r, z6i, z7r, z7i;
      RADIX8(tr[0], ti[0], tr[1], ti[1], tr[2], ti[2], tr[3], ti[3],
             tr[4], ti[4], tr[5], ti[5], tr[6], ti[6], tr[7], ti[7],
             z0r, z0i, z1r, z1i, z2r, z2i, z3r, z3i,
             z4r, z4i, z5r, z5i, z6r, z6i, z7r, z7i);

      vec_float4 zr[8] = { z0r, z1r, z2r, z3r, z4r, z5r, z6r, z7r };
      vec_float4 zi[8] = { z0i, z1i, z2i, z3i, z4i, z5i, z6i, z7i };

      if (b == 0u) {
        for (uint32_t kq = 0; kq < 8u; ++kq) {
          uint32_t kr = 8u * kq + kp;
          vec_float4 xr = zr[kq], xi = zi[kq];
          if (kr > 0u) {
            CMUL(xr, xi, xr, xi, tw_lane_re_u.v[kr], tw_lane_im_u.v[kr]);
          }
          col[kr * stride + 0] = xr;
          col[kr * stride + 1] = xi;
        }
      } else {
        uint32_t idx = b * kp;
        for (uint32_t kq = 0; kq < 8u; ++kq) {
          uint32_t kr = 8u * kq + kp;
          vec_float4 xr = zr[kq], xi = zi[kq];
          if (kr > 0u) {
            APPLY_TW_4STEP(kr, idx, base_mask, xr, xi);
          }
          col[kr * stride + 0] = xr;
          col[kr * stride + 1] = xi;
          idx += step8;
        }
      }
    }
  }
}

/* ============================================================================
 * Step 3 Kernels: AoSoA-4 Load -> C-point Column FFT -> AoS Store
 * ============================================================================ */

static void step3_c16_sq(vec_float4 *buf) {
  vec_float4 re[16], im[16];
  for (uint32_t b = 0; b < 4u; ++b) {
    vec_float4 *col = buf + 2u * b;
    for (uint32_t c = 0; c < 16u; ++c) {
      re[c] = col[c * 8u + 0];
      im[c] = col[c * 8u + 1];
    }
    fft16_inplace_vecs(re, im);
    for (uint32_t kc = 0; kc < 16u; ++kc) {
      STORE_AOS(col + kc * 8u, re[kc], im[kc]);
    }
  }
}

static void step3_c32(vec_float4 *buf, uint32_t R, int split) {
  uint32_t out_stride = R >> 1;
  uint32_t in_stride = 16u;
  uint32_t nb = R >> 2;
  uint32_t s8 = 8u * in_stride;

  for (uint32_t b = 0; b < nb; ++b) {
    vec_float4 *p0 = buf + 2u * b;
    vec_float4 *p1 = p0 + s8;
    vec_float4 *p2 = split ? (p0 + out_stride) : (p0 + 2u * s8);
    vec_float4 *p3 = p2 + s8;

    /* Pass 1: 8 x radix-4 + W_32^{q * kp} */
    for (uint32_t q = 0; q < 8u; ++q) {
      uint32_t qoff = q * in_stride;
      vec_float4 y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i;
      RADIX4(p0[qoff], p0[qoff + 1], p1[qoff], p1[qoff + 1],
             p2[qoff], p2[qoff + 1], p3[qoff], p3[qoff + 1],
             y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i);
      if (q > 0u) {
        uint32_t w1 = 4u * q;
        uint32_t w2 = 8u * q;
        uint32_t w3 = 12u * q;
        CMUL(y1r, y1i, y1r, y1i, tw128_re[w1], tw128_im[w1]);
        CMUL(y2r, y2i, y2r, y2i, tw128_re[w2], tw128_im[w2]);
        CMUL(y3r, y3i, y3r, y3i, tw128_re[w3], tw128_im[w3]);
      }
      tmp_re[q]       = y0r; tmp_im[q]       = y0i;
      tmp_re[8u + q]  = y1r; tmp_im[8u + q]  = y1i;
      tmp_re[16u + q] = y2r; tmp_im[16u + q] = y2i;
      tmp_re[24u + q] = y3r; tmp_im[24u + q] = y3i;
    }

    /* Pass 2: 4 x radix-8 -> AoS store */
    vec_float4 *out_col = buf + 2u * b;
    for (uint32_t kp = 0; kp < 4u; ++kp) {
      vec_float4 *tr = tmp_re + 8u * kp;
      vec_float4 *ti = tmp_im + 8u * kp;
      vec_float4 z0r, z0i, z1r, z1i, z2r, z2i, z3r, z3i;
      vec_float4 z4r, z4i, z5r, z5i, z6r, z6i, z7r, z7i;
      RADIX8(tr[0], ti[0], tr[1], ti[1], tr[2], ti[2], tr[3], ti[3],
             tr[4], ti[4], tr[5], ti[5], tr[6], ti[6], tr[7], ti[7],
             z0r, z0i, z1r, z1i, z2r, z2i, z3r, z3i,
             z4r, z4i, z5r, z5i, z6r, z6i, z7r, z7i);

      STORE_AOS(out_col + (kp)       * out_stride, z0r, z0i);
      STORE_AOS(out_col + (4u  + kp) * out_stride, z1r, z1i);
      STORE_AOS(out_col + (8u  + kp) * out_stride, z2r, z2i);
      STORE_AOS(out_col + (12u + kp) * out_stride, z3r, z3i);
      STORE_AOS(out_col + (16u + kp) * out_stride, z4r, z4i);
      STORE_AOS(out_col + (20u + kp) * out_stride, z5r, z5i);
      STORE_AOS(out_col + (24u + kp) * out_stride, z6r, z6i);
      STORE_AOS(out_col + (28u + kp) * out_stride, z7r, z7i);
    }
  }
}

static void step3_c64(vec_float4 *buf, uint32_t R, int split) {
  uint32_t out_stride = R >> 1;
  uint32_t in_stride = 32u;
  uint32_t nb = R >> 2;
  uint32_t s8  = 8u * in_stride;
  uint32_t s16 = 16u * in_stride;
  uint32_t s24 = 24u * in_stride;

  for (uint32_t b = 0; b < nb; ++b) {
    vec_float4 *lo = buf + 2u * b;
    vec_float4 *hi = split ? (lo + out_stride) : (lo + 32u * in_stride);

    /* Pass 1: 8 x radix-8 + W_64^{q * kp} */
    for (uint32_t q = 0; q < 8u; ++q) {
      uint32_t qoff = q * in_stride;
      vec_float4 *plo = lo + qoff;
      vec_float4 *phi = hi + qoff;
      vec_float4 y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i;
      vec_float4 y4r, y4i, y5r, y5i, y6r, y6i, y7r, y7i;

      RADIX8(plo[0],   plo[1],   plo[s8],  plo[s8 + 1],
             plo[s16], plo[s16+1], plo[s24], plo[s24+1],
             phi[0],   phi[1],   phi[s8],  phi[s8 + 1],
             phi[s16], phi[s16+1], phi[s24], phi[s24+1],
             y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i,
             y4r, y4i, y5r, y5i, y6r, y6i, y7r, y7i);

      if (q > 0u) {
        uint32_t q2 = 2u * q;
        CMUL(y1r, y1i, y1r, y1i, tw128_re[q2],       tw128_im[q2]);
        CMUL(y2r, y2i, y2r, y2i, tw128_re[2u * q2],  tw128_im[2u * q2]);
        CMUL(y3r, y3i, y3r, y3i, tw128_re[3u * q2],  tw128_im[3u * q2]);
        CMUL(y4r, y4i, y4r, y4i, tw128_re[4u * q2],  tw128_im[4u * q2]);
        CMUL(y5r, y5i, y5r, y5i, tw128_re[5u * q2],  tw128_im[5u * q2]);
        CMUL(y6r, y6i, y6r, y6i, tw128_re[6u * q2],  tw128_im[6u * q2]);
        CMUL(y7r, y7i, y7r, y7i, tw128_re[7u * q2],  tw128_im[7u * q2]);
      }

      tmp_re[q]       = y0r; tmp_im[q]       = y0i;
      tmp_re[8u + q]  = y1r; tmp_im[8u + q]  = y1i;
      tmp_re[16u + q] = y2r; tmp_im[16u + q] = y2i;
      tmp_re[24u + q] = y3r; tmp_im[24u + q] = y3i;
      tmp_re[32u + q] = y4r; tmp_im[32u + q] = y4i;
      tmp_re[40u + q] = y5r; tmp_im[40u + q] = y5i;
      tmp_re[48u + q] = y6r; tmp_im[48u + q] = y6i;
      tmp_re[56u + q] = y7r; tmp_im[56u + q] = y7i;
    }

    /* Pass 2: 8 x radix-8 -> AoS store */
    vec_float4 *out_col = buf + 2u * b;
    for (uint32_t kp = 0; kp < 8u; ++kp) {
      vec_float4 *tr = tmp_re + 8u * kp;
      vec_float4 *ti = tmp_im + 8u * kp;
      vec_float4 z0r, z0i, z1r, z1i, z2r, z2i, z3r, z3i;
      vec_float4 z4r, z4i, z5r, z5i, z6r, z6i, z7r, z7i;
      RADIX8(tr[0], ti[0], tr[1], ti[1], tr[2], ti[2], tr[3], ti[3],
             tr[4], ti[4], tr[5], ti[5], tr[6], ti[6], tr[7], ti[7],
             z0r, z0i, z1r, z1i, z2r, z2i, z3r, z3i,
             z4r, z4i, z5r, z5i, z6r, z6i, z7r, z7i);

      STORE_AOS(out_col + (kp)       * out_stride, z0r, z0i);
      STORE_AOS(out_col + (8u  + kp) * out_stride, z1r, z1i);
      STORE_AOS(out_col + (16u + kp) * out_stride, z2r, z2i);
      STORE_AOS(out_col + (24u + kp) * out_stride, z3r, z3i);
      STORE_AOS(out_col + (32u + kp) * out_stride, z4r, z4i);
      STORE_AOS(out_col + (40u + kp) * out_stride, z5r, z5i);
      STORE_AOS(out_col + (48u + kp) * out_stride, z6r, z6i);
      STORE_AOS(out_col + (56u + kp) * out_stride, z7r, z7i);
    }
  }
}

static void step3_c128_split(vec_float4 *buf) {
  const uint32_t out_stride = 32u;
  const uint32_t in_stride  = 64u;
  const uint32_t s16 = 16u * in_stride;
  const uint32_t s32 = 32u * in_stride;
  const uint32_t s48 = 48u * in_stride;
  vec_float4 re[16], im[16];

  for (uint32_t b = 0; b < 16u; ++b) {
    vec_float4 *lo = buf + 2u * b;
    vec_float4 *hi = lo + 32u;

    /* Pass 1: 16 x radix-8 + W_128^{q * kp} */
    for (uint32_t q = 0; q < 16u; ++q) {
      uint32_t qoff = q * in_stride;
      vec_float4 *plo = lo + qoff;
      vec_float4 *phi = hi + qoff;
      vec_float4 y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i;
      vec_float4 y4r, y4i, y5r, y5i, y6r, y6i, y7r, y7i;

      RADIX8(plo[0],   plo[1],   plo[s16], plo[s16+1],
             plo[s32], plo[s32+1], plo[s48], plo[s48+1],
             phi[0],   phi[1],   phi[s16], phi[s16+1],
             phi[s32], phi[s32+1], phi[s48], phi[s48+1],
             y0r, y0i, y1r, y1i, y2r, y2i, y3r, y3i,
             y4r, y4i, y5r, y5i, y6r, y6i, y7r, y7i);

      if (q > 0u) {
        CMUL(y1r, y1i, y1r, y1i, tw128_re[q],      tw128_im[q]);
        CMUL(y2r, y2i, y2r, y2i, tw128_re[2u * q], tw128_im[2u * q]);
        CMUL(y3r, y3i, y3r, y3i, tw128_re[3u * q], tw128_im[3u * q]);
        CMUL(y4r, y4i, y4r, y4i, tw128_re[4u * q], tw128_im[4u * q]);
        CMUL(y5r, y5i, y5r, y5i, tw128_re[5u * q], tw128_im[5u * q]);
        CMUL(y6r, y6i, y6r, y6i, tw128_re[6u * q], tw128_im[6u * q]);
        CMUL(y7r, y7i, y7r, y7i, tw128_re[7u * q], tw128_im[7u * q]);
      }

      tmp_re[q]        = y0r; tmp_im[q]        = y0i;
      tmp_re[16u + q]  = y1r; tmp_im[16u + q]  = y1i;
      tmp_re[32u + q]  = y2r; tmp_im[32u + q]  = y2i;
      tmp_re[48u + q]  = y3r; tmp_im[48u + q]  = y3i;
      tmp_re[64u + q]  = y4r; tmp_im[64u + q]  = y4i;
      tmp_re[80u + q]  = y5r; tmp_im[80u + q]  = y5i;
      tmp_re[96u + q]  = y6r; tmp_im[96u + q]  = y6i;
      tmp_re[112u + q] = y7r; tmp_im[112u + q] = y7i;
    }

    /* Pass 2: 8 x fft16 -> AoS store */
    vec_float4 *out_col = buf + 2u * b;
    for (uint32_t kp = 0; kp < 8u; ++kp) {
      vec_float4 *tr = tmp_re + 16u * kp;
      vec_float4 *ti = tmp_im + 16u * kp;
      for (uint32_t q = 0; q < 16u; ++q) {
        re[q] = tr[q];
        im[q] = ti[q];
      }
      fft16_inplace_vecs(re, im);
      for (uint32_t kq = 0; kq < 16u; ++kq) {
        STORE_AOS(out_col + (8u * kq + kp) * out_stride, re[kq], im[kq]);
      }
    }
  }
}

/* ============================================================================
 * Scalar Fallback for Tiny N < 256 (Power-of-2 Safety Net)
 * ============================================================================ */

static void fft_small_scalar(float *x, uint32_t N) {
  if (N <= 1u) return;
  for (uint32_t i = 1u, j = 0u; i < N; ++i) {
    uint32_t bit = N >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      float tr = x[2u * i], ti = x[2u * i + 1u];
      x[2u * i] = x[2u * j]; x[2u * i + 1u] = x[2u * j + 1u];
      x[2u * j] = tr;        x[2u * j + 1u] = ti;
    }
  }
  for (uint32_t len = 2u; len <= N; len <<= 1) {
    uint32_t half = len >> 1;
    for (uint32_t j = 0u; j < half; ++j) {
      double wr_d = 1.0, wi_d = 0.0;
      if (len >= 4u) twiddle_exact(j, len, &wr_d, &wi_d);
      float wr = (float)wr_d, wi = (float)wi_d;
      for (uint32_t i = j; i < N; i += len) {
        uint32_t p = 2u * i;
        uint32_t q = 2u * (i + half);
        float ur = x[p], ui = x[p + 1u];
        float vr = x[q] * wr - x[q + 1u] * wi;
        float vi = x[q] * wi + x[q + 1u] * wr;
        x[p]      = ur + vr; x[p + 1u] = ui + vi;
        x[q]      = ur - vr; x[q + 1u] = ui - vi;
      }
    }
  }
}

/* ============================================================================
 * Per-Transform Dispatch
 * ============================================================================ */

static void fft_inplace(vec_float4 *buf, uint32_t N) {
  switch (N) {
    case 256u:
      step1_r16(buf, 16u, 63u);
      transpose_square_in_place(buf, 16u, 8u);
      step3_c16_sq(buf);
      break;
    case 512u:
      step1_r16(buf, 32u, 127u);
      transpose_square_in_place(buf, 16u, 16u);
      transpose_square_in_place(buf + 8u, 16u, 16u);
      step3_c32(buf, 16u, 1);
      break;
    case 1024u:
      step1_r32(buf, 32u, 255u);
      transpose_square_in_place(buf, 32u, 16u);
      step3_c32(buf, 32u, 0);
      break;
    case 2048u:
      step1_r32(buf, 64u, 511u);
      transpose_square_in_place(buf, 32u, 32u);
      transpose_square_in_place(buf + 16u, 32u, 32u);
      step3_c64(buf, 32u, 1);
      break;
    case 4096u:
      step1_r64(buf, 64u, 1023u);
      transpose_square_in_place(buf, 64u, 32u);
      step3_c64(buf, 64u, 0);
      break;
    case 8192u:
      step1_r64(buf, 128u, 2047u);
      transpose_square_in_place(buf, 64u, 64u);
      transpose_square_in_place(buf + 32u, 64u, 64u);
      step3_c128_split(buf);
      break;
    default:
      fft_small_scalar((float *)buf, N);
      break;
  }
}

/* ============================================================================
 * MFC DMA Helpers (Full 64-Bit EAs, 16 KiB Block Chunks, Tags 1..3)
 * ============================================================================ */

static inline void dma_get_blocks(void *ls, uint64_t ea, uint32_t bytes, uint32_t tag) {
  unsigned char *p = (unsigned char *)ls;
  while (bytes) {
    uint32_t c = bytes > 16384u ? 16384u : bytes;
    mfc_get(p, ea, c, tag, 0, 0);
    p += c;
    ea += c;
    bytes -= c;
  }
}

static inline void dma_getb_blocks(void *ls, uint64_t ea, uint32_t bytes, uint32_t tag) {
  unsigned char *p = (unsigned char *)ls;
  int first = 1;
  while (bytes) {
    uint32_t c = bytes > 16384u ? 16384u : bytes;
    if (first) {
      mfc_getb(p, ea, c, tag, 0, 0);
      first = 0;
    } else {
      mfc_get(p, ea, c, tag, 0, 0);
    }
    p += c;
    ea += c;
    bytes -= c;
  }
}

static inline void dma_put_blocks(const void *ls, uint64_t ea, uint32_t bytes, uint32_t tag) {
  const unsigned char *p = (const unsigned char *)ls;
  while (bytes) {
    uint32_t c = bytes > 16384u ? 16384u : bytes;
    mfc_put((void *)p, ea, c, tag, 0, 0);
    p += c;
    ea += c;
    bytes -= c;
  }
}

static inline void dma_wait_tag(uint32_t tag) {
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
}

/* ============================================================================
 * Entry Point: cb_kernel
 * ============================================================================ */

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t N64 = c->n;
  uint64_t B = c->m;
  uint64_t begin, count;
  cb_slice(B, c->spe_index, c->spe_count, &begin, &count);
  if (count == 0u || N64 == 0u) return 0;

  uint32_t N = (uint32_t)N64;
  uint64_t ea_in  = c->ea_in[0];
  uint64_t ea_out = c->ea_out[0];
  uint32_t xform_bytes = N * 8u;

  if (N >= 256u && N <= 8192u) {
    init_small_twiddles();
    init_n_twiddles(N64);
  }

  /* ------------------------------------------------------------------------
   * Path A: N == 8192 (64 KiB/transform) -> 2x64 KiB Double Buffering
   *         with hardware-ordered mfc_put + mfc_getb on the same tag
   * ------------------------------------------------------------------------ */
  if (N == 8192u) {
    vec_float4 *slot_buf[2] = { dma_pool, dma_pool + 4096u };
    const uint32_t bytes = 65536u;

    dma_get_blocks(slot_buf[0], ea_in + begin * (uint64_t)bytes, bytes, 1u);
    if (count > 1u) {
      dma_get_blocks(slot_buf[1], ea_in + (begin + 1u) * (uint64_t)bytes, bytes, 2u);
    }

    for (uint64_t i = 0; i < count; ++i) {
      uint32_t cur = (uint32_t)(i & 1u);
      uint32_t tag = cur + 1u;

      dma_wait_tag(tag);
      fft_inplace(slot_buf[cur], 8192u);

      dma_put_blocks(slot_buf[cur], ea_out + (begin + i) * (uint64_t)bytes, bytes, tag);
      if (i + 2u < count) {
        dma_getb_blocks(slot_buf[cur], ea_in + (begin + i + 2u) * (uint64_t)bytes, bytes, tag);
      }
    }

    uint32_t wait_mask = (count > 1u) ? ((1u << 1) | (1u << 2)) : (1u << 1);
    mfc_write_tag_mask(wait_mask);
    mfc_read_tag_status_all();
    return 0;
  }

  /* ------------------------------------------------------------------------
   * Path B: N <= 4096 (<= 32 KiB/transform) -> Full-Duplex Triple Buffering
   *         Groups small transforms into 16 KiB chunks (or 1x32 KiB for N=4096)
   * ------------------------------------------------------------------------ */
  uint32_t chunk_xforms;
  uint32_t slot_vecs;
  if (xform_bytes <= 16384u) {
    chunk_xforms = 16384u / xform_bytes;
    slot_vecs = 1024u; /* 16 KiB per slot, 48 KiB total */
  } else {
    chunk_xforms = 1u;
    slot_vecs = 2048u; /* 32 KiB per slot, 96 KiB total */
  }

  vec_float4 *slot_buf[3] = {
    dma_pool,
    dma_pool + slot_vecs,
    dma_pool + 2u * slot_vecs
  };
  const uint32_t slot_tag[3] = { 1u, 2u, 3u };
  const uint32_t xform_vecs = xform_bytes >> 4;
  uint64_t num_chunks = (count + chunk_xforms - 1u) / chunk_xforms;

  /* Prime chunk 0 */
  {
    uint32_t c0 = (count < chunk_xforms) ? (uint32_t)count : chunk_xforms;
    dma_get_blocks(slot_buf[0], ea_in + begin * (uint64_t)xform_bytes,
                   c0 * xform_bytes, slot_tag[0]);
  }

  uint32_t put_active_mask = 0u;
  uint32_t cur = 0u;

  for (uint64_t ci = 0; ci < num_chunks; ++ci) {
    uint64_t off = ci * chunk_xforms;
    uint32_t cnt = (count - off < chunk_xforms) ? (uint32_t)(count - off) : chunk_xforms;
    uint32_t bytes = cnt * xform_bytes;

    /* Wait for current slot's GET */
    dma_wait_tag(slot_tag[cur]);

    /* Prefetch chunk ci + 1 into next slot (overlaps with compute(ci) & put(ci-1)) */
    uint32_t nxt = (cur == 2u) ? 0u : (cur + 1u);
    if (ci + 1u < num_chunks) {
      uint32_t nxt_tag = slot_tag[nxt];
      if (put_active_mask & (1u << nxt_tag)) {
        dma_wait_tag(nxt_tag);
        put_active_mask &= ~(1u << nxt_tag);
      }
      uint64_t nxt_off = off + chunk_xforms;
      uint32_t nxt_cnt = (count - nxt_off < chunk_xforms)
                           ? (uint32_t)(count - nxt_off)
                           : chunk_xforms;
      dma_get_blocks(slot_buf[nxt],
                     ea_in + (begin + nxt_off) * (uint64_t)xform_bytes,
                     nxt_cnt * xform_bytes, nxt_tag);
    }

    /* Compute all transforms in current slot */
    vec_float4 *p = slot_buf[cur];
    for (uint32_t j = 0; j < cnt; ++j) {
      fft_inplace(p, N);
      p += xform_vecs;
    }

    /* Launch PUT for current slot */
    dma_put_blocks(slot_buf[cur],
                   ea_out + (begin + off) * (uint64_t)xform_bytes,
                   bytes, slot_tag[cur]);
    put_active_mask |= (1u << slot_tag[cur]);

    cur = nxt;
  }

  /* Wait for all remaining PUTs to finish */
  if (put_active_mask) {
    mfc_write_tag_mask(put_active_mask);
    mfc_read_tag_status_all();
  }

  return 0;
}
