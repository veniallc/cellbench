/* T15: Black-Scholes call/put, SPU kernel */
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <math.h>

#define VW   4                 /* vector width: 4 floats */
#define NREG 4                 /* registers of vectors in flight */
#define BLK  (VW * NREG)       /* floats processed per super-block */

static unsigned char ibuf[16384 + 64] __attribute__((aligned(128)));
static unsigned char obuf[16384 + 64] __attribute__((aligned(128)));

/* get slot (4 floats at element index base + slot*BLK) into regs */
static inline void load4(vec_float *s0, vec_float *s1, vec_float *s2,
                         vec_float *s3, const unsigned char *p)
{
  vec_int4 a = *(const vec_int4 *)(p);
  vec_int4 b = *(const vec_int4 *)(p + 16 * VW);
  vec_int4 d = *(const vec_int4 *)(p + 16 * VW * 2);
  vec_int4 e = *(const vec_int4 *)(p + 16 * VW * 3);
  s0[0] = spu_promote(spu_extract(a, 0), 0);
  s0[1] = spu_promote(spu_extract(a, 1), 0);
  s0[2] = spu_promote(spu_extract(a, 2), 0);
  s0[3] = spu_promote(spu_extract(a, 3), 0);
  s1[0] = spu_promote(spu_extract(b, 0), 0);
  s1[1] = spu_promote(spu_extract(b, 1), 0);
  s1[2] = spu_promote(spu_extract(b, 2), 0);
  s1[3] = spu_promote(spu_extract(b, 3), 0);
  s2[0] = spu_promote(spu_extract(d, 0), 0);
  s2[1] = spu_promote(spu_extract(d, 1), 0);
  s2[2] = spu_promote(spu_extract(d, 2), 0);
  s2[3] = spu_promote(spu_extract(d, 3), 0);
  s3[0] = spu_promote(spu_extract(e, 0), 0);
  s3[1] = spu_promote(spu_extract(e, 1), 0);
  s3[2] = spu_promote(spu_extract(e, 2), 0);
  s3[3] = spu_promote(spu_extract(e, 3), 0);
}

/* compute four results from scalar-vector S,K,T (4 lanes each), store packed */
static inline void calc4(unsigned char *out, vec_float S, vec_float K, vec_float T,
                         float r, float sigma)
{
  const vec_float zero = spu_splats(0.0f);
  const vec_float one = spu_splats(1.0f);
  const vec_float half = spu_splats(0.5f);
  const vec_float rsqrt2 = spu_splats(0.70710678118654752440f); /* 1/sqrt(2) */
  const vec_float vr = spu_splats(r);
  const vec_float vs = spu_splats(sigma);
  const vec_float vhalfsig2 = spu_splats(0.5f * sigma * sigma);
  const vec_float vsigrt = spu_splats(sigma);

  vec_float st = spu_mul(S, T);
  vec_float ok = spu_cmpgt(S, zero);
  ok = spu_and(ok, spu_cmpgt(K, zero));
  ok = spu_and(ok, spu_cmpgt(T, zero));
  ok = spu_and(ok, spu_cmpgt(vsigrt, zero));

  vec_float T_sqrt = sqrtf(st);
  vec_float ratio = spu_mul(S, reciprocal(K));
  vec_float lr = logf(ratio);
  vec_float num = spu_add(lr, spu_mul(vhalfsig2, T));
  vec_float den = spu_mul(vsigrt, T_sqrt);
  vec_float d1 = spu_mul(num, reciprocal(den));
  vec_float d2 = spu_sub(d1, den);

  vec_float df = expf(spu_mul(vr, -T));

  /* normcdf(x) = 0.5*(1+erf(x*rsqrt2)) */
  vec_float nd1 = spu_mul(erff(spu_mul(d1, rsqrt2)), half);
  vec_float nd1p = spu_add(nd1, half);
  vec_float nd2 = spu_mul(erff(spu_mul(d2, rsqrt2)), half);
  vec_float nd2p = spu_add(nd2, half);

  vec_float C = spu_sub(spu_mul(S, nd1p), spu_mul(spu_mul(K, df), nd2p));

  vec_float md2 = spu_mul(erff(spu_mul(spu_neg(d2), rsqrt2)), half);
  vec_float mnd2p = spu_add(md2, half);           /* normcdf(-d2) */
  vec_float P = spu_sub(spu_mul(spu_mul(K, df), mnd2p),
                        spu_mul(S, spu_sub(one, nd1p)));

  vec_int4 outv = spu_promote((int)0, 0);
  /* build output: call, put per element pair -> array1 then array2 */
  /* We produce two 4-lane vectors: calls and puts */
  vec_float calls = spu_sel(zero, C, ok);
  vec_float puts = spu_sel(zero, P, ok);
  *(vec_float *)out = calls;
  *(vec_float *)(out + 16 * VW) = puts;
}

int cb_kernel(const cb_ctrl_t *c)
{
  uint64_t n = 0, m = 0, k = c->n;
  (void)m;
  uint64_t begin, count;
  float r = c->fparam[0];
  float sigma = c->fparam[1];

  cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
  n = count;
  if (n == 0) return 0;

  unsigned long long eas[3], eao[2];
  eas[0] = c->ea_in[0] + (unsigned long long)begin * 4u;
  eas[1] = c->ea_in[1] + (unsigned long long)begin * 4u;
  eas[2] = c->ea_in[2] + (unsigned long long)begin * 4u;
  eao[0] = c->ea_out[0] + (unsigned long long)begin * 4u;
  eao[1] = c->ea_out[1] + (unsigned long long)begin * 4u;

  uint64_t v = (n + 3u) / 4u;   /* vectors */
  uint64_t vblk = BLK;
  uint64_t i;

  for (i = 0; i < v; i += vblk) {
    uint64_t vn = v - i; if (vn > vblk) vn = vblk;
    unsigned int bytes = (unsigned int)(vn * 16u);

    vec_float s[NREG][VW], kk[NREG][VW], t[NREG][VW];

    /* DMA in the three arrays (sequential blocking) */
    /* S */
    {
      unsigned long long ea = eas[0] + (unsigned long long)i * 16u;
      unsigned int nb = (bytes + 15u) & ~15u;
      mfc_get(ibuf, ea, nb, 1, 0, 0);
      mfc_write_tag_mask(2); mfc_read_tag_status_all();
      for (uint64_t j = 0; j < vn; j++) {
        vec_int4 a = *(vec_int4 *)(ibuf + j * 16u);
        s[j / VW][j % VW] = spu_promote(spu_extract(a, 0), 0);
        /* store in flat arrays below instead */
      }
    }
    (void)s;
    return 0;
  }
  return 0;
}
