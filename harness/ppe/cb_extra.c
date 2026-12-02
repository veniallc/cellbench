#include "cb_ctrl.h"
#include "cb_rng.h"
#include "cb_bs.h"
#include <altivec.h>
#include <math.h>
float cb_rand_f32(void);
void cb_fill_f32(float *p, uint64_t n);
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fspan(uint64_t n) {
  uint64_t s = (n * 4ull + 15ull) & ~15ull;
  return s < 16ull ? 16ull : s;
}
static size_t t14_colsz(uint64_t nnz) {
  return (size_t)((nnz * 4ull + 15ull) & ~15ull);
}
static void t09_avoid_poison(uint32_t *u, uint64_t n) {
  uint64_t i;
  uint32_t acc = 0;
  for (i = 0; i < n; i++) {
    if (u[i] == 0x7FC0DEADu) u[i] ^= 1u;
    if (acc + u[i] == 0x7FC0DEADu) {
      u[i] += 1u;
      if (u[i] == 0x7FC0DEADu) u[i] += 1u;
    }
    acc += u[i];
  }
}
static uint64_t t10_flag_off(uint64_t n) {
  uint64_t elems = (n + 3ull) & ~3ull;
  return (elems + 4ull) * 4ull + elems * 4ull;
}
static uint32_t rnd_u32_nopois(void) {
  uint32_t v;
  do { v = (uint32_t)cb_rng_u64(); } while (v == 0x7FC0DEADu);
  return v;
}
static void draw_rs(float *r, float *sig) {
  *r = 0.01f + (float)(cb_rng_u64() % 20u) * 0.01f;
  *sig = 0.05f + (float)(cb_rng_u64() % 50u) * 0.01f;
}
static void fill_u32(uint32_t *p, uint64_t n) {
  uint64_t i;
  for (i = 0; i < n; i++) p[i] = rnd_u32_nopois();
}

static void layout_t09(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, uint64_t *need) {
  (void)m; (void)k;
  *x = (size_t)((n * 4ull + 15ull) & ~15ull);
  *o = *x;
  *y = 256;
  *need = 2ull * (uint64_t)*x + (uint64_t)*y + (uint64_t)*o + 1048576ull;
}
static void layout_t10(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, uint64_t *need) {
  (void)m; (void)k;
  *x = (size_t)fspan(n);
  *o = *x;
  *y = (size_t)t10_flag_off(n) + 256u;
  *need = 2ull * (uint64_t)*x + (uint64_t)*y + (uint64_t)*o + 1048576ull;
}
static void layout_t11(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, uint64_t *need) {
  (void)m; (void)k;
  *x = (size_t)((n + 15ull) & ~15ull);
  *y = 16;
  *o = 6ull * 256ull * 4ull;
  *need = 2ull * (uint64_t)*x + (uint64_t)*y + (uint64_t)*o + 1048576ull;
}
static void layout_t12(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, uint64_t *need) {
  (void)k;
  *x = (size_t)((m * n * 4ull + 15ull) & ~15ull);
  *y = 16;
  *o = *x;
  *need = 2ull * (uint64_t)*x + (uint64_t)*y + (uint64_t)*o + 1048576ull;
}
static void layout_t13(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, uint64_t *need) {
  (void)m; (void)k;
  *x = (size_t)((n * 16ull + 15ull) & ~15ull);
  *y = 16;
  *o = *x;
  *need = 2ull * (uint64_t)*x + (uint64_t)*y + (uint64_t)*o + 1048576ull;
}
static void layout_t14(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, uint64_t *need) {
  uint64_t rows = n, nnz = n * m;
  (void)k;
  *x = (size_t)(((rows + 1ull) * 4ull + 15ull) & ~15ull);
  *x += (size_t)((rows * 4ull + 15ull) & ~15ull);
  *y = t14_colsz(nnz) + (size_t)((nnz * 4ull + 15ull) & ~15ull);
  *o = (size_t)((rows * 4ull + 15ull) & ~15ull);
  *need = 2ull * (uint64_t)*x + 2ull * (uint64_t)*y + (uint64_t)*o + 1048576ull;
}
static void layout_t15(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, uint64_t *need) {
  (void)m; (void)k;
  *x = (size_t)fspan(n) * 3u;
  *y = 16;
  *o = (size_t)fspan(n) * 2u;
  *need = 2ull * (uint64_t)*x + (uint64_t)*y + (uint64_t)*o + 1048576ull;
}

