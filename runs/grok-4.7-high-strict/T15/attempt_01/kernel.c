#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include "cb_kernel.h"

/* Black-Scholes call/put on the SPE.
   Float SIMD for the common range, IEEE double for ill-conditioned lanes.
   Outputs are partitioned by 16-byte block so SPEs never share a DMA line. */

double log(double);
double exp(double);
double sqrt(double);

enum {
  CHUNK = 2048,
  RAW = 8320
};

static unsigned char raw_s[2][RAW] __attribute__((aligned(128)));
static unsigned char raw_k[2][RAW] __attribute__((aligned(128)));
static unsigned char raw_t[2][RAW] __attribute__((aligned(128)));
static float buf_s[CHUNK + 16] __attribute__((aligned(128)));
static float buf_k[CHUNK + 16] __attribute__((aligned(128)));
static float buf_t[CHUNK + 16] __attribute__((aligned(128)));
static float buf_c[CHUNK + 16] __attribute__((aligned(128)));
static float buf_p[CHUNK + 16] __attribute__((aligned(128)));
static unsigned char dma_scratch[16384] __attribute__((aligned(128)));
static unsigned char rmw_blk[16] __attribute__((aligned(16)));
static unsigned char shuf_bytes[16][16] __attribute__((aligned(16))) = {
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

static inline void fence(void) {
  __asm__ volatile("" ::: "memory");
}

static void wait_tag(uint32_t tag) {
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
  fence();
}

static inline vector float vload(const float *p) {
  vector float v;
  __builtin_memcpy(&v, p, 16);
  return v;
}

static inline void vstore(float *p, vector float v) {
  __builtin_memcpy(p, &v, 16);
}

static inline vector float vrecip(vector float x) {
  vector float y = spu_re(x);
  vector float two = spu_splats(2.0f);
  y = spu_mul(y, spu_nmadd(x, y, two));
  y = spu_mul(y, spu_nmadd(x, y, two));
  return y;
}

static inline vector float vsqrt(vector float x) {
  vector float y = spu_rsqrte(x);
  vector float half = spu_splats(0.5f);
  vector float th = spu_splats(1.5f);
  vector float hx = spu_mul(x, half);
  vector float y2 = spu_mul(y, y);
  y = spu_mul(y, spu_nmadd(hx, y2, th));
  y2 = spu_mul(y, y);
  y = spu_mul(y, spu_nmadd(hx, y2, th));
  return spu_mul(x, y);
}

static inline vector float vlogf(vector float x) {
  vector float min_norm = (vector float)spu_splats(0x00800000u);
  vector float inv_mant = (vector float)spu_splats(0x807fffffu);
  vector float half = spu_splats(0.5f);
  vector float one = spu_splats(1.0f);
  vector float sqrthf = spu_splats(0.7071067811865476f);
  x = spu_sel(x, min_norm, spu_cmpgt(min_norm, x));
  vector signed int ei = (vector signed int)spu_rlmask((vector unsigned int)x, -23);
  x = spu_or(spu_and(x, inv_mant), half);
  ei = spu_sub(ei, spu_splats((signed int)127));
  vector float e = spu_add(spu_convtf(ei, 0), one);
  vector unsigned int mask = spu_cmpgt(sqrthf, x);
  vector float tmp = spu_and(x, (vector float)mask);
  x = spu_sub(x, one);
  e = spu_sub(e, spu_and(one, (vector float)mask));
  x = spu_add(x, tmp);
  vector float z = spu_mul(x, x);
  vector float y = spu_splats(7.0376836292e-2f);
  y = spu_madd(y, x, spu_splats(-1.1514610310e-1f));
  y = spu_madd(y, x, spu_splats(1.1676998740e-1f));
  y = spu_madd(y, x, spu_splats(-1.2420140846e-1f));
  y = spu_madd(y, x, spu_splats(1.4249322787e-1f));
  y = spu_madd(y, x, spu_splats(-1.6668057665e-1f));
  y = spu_madd(y, x, spu_splats(2.0000714765e-1f));
  y = spu_madd(y, x, spu_splats(-2.4999993993e-1f));
  y = spu_madd(y, x, spu_splats(3.3333331174e-1f));
  y = spu_mul(y, spu_mul(x, z));
  y = spu_madd(e, spu_splats(-2.12194440e-4f), y);
  y = spu_sub(y, spu_mul(z, half));
  x = spu_add(x, y);
  x = spu_madd(e, spu_splats(0.693359375f), x);
  return x;
}

static inline vector float vexpf(vector float x) {
  vector float one = spu_splats(1.0f);
  vector float hi = spu_splats(88.0f);
  vector float lo = spu_splats(-87.0f);
  x = spu_sel(x, hi, spu_cmpgt(x, hi));
  x = spu_sel(x, lo, spu_cmpgt(lo, x));
  vector float fx = spu_madd(x, spu_splats(1.44269504088896341f), spu_splats(0.5f));
  vector signed int emm0 = spu_convts(fx, 0);
  vector float tmp = spu_convtf(emm0, 0);
  vector unsigned int mask = spu_cmpgt(tmp, fx);
  fx = spu_sub(tmp, spu_and(one, (vector float)mask));
  vector float c1 = spu_splats(0.693359375f);
  vector float c2 = spu_splats(-2.12194440e-4f);
  x = spu_nmadd(fx, c1, x);
  x = spu_nmadd(fx, c2, x);
  vector float z = spu_mul(x, x);
  vector float y = spu_splats(1.9875691500e-4f);
  y = spu_madd(y, x, spu_splats(1.3981999507e-3f));
  y = spu_madd(y, x, spu_splats(8.3334519073e-3f));
  y = spu_madd(y, x, spu_splats(4.1665795894e-2f));
  y = spu_madd(y, x, spu_splats(1.6666665459e-1f));
  y = spu_madd(y, x, spu_splats(5.0000001201e-1f));
  y = spu_add(spu_madd(y, z, x), one);
  vector signed int ei = spu_convts(fx, 0);
  ei = spu_add(ei, spu_splats((signed int)127));
  vector unsigned int big = spu_cmpgt(ei, spu_splats((signed int)254));
  vector unsigned int neg = spu_cmpgt(spu_splats((signed int)0), ei);
  ei = spu_sel(ei, spu_splats((signed int)254), big);
  ei = spu_sel(ei, spu_splats((signed int)0), neg);
  vector unsigned int bits = spu_sl((vector unsigned int)ei, spu_splats(23u));
  return spu_mul(y, (vector float)bits);
}

static inline vector float promote_sub(vector float x) {
  vector unsigned int bits = (vector unsigned int)x;
  vector unsigned int exp0 = spu_cmpeq(spu_and(bits, spu_splats(0x7f800000u)), spu_splats(0u));
  vector unsigned int man = spu_cmpgt(spu_and(bits, spu_splats(0x007fffffu)), spu_splats(0u));
  vector unsigned int sub = spu_and(exp0, man);
  vector unsigned int minn = spu_or(spu_and(bits, spu_splats(0x80000000u)), spu_splats(0x00800000u));
  return spu_sel(x, (vector float)minn, sub);
}

static inline vector float vabs(vector float x) {
  return spu_andc(x, (vector float)spu_splats(0x80000000u));
}

static inline vector float vneg(vector float x) {
  return spu_xor(x, (vector float)spu_splats(0x80000000u));
}

/* (a+ae) - (b+be) with a product-splitting residual, one rounding at the end. */
static inline vector float df_sub(vector float a, vector float ae,
                                 vector float b, vector float be) {
  vector float s = spu_sub(a, b);
  vector float ap = spu_add(s, b);
  vector float bp = spu_sub(s, ap);
  vector float da = spu_sub(a, ap);
  vector float db = spu_sub(vneg(b), bp);
  vector float e = spu_add(da, db);
  vector float lo = spu_add(spu_sub(ae, be), e);
  return spu_add(s, lo);
}

static inline void norm_both(vector float d, vector float *cdf, vector float *ccdf) {
  vector float zero = spu_splats(0.0f);
  vector float one = spu_splats(1.0f);
  vector float half = spu_splats(0.5f);
  vector float au = vabs(spu_mul(d, spu_splats(0.7071067811865476f)));
  vector unsigned int neg = spu_cmpgt(zero, d);
  vector unsigned int use_as = spu_cmpgt(spu_splats(5.656854249f), vabs(d)); /* |d| < 8/sqrt(2)*something: u<4 */
  /* |d| < 4*sqrt(2) ≈ 5.656 → u < 4 → Abramowitz; else asymptotic erfc. */
  vector float x2 = spu_mul(au, au);
  vector float ex = vexpf(vneg(x2));
  vector float tden = spu_madd(spu_splats(0.3275911f), au, one);
  vector float t = vrecip(tden);
  vector float poly = spu_splats(1.061405429f);
  poly = spu_madd(poly, t, spu_splats(-1.453152027f));
  poly = spu_madd(poly, t, spu_splats(1.421413741f));
  poly = spu_madd(poly, t, spu_splats(-0.284496736f));
  poly = spu_madd(poly, t, spu_splats(0.254829592f));
  vector float as_ec = spu_mul(spu_mul(poly, t), ex);
  vector float inv = spu_mul(half, vrecip(spu_add(x2, spu_splats(1.0e-30f))));
  vector float term = one;
  vector float sum = one;
  int k;
  for (k = 1; k <= 12; k++) {
    term = spu_mul(term, spu_splats(-(float)(2 * k - 1)));
    term = spu_mul(term, inv);
    sum = spu_add(sum, term);
  }
  vector float asy = spu_mul(ex, spu_mul(sum, vrecip(spu_mul(au, spu_splats(1.7724538509f)) + spu_splats(1.0e-30f))));
  vector float ec = spu_sel(asy, as_ec, use_as);
  vector float half_ec = spu_mul(half, ec);
  vector float big = spu_sub(one, half_ec);
  *cdf = spu_sel(big, half_ec, neg);
  *ccdf = spu_sel(half_ec, big, neg);
}

static int f_pos(float x) {
  union { float f; uint32_t u; } v;
  v.f = x;
  return (v.u & 0x7fffffffu) != 0u && (v.u >> 31) == 0u;
}

static double f2d(float x) {
  union { float f; uint32_t u; } v;
  v.f = x;
  uint32_t u = v.u;
  uint32_t exp = (u >> 23) & 0xffu;
  uint32_t man = u & 0x7fffffu;
  double d;
  if (exp == 0) {
    d = (double)man * 0x1p-149;
  } else if (exp == 255) {
    d = 1.0e300;
  } else {
    d = (double)x;
  }
  return (u >> 31) ? -d : d;
}

static double erf_small(double x) {
  double x2 = x * x;
  double term = x;
  double sum = x;
  double prev = x < 0.0 ? -x : x;
  int shrinking = 0;
  int n;
  for (n = 1; n <= 70; n++) {
    term *= -x2 / (double)n;
    double add = term / (2.0 * (double)n + 1.0);
    sum += add;
    double a = add < 0.0 ? -add : add;
    if (shrinking && a < 1.0e-18) break;
    shrinking = (a < prev);
    prev = a;
  }
  return sum * 1.1283791670955126;
}

static double erfc_large(double x) {
  if (x > 40.0) return 0.0;
  double inv = 0.5 / (x * x);
  double term = 1.0;
  double sum = 1.0;
  double prev = 1.0;
  int k;
  for (k = 1; k <= 40; k++) {
    term = -term * (2.0 * (double)k - 1.0) * inv;
    double a = term < 0.0 ? -term : term;
    if (a >= prev) break;
    sum += term;
    prev = a;
    if (a < 1.0e-18) break;
  }
  return exp(-x * x) * sum / (x * 1.772453850905516);
}

static void norm_pair(double d, double *cdf, double *ccdf) {
  double u = d * 0.7071067811865476;
  double au = u < 0.0 ? -u : u;
  double ec;
  if (au == 0.0) {
    ec = 1.0;
  } else if (au < 4.5) {
    double er = erf_small(au);
    if (er > 1.0) er = 1.0;
    if (er < 0.0) er = 0.0;
    ec = 1.0 - er;
  } else {
    ec = erfc_large(au);
    if (ec < 0.0) ec = 0.0;
    if (ec > 2.0) ec = 2.0;
  }
  double half_ec = 0.5 * ec;
  double big = 1.0 - half_ec;
  if (u >= 0.0) {
    *cdf = big;
    *ccdf = half_ec;
  } else {
    *cdf = half_ec;
    *ccdf = big;
  }
}

static void bs_one(float Sf, float Kf, float Tf, float r, float sigma,
                   float *Co, float *Po) __attribute__((noinline));

static void bs_one(float Sf, float Kf, float Tf, float r, float sigma,
                   float *Co, float *Po) {
  if (!f_pos(Sf) || !f_pos(Kf) || !f_pos(Tf) || !f_pos(sigma)) {
    *Co = 0.0f;
    *Po = 0.0f;
    return;
  }
  double S = f2d(Sf);
  double K = f2d(Kf);
  double T = f2d(Tf);
  double rd = f2d(r);
  double sig = f2d(sigma);
  double sqrtT = sqrt(T);
  double vol = sig * sqrtT;
  if (!(vol > 0.0)) {
    *Co = 0.0f;
    *Po = 0.0f;
    return;
  }
  double d1 = (log(S) - log(K) + (rd + 0.5 * sig * sig) * T) / vol;
  double d2 = d1 - vol;
  double df = exp(-rd * T);
  double nd1, nnd1, nd2, nnd2;
  norm_pair(d1, &nd1, &nnd1);
  norm_pair(d2, &nd2, &nnd2);
  double Kdf = K * df;
  double call = S * nd1 - Kdf * nd2;
  double put = Kdf * nnd2 - S * nnd1;
  *Co = (float)call;
  *Po = (float)put;
}

static void compute_chunk(float *C, float *P, const float *S, const float *K, const float *T,
                          uint32_t n, float r, float sigma) {
  vector float one = spu_splats(1.0f);
  vector float zero = spu_splats(0.0f);
  vector float rr = spu_splats(r);
  vector float sig = spu_splats(sigma);
  vector float half = spu_splats(0.5f);
  vector float smax = spu_splats(200.0f);
  vector float volcut = spu_splats(0.06f);
  vector float deepcut = spu_splats(6.0f);
  vector float sig2 = spu_mul(sig, sig);
  vector float drift_c = spu_madd(half, sig2, rr);
  uint32_t i = 0;
  for (; i + 4 <= n; i += 4) {
    vector float s = promote_sub(vload(S + i));
    vector float k = promote_sub(vload(K + i));
    vector float t = promote_sub(vload(T + i));
    vector unsigned int valid = spu_cmpgt(s, zero);
    valid = spu_and(valid, spu_cmpgt(k, zero));
    valid = spu_and(valid, spu_cmpgt(t, zero));
    vector float s2 = spu_sel(one, s, valid);
    vector float k2 = spu_sel(one, k, valid);
    vector float t2 = spu_sel(one, t, valid);
    vector float sqrtT = vsqrt(t2);
    vector float sigsqrt = spu_mul(sig, sqrtT);
    vector float logSK = vlogf(spu_mul(s2, vrecip(k2)));
    vector float drift = spu_mul(drift_c, t2);
    vector float invss = vrecip(sigsqrt);
    vector float d1 = spu_mul(spu_add(logSK, drift), invss);
    vector float d2 = spu_sub(d1, sigsqrt);
    vector float df = vexpf(vneg(spu_mul(rr, t2)));
    vector float nd1, nnd1, nd2, nnd2;
    norm_both(d1, &nd1, &nnd1);
    norm_both(d2, &nd2, &nnd2);
    vector float kdf = spu_mul(k2, df);
    vector float kdfe = spu_msub(k2, df, kdf);
    vector float a = spu_mul(s2, nd1);
    vector float ae = spu_msub(s2, nd1, a);
    vector float b = spu_mul(kdf, nd2);
    vector float be = spu_madd(kdfe, nd2, spu_msub(kdf, nd2, b));
    vector float call = df_sub(a, ae, b, be);
    vector float a2 = spu_mul(kdf, nnd2);
    vector float a2e = spu_madd(kdfe, nnd2, spu_msub(kdf, nnd2, a2));
    vector float b2 = spu_mul(s2, nnd1);
    vector float b2e = spu_msub(s2, nnd1, b2);
    vector float put = df_sub(a2, a2e, b2, b2e);
    call = spu_sel(zero, call, valid);
    put = spu_sel(zero, put, valid);
    vstore(C + i, call);
    vstore(P + i, put);

    vector unsigned int risky = spu_cmpgt(s, smax);
    risky = spu_or(risky, spu_cmpgt(k, smax));
    risky = spu_or(risky, spu_cmpgt(volcut, sigsqrt));
    vector unsigned int deep = spu_and(spu_cmpgt(vabs(d1), deepcut), spu_cmpgt(vabs(d2), deepcut));
    deep = spu_and(deep, spu_cmpgt(sigsqrt, zero));
    vector unsigned int fix = spu_andc(spu_and(risky, valid), deep);
    if (spu_extract(spu_orx(fix), 0)) {
      if (spu_extract(fix, 0)) {
        float c, p;
        bs_one(S[i], K[i], T[i], r, sigma, &c, &p);
        C[i] = c;
        P[i] = p;
      }
      if (spu_extract(fix, 1)) {
        float c, p;
        bs_one(S[i + 1], K[i + 1], T[i + 1], r, sigma, &c, &p);
        C[i + 1] = c;
        P[i + 1] = p;
      }
      if (spu_extract(fix, 2)) {
        float c, p;
        bs_one(S[i + 2], K[i + 2], T[i + 2], r, sigma, &c, &p);
        C[i + 2] = c;
        P[i + 2] = p;
      }
      if (spu_extract(fix, 3)) {
        float c, p;
        bs_one(S[i + 3], K[i + 3], T[i + 3], r, sigma, &c, &p);
        C[i + 3] = c;
        P[i + 3] = p;
      }
    }
  }
  for (; i < n; i++) {
    float c, p;
    bs_one(S[i], K[i], T[i], r, sigma, &c, &p);
    C[i] = c;
    P[i] = p;
  }
}

static void copy_aa(unsigned char *dst, const unsigned char *src, uint32_t n, uint32_t skip) {
  if (skip == 0) {
    uint32_t nv = n >> 4;
    uint32_t vi;
    const vector unsigned char *sv = (const vector unsigned char *)src;
    vector unsigned char *dv = (vector unsigned char *)dst;
    for (vi = 0; vi < nv; vi++) dv[vi] = sv[vi];
    uint32_t done = nv << 4;
    uint32_t b;
    for (b = done; b < n; b++) dst[b] = src[b];
    return;
  }
  vector unsigned char pat = *(const vector unsigned char *)shuf_bytes[skip];
  const vector unsigned char *sv = (const vector unsigned char *)src;
  vector unsigned char *dv = (vector unsigned char *)dst;
  uint32_t nv = n >> 4;
  uint32_t vi;
  vector unsigned char v0 = sv[0];
  for (vi = 0; vi < nv; vi++) {
    vector unsigned char v1 = sv[vi + 1];
    dv[vi] = spu_shuffle(v0, v1, pat);
    v0 = v1;
  }
  uint32_t done = nv << 4;
  uint32_t b;
  for (b = done; b < n; b++) dst[b] = src[skip + b];
}

static void unpack_floats(float *dst, const unsigned char *raw, uint32_t skip, uint32_t nfloats) {
  copy_aa((unsigned char *)dst, raw, nfloats * 4u, skip);
}

static void issue_get(unsigned char *ls, uint64_t ea, uint32_t bytes, uint32_t tag, uint32_t *skip_out) {
  uint64_t base = ea & ~15ull;
  uint32_t skip = (uint32_t)(ea - base);
  uint32_t need = (bytes + skip + 15u) & ~15u;
  if (need < 16u) need = 16u;
  *skip_out = skip;
  fence();
  mfc_get(ls, base, need, tag, 0, 0);
}

typedef struct {
  uint32_t cnt;
  uint64_t idx;
  uint32_t skip_s, skip_k, skip_t;
} meta_t;

static void start_get(int slot, uint64_t idx, uint32_t cnt,
                      uint64_t ea_s, uint64_t ea_k, uint64_t ea_t, meta_t *m) {
  uint32_t tag = (uint32_t)slot;
  uint32_t bytes = cnt * 4u;
  m->cnt = cnt;
  m->idx = idx;
  issue_get(raw_s[slot], ea_s + idx * 4ull, bytes, tag, &m->skip_s);
  issue_get(raw_k[slot], ea_k + idx * 4ull, bytes, tag, &m->skip_k);
  issue_get(raw_t[slot], ea_t + idx * 4ull, bytes, tag, &m->skip_t);
}

static void rmw_copy(uint64_t blk, uint32_t from, uint32_t to,
                     const unsigned char *sb, uint64_t src_ea0) {
  fence();
  mfc_get(rmw_blk, blk, 16, 3, 0, 0);
  wait_tag(3);
  uint32_t i;
  for (i = from; i < to; i++) {
    uint64_t ea = blk + i;
    rmw_blk[i] = sb[(uint32_t)(ea - src_ea0)];
  }
  fence();
  mfc_put(rmw_blk, blk, 16, 3, 0, 0);
  wait_tag(3);
}

static void rmw_zero(uint64_t blk, uint32_t from, uint32_t to) {
  fence();
  mfc_get(rmw_blk, blk, 16, 3, 0, 0);
  wait_tag(3);
  uint32_t i;
  for (i = from; i < to; i++) rmw_blk[i] = 0;
  fence();
  mfc_put(rmw_blk, blk, 16, 3, 0, 0);
  wait_tag(3);
}

static void put_bytes(const unsigned char *src, uint32_t src_off, uint64_t ea, uint32_t n) {
  const unsigned char *p = src + src_off;
  while (n) {
    uint32_t c = n > 16384u ? 16384u : n;
    if (((uintptr_t)p & 15u) == 0u) {
      fence();
      mfc_put((void *)p, ea, c, 2, 0, 0);
      wait_tag(2);
    } else {
      uint32_t skip = (uint32_t)((uintptr_t)p & 15u);
      const unsigned char *base = (const unsigned char *)((uintptr_t)p & ~(uintptr_t)15u);
      copy_aa(dma_scratch, base, c, skip);
      fence();
      mfc_put(dma_scratch, ea, c, 2, 0, 0);
      wait_tag(2);
    }
    p += c;
    ea += c;
    n -= c;
  }
}

static void rmw_span(uint64_t w0, uint64_t w1, const unsigned char *sb, uint64_t src_ea0) {
  uint64_t blk = w0 & ~15ull;
  rmw_copy(blk, (uint32_t)(w0 - blk), (uint32_t)(w1 - blk), sb, src_ea0);
}

static void store_range(uint64_t src_ea0, const float *src, uint32_t nsrc,
                        uint64_t own_lo, uint64_t own_hi,
                        uint64_t live_lo, uint64_t live_hi) {
  if (nsrc == 0 || own_lo >= own_hi) return;
  uint64_t src_ea1 = src_ea0 + (uint64_t)nsrc * 4ull;
  uint64_t w0 = src_ea0;
  if (own_lo > w0) w0 = own_lo;
  if (live_lo > w0) w0 = live_lo;
  uint64_t w1 = src_ea1;
  if (own_hi < w1) w1 = own_hi;
  if (live_hi < w1) w1 = live_hi;
  if (w0 >= w1) return;
  const unsigned char *sb = (const unsigned char *)src;
  uint64_t a_up = (w0 + 15ull) & ~15ull;
  uint64_t a_dn = w1 & ~15ull;
  if (a_up < a_dn) {
    if (w0 < a_up) rmw_span(w0, a_up, sb, src_ea0);
    put_bytes(sb, (uint32_t)(a_up - src_ea0), a_up, (uint32_t)(a_dn - a_up));
    if (a_dn < w1) rmw_span(a_dn, w1, sb, src_ea0);
  } else if ((w0 & ~15ull) == ((w1 - 1ull) & ~15ull)) {
    rmw_span(w0, w1, sb, src_ea0);
  } else {
    rmw_span(w0, a_up, sb, src_ea0);
    rmw_span(a_up, w1, sb, src_ea0);
  }
}

static void store_zeros(uint64_t arr_ea, uint64_t n, uint64_t own_lo, uint64_t own_hi) {
  uint64_t live_lo = arr_ea;
  uint64_t live_hi = arr_ea + n * 4ull;
  uint64_t w0 = own_lo > live_lo ? own_lo : live_lo;
  uint64_t w1 = own_hi < live_hi ? own_hi : live_hi;
  if (w0 >= w1 || own_lo >= own_hi) return;
  uint32_t z;
  vector unsigned char *zv = (vector unsigned char *)dma_scratch;
  for (z = 0; z < (16384u / 16u); z++) zv[z] = (vector unsigned char)spu_splats(0u);
  fence();
  uint64_t a_up = (w0 + 15ull) & ~15ull;
  uint64_t a_dn = w1 & ~15ull;
  if (a_up < a_dn) {
    if (w0 < a_up) rmw_zero(w0 & ~15ull, (uint32_t)(w0 & 15ull), 16u);
    uint64_t ea = a_up;
    uint64_t left = a_dn - a_up;
    while (left) {
      uint32_t c = left > 16384ull ? 16384u : (uint32_t)left;
      fence();
      mfc_put(dma_scratch, ea, c, 2, 0, 0);
      wait_tag(2);
      ea += c;
      left -= c;
    }
    if (a_dn < w1) rmw_zero(a_dn, 0u, (uint32_t)(w1 - a_dn));
  } else if ((w0 & ~15ull) == ((w1 - 1ull) & ~15ull)) {
    uint64_t blk = w0 & ~15ull;
    rmw_zero(blk, (uint32_t)(w0 - blk), (uint32_t)(w1 - blk));
  } else {
    uint64_t blk = w0 & ~15ull;
    rmw_zero(blk, (uint32_t)(w0 - blk), 16u);
    rmw_zero(a_up, 0u, (uint32_t)(w1 - a_up));
  }
}

static void owned_range(uint64_t ea, uint64_t n, uint32_t spe, uint32_t nspe,
                        uint64_t *elem0, uint64_t *elem1,
                        uint64_t *own_lo, uint64_t *own_hi) {
  *elem0 = 0;
  *elem1 = 0;
  *own_lo = 0;
  *own_hi = 0;
  if (nspe == 0 || n == 0) return;
  uint64_t live_lo = ea;
  uint64_t live_hi = ea + n * 4ull;
  uint64_t block0 = live_lo >> 4;
  uint64_t block1 = (live_hi + 15ull) >> 4;
  uint64_t nb = block1 - block0;
  uint64_t base = nb / nspe;
  uint64_t rem = nb % nspe;
  uint64_t cnt = base + (spe < rem ? 1ull : 0ull);
  uint64_t beg = (uint64_t)spe * base + (spe < rem ? (uint64_t)spe : rem);
  uint64_t blo = (block0 + beg) << 4;
  uint64_t bhi = (block0 + beg + cnt) << 4;
  *own_lo = blo;
  *own_hi = bhi;
  if (cnt == 0) {
    *own_hi = blo;
    return;
  }
  uint64_t ilo = blo > live_lo ? blo : live_lo;
  uint64_t ihi = bhi < live_hi ? bhi : live_hi;
  if (ilo >= ihi) {
    *own_hi = blo;
    return;
  }
  uint64_t e0 = 0;
  if (ilo > live_lo) e0 = (ilo - live_lo) / 4ull;
  uint64_t e1 = (ihi - live_lo + 3ull) / 4ull;
  if (e1 > n) e1 = n;
  if (e0 > n) e0 = n;
  if (e0 > e1) e0 = e1;
  *elem0 = e0;
  *elem1 = e1;
}

int cb_kernel(const cb_ctrl_t *c) {
  uint32_t spe = c->spe_index;
  uint32_t nspe = c->spe_count;
  uint64_t n = c->n;
  if (nspe == 0 || spe >= nspe || n == 0) return 0;

  union { float f; uint32_t u; } su, ru;
  su.f = c->fparam[1];
  ru.f = c->fparam[0];
  float sigma = su.f;
  float r = ru.f;

  uint64_t c0, c1, clo, chi, p0, p1, plo, phi;
  owned_range(c->ea_out[0], n, spe, nspe, &c0, &c1, &clo, &chi);
  owned_range(c->ea_out[1], n, spe, nspe, &p0, &p1, &plo, &phi);
  int have_c = (clo < chi) && (c0 < c1);
  int have_p = (plo < phi) && (p0 < p1);
  if (!have_c && !have_p) return 0;

  int sigma_pos = (su.u & 0x80000000u) == 0u && (su.u & 0x7fffffffu) != 0u;
  if (!sigma_pos) {
    if (have_c) store_zeros(c->ea_out[0], n, clo, chi);
    if (have_p) store_zeros(c->ea_out[1], n, plo, phi);
    return 0;
  }

  uint64_t lo, hi;
  if (have_c && have_p) {
    lo = c0 < p0 ? c0 : p0;
    hi = c1 > p1 ? c1 : p1;
  } else if (have_c) {
    lo = c0;
    hi = c1;
  } else {
    lo = p0;
    hi = p1;
  }
  if (lo >= hi) return 0;

  uint64_t ea_s = c->ea_in[0];
  uint64_t ea_k = c->ea_in[1];
  uint64_t ea_t = c->ea_in[2];
  uint64_t ea_c = c->ea_out[0];
  uint64_t ea_p = c->ea_out[1];
  uint64_t live_c1 = ea_c + n * 4ull;
  uint64_t live_p1 = ea_p + n * 4ull;

  meta_t meta[2];
  uint64_t idx = lo;
  uint32_t cnt0 = (uint32_t)((hi - idx) > (uint64_t)CHUNK ? (uint64_t)CHUNK : (hi - idx));
  start_get(0, idx, cnt0, ea_s, ea_k, ea_t, &meta[0]);
  int slot = 0;
  while (idx < hi) {
    uint32_t cnt = meta[slot].cnt;
    uint64_t next = idx + cnt;
    if (next < hi) {
      uint32_t ncnt = (uint32_t)((hi - next) > (uint64_t)CHUNK ? (uint64_t)CHUNK : (hi - next));
      start_get(slot ^ 1, next, ncnt, ea_s, ea_k, ea_t, &meta[slot ^ 1]);
    }
    wait_tag((uint32_t)slot);
    unpack_floats(buf_s, raw_s[slot], meta[slot].skip_s, cnt);
    unpack_floats(buf_k, raw_k[slot], meta[slot].skip_k, cnt);
    unpack_floats(buf_t, raw_t[slot], meta[slot].skip_t, cnt);
    /* Pad to a multiple of 4 so every live element stays on the vector path.
       A scalar tail would disagree with the other SPE on a block-spanning float. */
    {
      uint32_t cnt4 = (cnt + 3u) & ~3u;
      uint32_t pj;
      for (pj = cnt; pj < cnt4; pj++) {
        buf_s[pj] = 1.0f;
        buf_k[pj] = 1.0f;
        buf_t[pj] = 1.0f;
      }
      compute_chunk(buf_c, buf_p, buf_s, buf_k, buf_t, cnt4, r, sigma);
    }
    if (have_c)
      store_range(ea_c + idx * 4ull, buf_c, cnt, clo, chi, ea_c, live_c1);
    if (have_p)
      store_range(ea_p + idx * 4ull, buf_p, cnt, plo, phi, ea_p, live_p1);
    slot ^= 1;
    idx = next;
  }
  return 0;
}