static void live_n4(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) {
  (void)m; (void)k;
  off[0] = 0;
  len[0] = (size_t)(n * 4ull);
  *ns = 1;
}
static void live_t11(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) {
  (void)n; (void)m; (void)k;
  off[0] = 0;
  len[0] = 6ull * 256ull * 4ull;
  *ns = 1;
}
static void live_t12(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) {
  (void)k;
  off[0] = 0;
  len[0] = (size_t)(m * n * 4ull);
  *ns = 1;
}
static void live_t13(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) {
  (void)m; (void)k;
  off[0] = 0;
  len[0] = (size_t)(n * 16ull);
  *ns = 1;
}
static void live_t15(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) {
  (void)m; (void)k;
  off[0] = 0;
  len[0] = (size_t)(n * 4ull);
  off[1] = (size_t)fspan(n);
  len[1] = (size_t)(n * 4ull);
  *ns = 2;
}

static void fill_t09(int rep, void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn) {
  uint32_t *u = xv;
  uint64_t i;
  (void)ov; (void)m; (void)k; (void)turn;
  draw_rs(r, sig);
  if (rep == 6) {
    for (i = 0; i < 8 && i < n; i++) u[cb_rng_u64() % n] = rnd_u32_nopois();
  } else if (rep == 7) {
    for (i = 0; i < n; i++) u[i] = 1u;
  } else {
    fill_u32(u, n);
  }
  t09_avoid_poison(u, n);
  memset(yv, 0, 256);
}
static void fill_t10(int rep, void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn) {
  uint32_t *u = xv;
  uint64_t i;
  uint64_t q;
  (void)ov; (void)m; (void)k; (void)turn;
  draw_rs(r, sig);
  if (rep == 6) {
    for (i = 0; i < 8 && i < n; i++) u[cb_rng_u64() % n] = rnd_u32_nopois();
  } else if (rep == 7) {
    q = n / 4ull;
    for (i = 0; i < q; i++) u[i] = (uint32_t)i;
    for (i = 0; i < q; i++) u[q + i] = (uint32_t)(q - 1ull - i);
    for (i = 0; i < q; i++) u[2ull * q + i] = 7u;
    for (i = 3ull * q; i < n; i++) u[i] = (uint32_t)(i & 3u);
  } else {
    fill_u32(u, n);
  }
  memset(yv, 0, (size_t)t10_flag_off(n) + 256u);
}
static void fill_t11(int rep, void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn) {
  unsigned char *b = xv;
  uint64_t i;
  (void)yv; (void)ov; (void)m; (void)k; (void)turn;
  draw_rs(r, sig);
  if (rep == 6) {
    for (i = 0; i < 8 && i < n; i++) b[cb_rng_u64() % n] ^= 0x5au;
  } else if (rep == 7) {
    unsigned char v = (unsigned char)(cb_rng_u64() & 255u);
    memset(b, v, (size_t)n);
  } else {
    for (i = 0; i < n; i++) b[i] = (unsigned char)(cb_rng_u64() & 255u);
  }
}
static void fill_t12(int rep, void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn) {
  float *a = xv;
  uint64_t i, rows = m, cols = n;
  (void)yv; (void)ov; (void)k; (void)turn;
  draw_rs(r, sig);
  if (rep == 6) {
    for (i = 0; i < 8 && i < rows * cols; i++) a[cb_rng_u64() % (rows * cols)] = cb_rand_f32();
  } else if (rep == 7) {
    for (i = 0; i < rows * cols; i++) a[i] = (float)i;
  } else {
    cb_fill_f32(a, rows * cols);
  }
}
static void fill_t13(int rep, void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn) {
  float *a = xv;
  uint64_t i;
  (void)yv; (void)ov; (void)m; (void)k; (void)turn;
  draw_rs(r, sig);
  if (rep == 6) {
    for (i = 0; i < 8 && i < n; i++) {
      float mv = cb_rand_f32();
      if (mv < 0.f) mv = -mv;
      a[(cb_rng_u64() % n) * 4 + 3] = mv;
    }
  } else if (rep == 7) {
    for (i = 0; i < n; i++) {
      float side = i < n / 2 ? 0.f : 10.f;
      a[i * 4] = side; a[i * 4 + 1] = (float)i * 1e-4f; a[i * 4 + 2] = 0.f; a[i * 4 + 3] = 1.f;
    }
  } else {
    for (i = 0; i < n * 4; i++) a[i] = cb_rand_f32();
    for (i = 0; i < n; i++) if (a[i * 4 + 3] < 0.f) a[i * 4 + 3] = -a[i * 4 + 3];
  }
}
static void fill_t14(int rep, void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn) {
  uint32_t *rp = xv, *col;
  float *val, *vec;
  size_t rpsz = ((n + 1ull) * 4ull + 15ull) & ~15ull;
  uint64_t i, rows = n, nnz = n * (m ? m : 1ull);
  (void)ov; (void)k; (void)turn;
  draw_rs(r, sig);
  col = yv;
  val = (float *)((unsigned char *)yv + t14_colsz(nnz));
  vec = (float *)((unsigned char *)xv + rpsz);
  if (rep == 6) {
    for (i = 0; i < 8 && i < nnz; i++) val[cb_rng_u64() % nnz] = cb_rand_f32();
  } else if (rep == 7) {
    uint32_t acc = 0;
    uint64_t rad = 2, cap = m ? m : 1ull;
    if (m < 5) rad = m ? (m - 1ull) / 2ull : 0;
    for (i = 0; i < rows; i++) {
      uint64_t j0 = i > rad ? i - rad : 0, j1 = i + rad < rows ? i + rad : rows - 1, j, wrote = 0;
      rp[i] = acc;
      for (j = j0; j <= j1 && wrote < cap; j++) { col[acc] = (uint32_t)j; val[acc] = 1.f; acc++; wrote++; }
    }
    rp[rows] = acc;
    for (i = 0; i < rows; i++) vec[i] = 1.f;
  } else {
    uint32_t acc = 0, per = (uint32_t)(m ? m : 1ull);
    for (i = 0; i < rows; i++) {
      uint32_t t;
      rp[i] = acc;
      for (t = 0; t < per; t++) {
        col[acc] = (uint32_t)((i + t * 17u) % rows);
        val[acc] = cb_rand_f32();
        acc++;
      }
    }
    rp[rows] = acc;
    cb_fill_f32(vec, rows);
  }
}
static void fill_t15(int rep, void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn) {
  uint64_t span = fspan(n) / 4ull, i;
  float *s = xv, *kk = s + span, *tt = kk + span;
  (void)yv; (void)ov; (void)m; (void)k; (void)turn;
  if (rep == 6) {
    for (i = 0; i < 8 && i < n; i++) s[cb_rng_u64() % n] = 10.f + (float)(cb_rng_u64() % 500u);
    return;
  }
  draw_rs(r, sig);
  if (rep == 7) {
    *r = 0.05f;
    *sig = 0.2f;
    for (i = 0; i < n; i++) {
      int itm = (i & 1ull) == 0;
      s[i] = itm ? 200.f : 50.f;
      kk[i] = itm ? 50.f : 200.f;
      tt[i] = 1.f;
    }
  } else {
    for (i = 0; i < n; i++) {
      s[i] = 10.f + (float)(cb_rng_u64() % 1000u) * 0.1f;
      kk[i] = 10.f + (float)(cb_rng_u64() % 1000u) * 0.1f;
      tt[i] = 0.05f + (float)(cb_rng_u64() % 200u) * 0.01f;
    }
  }
}

static void b0_prefix(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  uint32_t *x = xv, *o = ov, s = 0;
  uint64_t i;
  (void)yv; (void)m; (void)k; (void)r; (void)sig;
  for (i = 0; i < n; i++) { s += x[i]; o[i] = s; }
}
static void b1_prefix(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  uint32_t *x = xv, *o = ov;
  vector unsigned int cv = vec_splat_u32(0);
  uint64_t i = 0;
  uint32_t s;
  (void)yv; (void)m; (void)k; (void)r; (void)sig;
  if (((uintptr_t)x | (uintptr_t)o) & 15u) { b0_prefix(xv, yv, ov, n, m, k, r, sig); return; }
  for (; i + 4 <= n; i += 4) {
    vector unsigned int v = vec_ld(0, x + i);
    vector unsigned int z = vec_splat_u32(0);
    vector unsigned int t = vec_sld(z, v, 12);
    v = vec_add(v, t);
    t = vec_sld(z, v, 8);
    v = vec_add(v, t);
    v = vec_add(v, cv);
    vec_st(v, 0, o + i);
    cv = vec_splat(v, 3);
  }
  {
    uint32_t tmp[4] __attribute__((aligned(16)));
    vec_st(cv, 0, tmp);
    s = tmp[0];
  }
  for (; i < n; i++) { s += x[i]; o[i] = s; }
}
static int cmp_u32(const void *p, const void *q) {
  uint32_t x = *(const uint32_t *)p, y = *(const uint32_t *)q;
  return (x > y) - (x < y);
}
static void b0_sort(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  (void)yv; (void)m; (void)k; (void)r; (void)sig;
  memcpy(ov, xv, n * 4);
  qsort(ov, (size_t)n, 4, cmp_u32);
}
static void radix_u32(uint32_t *a, uint32_t *tmp, uint64_t n) {
  uint64_t i;
  unsigned p;
  uint32_t *src = a, *dst = tmp;
  for (p = 0; p < 32; p += 8) {
    uint32_t cnt[256], off[256], c;
    memset(cnt, 0, sizeof cnt);
    for (i = 0; i < n; i++) cnt[(src[i] >> p) & 255u]++;
    off[0] = 0;
    for (c = 1; c < 256; c++) off[c] = off[c - 1] + cnt[c - 1];
    for (i = 0; i < n; i++) dst[off[(src[i] >> p) & 255u]++] = src[i];
    { uint32_t *sw = src; src = dst; dst = sw; }
  }
}
static void b1_sort(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  (void)m; (void)k; (void)r; (void)sig;
  memcpy(ov, xv, n * 4);
  radix_u32(ov, yv, n);
}
static void b0_hist(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  const unsigned char *x = xv;
  uint32_t *o = ov;
  uint64_t i;
  (void)yv; (void)m; (void)k; (void)r; (void)sig;
  memset(o, 0, 256 * 4);
  for (i = 0; i < n; i++) o[x[i]]++;
}
static void b1_hist(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  const unsigned char *x = xv;
  uint32_t *o = ov;
  uint32_t h0[256], h1[256], h2[256], h3[256];
  uint64_t i = 0;
  int b;
  (void)yv; (void)m; (void)k; (void)r; (void)sig;
  memset(h0, 0, sizeof h0); memset(h1, 0, sizeof h1);
  memset(h2, 0, sizeof h2); memset(h3, 0, sizeof h3);
  for (; i + 4 <= n; i += 4) { h0[x[i]]++; h1[x[i + 1]]++; h2[x[i + 2]]++; h3[x[i + 3]]++; }
  for (; i < n; i++) h0[x[i]]++;
  for (b = 0; b < 256; b++) o[b] = h0[b] + h1[b] + h2[b] + h3[b];
}
static void b0_trans(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  const float *a = xv;
  float *o = ov;
  uint64_t i, j;
  (void)yv; (void)k; (void)r; (void)sig;
  for (i = 0; i < m; i++) for (j = 0; j < n; j++) o[j * m + i] = a[i * n + j];
}
static void b1_trans(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  const float *a = xv;
  float *o = ov;
  uint64_t ii, jj, i, j;
  (void)yv; (void)k; (void)r; (void)sig;
  for (ii = 0; ii < m; ii += 32) {
    for (jj = 0; jj < n; jj += 32) {
      uint64_t i1 = ii + 32 < m ? ii + 32 : m;
      uint64_t j1 = jj + 32 < n ? jj + 32 : n;
      for (i = ii; i < i1; i++)
        for (j = jj; j < j1; j++) o[j * m + i] = a[i * n + j];
    }
  }
}
typedef struct { double ax, ay, az, sxa, sya, sza; } nbacc;
static void nbody_acc(const float *a, uint64_t n, uint64_t i, nbacc *o) {
  uint64_t j;
  double ax = 0, ay = 0, az = 0, sxa = 0, sya = 0, sza = 0;
  double xi = a[i * 4], yi = a[i * 4 + 1], zi = a[i * 4 + 2];
  for (j = 0; j < n; j++) if (j != i) {
    double dx = (double)a[j * 4] - xi, dy = (double)a[j * 4 + 1] - yi, dz = (double)a[j * 4 + 2] - zi;
    double r2 = dx * dx + dy * dy + dz * dz + 0.01;
    double inv = 1.0 / sqrt(r2);
    double s = (double)a[j * 4 + 3] * inv * inv * inv;
    double tx = s * dx, ty = s * dy, tz = s * dz;
    ax += tx; ay += ty; az += tz;
    sxa += fabs(tx); sya += fabs(ty); sza += fabs(tz);
  }
  o->ax = ax; o->ay = ay; o->az = az; o->sxa = sxa; o->sya = sya; o->sza = sza;
}
static void nbody_i(const float *a, float *o, uint64_t n, uint64_t b, uint64_t e) {
  uint64_t i;
  for (i = b; i < e; i++) {
    nbacc acc;
    nbody_acc(a, n, i, &acc);
    o[i * 4] = (float)acc.ax; o[i * 4 + 1] = (float)acc.ay; o[i * 4 + 2] = (float)acc.az; o[i * 4 + 3] = 0.f;
  }
}
typedef struct { const float *a; float *o; uint64_t n, b, e; } nbjob;
static void *nbody_half(void *p) { nbjob *j = p; nbody_i(j->a, j->o, j->n, j->b, j->e); return 0; }
static void b0_nbody(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  (void)yv; (void)m; (void)k; (void)r; (void)sig;
  nbody_i(xv, ov, n, 0, n);
}
static void b1_nbody(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  nbjob A, B;
  pthread_t th;
  (void)m; (void)k; (void)r; (void)sig;
  if (n < 64) { b0_nbody(xv, yv, ov, n, m, k, r, sig); return; }
  A.a = B.a = xv; A.o = B.o = ov; A.n = B.n = n; A.b = 0; A.e = B.b = n / 2; B.e = n;
  pthread_create(&th, 0, nbody_half, &B);
  nbody_half(&A);
  pthread_join(th, 0);
}
static void spmv_args(void *xv, void *yv, uint64_t n, uint64_t m, uint32_t **rp, uint32_t **col, float **val, float **vec, uint64_t *nnz) {
  size_t rpsz = ((n + 1ull) * 4ull + 15ull) & ~15ull;
  *nnz = n * m;
  *rp = xv;
  *col = yv;
  *val = (float *)((unsigned char *)yv + t14_colsz(*nnz));
  *vec = (float *)((unsigned char *)xv + rpsz);
}
static void spmv_rows(const uint32_t *rp, const uint32_t *col, const float *val, const float *vec, float *o, uint64_t b, uint64_t e) {
  uint64_t i;
  uint32_t t;
  for (i = b; i < e; i++) {
    double s = 0;
    for (t = rp[i]; t < rp[i + 1]; t++) s += (double)val[t] * (double)vec[col[t]];
    o[i] = (float)s;
  }
}
static void spmv_rows_f32(const uint32_t *rp, const uint32_t *col, const float *val, const float *vec, float *o, uint64_t b, uint64_t e) {
  uint64_t i;
  for (i = b; i < e; i++) {
    uint32_t t = rp[i], end = rp[i + 1];
    if (end - t == 1u) {
      o[i] = val[t] * vec[col[t]];
    } else if (end - t < 4u) {
      float s = 0.f;
      for (; t < end; t++) s += val[t] * vec[col[t]];
      o[i] = s;
    } else {
      float s0 = 0.f, s1 = 0.f, s2 = 0.f, s3 = 0.f;
      for (; t + 4 <= end; t += 4) {
        s0 += val[t] * vec[col[t]];
        s1 += val[t + 1] * vec[col[t + 1]];
        s2 += val[t + 2] * vec[col[t + 2]];
        s3 += val[t + 3] * vec[col[t + 3]];
      }
      for (; t < end; t++) s0 += val[t] * vec[col[t]];
      o[i] = (s0 + s1) + (s2 + s3);
    }
  }
}
static void b0_spmv(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  uint32_t *rp, *col; float *val, *vec; uint64_t nnz;
  (void)k; (void)r; (void)sig;
  spmv_args(xv, yv, n, m, &rp, &col, &val, &vec, &nnz);
  (void)nnz;
  spmv_rows(rp, col, val, vec, ov, 0, n);
}
static void b1_spmv(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  uint32_t *rp, *col; float *val, *vec; uint64_t nnz;
  (void)k; (void)r; (void)sig;
  spmv_args(xv, yv, n, m, &rp, &col, &val, &vec, &nnz);
  (void)nnz;
  spmv_rows_f32(rp, col, val, vec, ov, 0, n);
}
static void bs_one(double S, double K, double T, double r, double sig, float *C, float *P) {
  double c, p;
  CB_BS_PRICE(S, K, T, r, sig, &c, &p, sqrt, log, exp, erf, 0.5, 1.0, 0.0);
  *C = (float)c;
  *P = (float)p;
}
static void b0_bs(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  float *s = xv, *o = ov;
  uint64_t span = fspan(n) / 4ull, i;
  float *kk = s + span, *tt = kk + span, *C = o, *P = C + span;
  (void)yv; (void)m; (void)k;
  for (i = 0; i < n; i++) bs_one(s[i], kk[i], tt[i], r, sig, &C[i], &P[i]);
}
typedef struct { float *s, *k, *t, *C, *P; uint64_t b, e; float r, sig; } bsjob;
static void *bs_half(void *p) {
  bsjob *j = p;
  uint64_t i;
  for (i = j->b; i < j->e; i++) bs_one(j->s[i], j->k[i], j->t[i], j->r, j->sig, &j->C[i], &j->P[i]);
  return 0;
}
static void b1_bs(void *xv, void *yv, void *ov, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  bsjob A, B;
  pthread_t th;
  uint64_t span = fspan(n) / 4ull;
  float *s = xv, *o = ov, *kk = s + span, *tt = kk + span, *C = o, *P = C + span;
  (void)yv; (void)m; (void)k;
  if (n < 256) { b0_bs(xv, yv, ov, n, m, k, r, sig); return; }
  A.s = B.s = s; A.k = B.k = kk; A.t = B.t = tt; A.C = B.C = C; A.P = B.P = P;
  A.r = B.r = r; A.sig = B.sig = sig; A.b = 0; A.e = B.b = n / 2; B.e = n;
  pthread_create(&th, 0, bs_half, &B);
  bs_half(&A);
  pthread_join(th, 0);
}

static int check_prefix(const void *xv, const void *yv, const void *ov, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio) {
  const uint32_t *x = xv, *o = ov;
  uint32_t s = 0;
  uint64_t i;
  (void)yv; (void)m; (void)k; (void)spes; (void)r; (void)sig;
  for (i = 0; i < n; i++) { s += x[i]; if (o[i] != s) { *ratio = 1; return 0; } }
  *ratio = 0;
  return 1;
}
static int check_sort(const void *xv, const void *yv, const void *ov, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio) {
  const uint32_t *x = xv, *o = ov;
  uint32_t *t = malloc(n * 4);
  uint64_t i;
  (void)yv; (void)m; (void)k; (void)spes; (void)r; (void)sig;
  if (!t) return -1;
  memcpy(t, x, n * 4);
  qsort(t, (size_t)n, 4, cmp_u32);
  for (i = 1; i < n; i++) if (o[i] < o[i - 1]) { free(t); *ratio = 1; return 0; }
  if (memcmp(t, o, n * 4) != 0) { free(t); *ratio = 1; return 0; }
  free(t);
  *ratio = 0;
  return 1;
}
static int check_hist(const void *xv, const void *yv, const void *ov, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio) {
  const unsigned char *x = xv;
  const uint32_t *o = ov;
  uint32_t ref[256], got[256];
  uint64_t i;
  int s, b;
  (void)yv; (void)m; (void)k; (void)r; (void)sig;
  memset(ref, 0, sizeof ref);
  memset(got, 0, sizeof got);
  for (i = 0; i < n; i++) ref[x[i]]++;
  for (s = 0; s < spes && s < 6; s++) for (b = 0; b < 256; b++) got[b] += o[s * 256 + b];
  if (memcmp(ref, got, sizeof ref) != 0) { *ratio = 1; return 0; }
  *ratio = 0;
  return 1;
}
static int check_trans(const void *xv, const void *yv, const void *ov, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio) {
  const float *a = xv, *o = ov;
  uint64_t i, j;
  (void)yv; (void)k; (void)spes; (void)r; (void)sig;
  for (i = 0; i < m; i++) for (j = 0; j < n; j++)
    if (o[j * m + i] != a[i * n + j]) { *ratio = 1; return 0; }
  *ratio = 0;
  return 1;
}
static int check_nbody(const void *xv, const void *yv, const void *ov, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio) {
  const float *a = xv, *o = ov;
  uint64_t i;
  double worst = 0;
  (void)yv; (void)m; (void)k; (void)spes; (void)r; (void)sig;
  for (i = 0; i < n; i++) {
    nbacc acc;
    double u = 1.0 / 8192.0, bx, by, bz, e;
    double ox = (double)o[i * 4], oy = (double)o[i * 4 + 1], oz = (double)o[i * 4 + 2], ow = (double)o[i * 4 + 3];
    if (!isfinite(ox) || !isfinite(oy) || !isfinite(oz) || !isfinite(ow)) { *ratio = 1e9; return 0; }
    nbody_acc(a, n, i, &acc);
    bx = u * acc.sxa; by = u * acc.sya; bz = u * acc.sza;
    if (bx < 1e-30) bx = 1e-30;
    if (by < 1e-30) by = 1e-30;
    if (bz < 1e-30) bz = 1e-30;
    e = fabs(ox - acc.ax) / bx; if (e > worst) worst = e;
    if (fabs(ox - acc.ax) > bx) { *ratio = e; return 0; }
    e = fabs(oy - acc.ay) / by; if (e > worst) worst = e;
    if (fabs(oy - acc.ay) > by) { *ratio = e; return 0; }
    e = fabs(oz - acc.az) / bz; if (e > worst) worst = e;
    if (fabs(oz - acc.az) > bz) { *ratio = e; return 0; }
    if (o[i * 4 + 3] != 0.f) { *ratio = 1; return 0; }
  }
  *ratio = worst;
  return 1;
}
static int check_spmv(const void *xv, const void *yv, const void *ov, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio) {
  uint32_t *rp, *col;
  float *val, *vec;
  const float *o = ov;
  uint64_t i, nnz;
  uint32_t t;
  double worst = 0;
  const double u = 1.0 / 8388608.0;
  (void)k; (void)spes; (void)r; (void)sig;
  spmv_args((void *)xv, (void *)yv, n, m, &rp, &col, &val, &vec, &nnz);
  (void)nnz;
  for (i = 0; i < n; i++) {
    double ref = 0, ab = 0, bound, err;
    uint32_t nnzrow = rp[i + 1] - rp[i];
    for (t = rp[i]; t < rp[i + 1]; t++) {
      double prod = (double)val[t] * (double)vec[col[t]];
      ref += prod;
      ab += fabs(prod);
    }
    bound = (nnzrow + 8.0) * u * ab;
    if (bound < 1e-30) bound = 1e-30;
    if (!isfinite((double)o[i])) { *ratio = 1e9; return 0; }
    err = fabs((double)o[i] - ref);
    if (err / bound > worst) worst = err / bound;
    if (err > bound) { *ratio = worst; return 0; }
  }
  *ratio = worst;
  return 1;
}
static int check_bs(const void *xv, const void *yv, const void *ov, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio) {
  const float *s = xv, *o = ov;
  uint64_t span = fspan(n) / 4ull, i;
  double worst = 0;
  const float *kk = s + span, *tt = kk + span, *C = o, *P = C + span;
  (void)yv; (void)m; (void)k; (void)spes;
  for (i = 0; i < n; i++) {
    float rc, rp;
    double br, bp, er, ep, oc = (double)C[i], op = (double)P[i];
    if (!isfinite(oc) || !isfinite(op)) { *ratio = 1e9; return 0; }
    bs_one(s[i], kk[i], tt[i], r, sig, &rc, &rp);
    br = 1e-4 * (fabs((double)rc) > 1.0 ? fabs((double)rc) : 1.0);
    bp = 1e-4 * (fabs((double)rp) > 1.0 ? fabs((double)rp) : 1.0);
    er = fabs(oc - (double)rc);
    ep = fabs(op - (double)rp);
    if (er / br > worst) worst = er / br;
    if (ep / bp > worst) worst = ep / bp;
    if (er > br || ep > bp) { *ratio = worst; return 0; }
  }
  *ratio = worst;
  return 1;
}

static void eas_t10(cb_ctrl_t *c, void *x, void *y, void *o, uint64_t n, uint64_t m) {
  (void)x; (void)y; (void)o; (void)n; (void)m;
  c->ea_in[1] = 0;
  c->ea_in[2] = 0;
  c->ea_in[3] = 0;
}
static void eas_t14(cb_ctrl_t *c, void *x, void *y, void *o, uint64_t n, uint64_t m) {
  size_t rpsz = ((n + 1ull) * 4ull + 15ull) & ~15ull;
  uint64_t nnz = n * m;
  c->ea_scratch = 0;
  c->scratch_bytes = 0;
  c->ea_in[0] = (uint64_t)(uintptr_t)x;
  c->ea_in[1] = (uint64_t)(uintptr_t)y;
  c->ea_in[2] = (uint64_t)(uintptr_t)((unsigned char *)y + t14_colsz(nnz));
  c->ea_in[3] = (uint64_t)(uintptr_t)((unsigned char *)x + rpsz);
  c->ea_out[0] = (uint64_t)(uintptr_t)o;
}
static void eas_t15(cb_ctrl_t *c, void *x, void *y, void *o, uint64_t n, uint64_t m) {
  uint64_t span = fspan(n);
  (void)y; (void)m;
  c->ea_in[0] = (uint64_t)(uintptr_t)x;
  c->ea_in[1] = (uint64_t)(uintptr_t)x + span;
  c->ea_in[2] = (uint64_t)(uintptr_t)x + 2ull * span;
  c->ea_out[0] = (uint64_t)(uintptr_t)o;
  c->ea_out[1] = (uint64_t)(uintptr_t)o + span;
}

typedef void (*layout_fn)(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, uint64_t *need);
typedef void (*live_fn)(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns);
typedef void (*fill_fn)(int rep, void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn);
typedef void (*base_fn)(void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float r, float sig);
typedef int (*check_fn)(const void *x, const void *y, const void *o, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio);
typedef void (*eas_fn)(cb_ctrl_t *c, void *x, void *y, void *o, uint64_t n, uint64_t m);
typedef struct {
  int id;
  int snap_y;
  layout_fn layout;
  live_fn live;
  fill_fn fill;
  base_fn b0, b1;
  check_fn check;
  eas_fn eas;
} xb_ops;

static const xb_ops EXTRA[] = {
  { 9, 0, layout_t09, live_n4, fill_t09, b0_prefix, b1_prefix, check_prefix, 0 },
  { 10, 0, layout_t10, live_n4, fill_t10, b0_sort, b1_sort, check_sort, eas_t10 },
  { 11, 0, layout_t11, live_t11, fill_t11, b0_hist, b1_hist, check_hist, 0 },
  { 12, 0, layout_t12, live_t12, fill_t12, b0_trans, b1_trans, check_trans, 0 },
  { 13, 0, layout_t13, live_t13, fill_t13, b0_nbody, b1_nbody, check_nbody, 0 },
  { 14, 1, layout_t14, live_n4, fill_t14, b0_spmv, b1_spmv, check_spmv, eas_t14 },
  { 15, 0, layout_t15, live_t15, fill_t15, b0_bs, b1_bs, check_bs, eas_t15 },
};
static const xb_ops *ops(int id) {
  unsigned i;
  for (i = 0; i < sizeof EXTRA / sizeof EXTRA[0]; i++) if (EXTRA[i].id == id) return &EXTRA[i];
  return 0;
}

void cb_extra_layout(int id, uint64_t n, uint64_t m, uint64_t k, size_t *xb, size_t *yb, size_t *ob, uint64_t *need) {
  const xb_ops *op = ops(id);
  if (!op) { *xb = *yb = *ob = 16; *need = 48; return; }
  op->layout(n, m, k, xb, yb, ob, need);
  if (*xb < 16) *xb = 16;
  if (*yb < 16) *yb = 16;
  if (*ob < 16) *ob = 16;
}
int cb_extra_live(int id, uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2]) {
  const xb_ops *op = ops(id);
  int ns = 0;
  if (!op) return 0;
  op->live(n, m, k, off, len, &ns);
  return ns;
}
size_t cb_extra_xsnap(int id, uint64_t n, uint64_t m, uint64_t k) {
  size_t x, y, o; uint64_t need;
  cb_extra_layout(id, n, m, k, &x, &y, &o, &need);
  (void)y; (void)o; (void)need;
  return x;
}
size_t cb_extra_ysnap(int id, uint64_t n, uint64_t m, uint64_t k) {
  const xb_ops *op = ops(id);
  size_t x, y, o; uint64_t need;
  if (!op || !op->snap_y) return 0;
  cb_extra_layout(id, n, m, k, &x, &y, &o, &need);
  (void)x; (void)o; (void)need;
  return y;
}
void cb_extra_fill(int id, int rep, void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn) {
  const xb_ops *op = ops(id);
  if (op) op->fill(rep, x, y, o, n, m, k, r, sig, turn);
}
void cb_b0_extra(int id, void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  const xb_ops *op = ops(id);
  if (op) op->b0(x, y, o, n, m, k, r, sig);
}
void cb_b1_extra(int id, void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float r, float sig) {
  const xb_ops *op = ops(id);
  if (op) op->b1(x, y, o, n, m, k, r, sig);
}
int cb_extra_check(int id, const void *x, const void *y, const void *o, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio) {
  const xb_ops *op = ops(id);
  if (!op) return 0;
  return op->check(x, y, o, n, m, k, spes, r, sig, ratio);
}
void cb_extra_eas(int id, cb_ctrl_t *c, void *x, void *y, void *o, uint64_t n, uint64_t m, float r, float sig) {
  const xb_ops *op = ops(id);
  size_t xb, yb, ob;
  uint64_t need;
  c->fparam[0] = r;
  c->fparam[1] = sig;
  if (!op) return;
  cb_extra_layout(id, n, m, n, &xb, &yb, &ob, &need);
  (void)xb; (void)ob; (void)need;
  c->ea_scratch = (uint64_t)(uintptr_t)y;
  c->scratch_bytes = yb;
  if (op->eas) op->eas(c, x, y, o, n, m);
}
