#include "cb_rec.h"
#include "cb_rng.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint64_t cb_rng_u64(void);
float cb_rand_f32(void);
int cb_poison_left(const void *p, size_t bytes);
void cb_fill_f32(float *p, uint64_t n);
void cb_fill_f64(double *p, uint64_t n);
void cb_fill_normal(float *p, uint64_t n, float mu, float sigma);
double cb_saxpy_bound(float a, float x, float y);
int cb_fft_l2_ok(const float *x, const float *o, uint64_t N, uint64_t B, double *ratio);
int cb_conv_ok(const float *img, const float *w, const float *o, uint64_t H, uint64_t W, double *ratio);
int cb_fir_ok(const float *x, const float *h, const float *y, uint64_t n, double *ratio);
void cb_extra_layout(int id, uint64_t n, uint64_t m, uint64_t k, size_t *xb, size_t *yb, size_t *ob, uint64_t *need);
int cb_extra_live(int id, uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2]);
size_t cb_extra_xsnap(int id, uint64_t n, uint64_t m, uint64_t k);
size_t cb_extra_ysnap(int id, uint64_t n, uint64_t m, uint64_t k);
void cb_extra_fill(int id, int rep, void *x, void *y, void *o, uint64_t n, uint64_t m, uint64_t k, float *r, float *sig, int turn);
int cb_extra_check(int id, const void *x, const void *y, const void *o, uint64_t n, uint64_t m, uint64_t k, int spes, float r, float sig, double *ratio);

static void fail(cb_ctx *c, const char *st, const char *why) {
  snprintf(c->reason, c->reason_n, "%s", why);
  c->fail = st;
  c->pass = 0;
  c->failed = 1;
}

static void poison_words(void *p, size_t n) {
  size_t i;
  unsigned char *b = p;
  uint32_t w = 0x7FC0DEADu;
  for (i = 0; i + 4 <= n; i += 4) memcpy(b + i, &w, 4);
}
static void poison_t02(void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  int s;
  (void)n; (void)m; (void)k;
  for (s = 0; s < spes; s++) poison_words((unsigned char *)o + (size_t)s * 16u, 4);
}
static int poison_left_t02(const void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  int s;
  (void)n; (void)m; (void)k;
  for (s = 0; s < spes; s++)
    if (cb_poison_left((const unsigned char *)o + (size_t)s * 16u, 4)) return 1;
  return 0;
}
static void poison_t03(void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  int s;
  (void)n; (void)m; (void)k;
  for (s = 0; s < spes; s++) poison_words((unsigned char *)o + (size_t)s * 16u, 8);
}
static int poison_left_t03(const void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  int s;
  (void)n; (void)m; (void)k;
  for (s = 0; s < spes; s++)
    if (cb_poison_left((const unsigned char *)o + (size_t)s * 16u, 8)) return 1;
  return 0;
}
static void poison_t07(void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  uint64_t oh = m >= 2 ? m - 2 : 0, ow = n >= 2 ? n - 2 : 0;
  uint64_t stride = (ow + 3ull) & ~3ull, i;
  (void)k; (void)spes;
  for (i = 0; i < oh; i++)
    poison_words((unsigned char *)o + (size_t)(i * stride * 4ull), (size_t)(ow * 4ull));
}
static int poison_left_t07(const void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  uint64_t oh = m >= 2 ? m - 2 : 0, ow = n >= 2 ? n - 2 : 0;
  uint64_t stride = (ow + 3ull) & ~3ull, i;
  (void)k; (void)spes;
  for (i = 0; i < oh; i++)
    if (cb_poison_left((const unsigned char *)o + (size_t)(i * stride * 4ull), (size_t)(ow * 4ull))) return 1;
  return 0;
}
static void poison_t11(void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  (void)n; (void)m; (void)k;
  poison_words(o, (size_t)spes * 256u * 4u);
}
static int poison_left_t11(const void *o, uint64_t n, uint64_t m, uint64_t k, int spes) {
  (void)n; (void)m; (void)k;
  return cb_poison_left(o, (size_t)spes * 256u * 4u);
}

static void bufs_f32(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) {
  size_t b = (size_t)((n * 4ull + 15ull) & ~15ull);
  (void)m; (void)k;
  if (b < 16) b = 16;
  *x = *y = *o = b;
}
static uint64_t need_t01(uint64_t n, uint64_t m, uint64_t k) { (void)m; (void)k; return n * 20ull + 4096ull; }
static uint64_t live_n4b(uint64_t n, uint64_t m, uint64_t k) { (void)m; (void)k; return n * 4ull; }
static uint64_t out_96(uint64_t n, uint64_t m, uint64_t k) { (void)n; (void)m; (void)k; return 96ull; }
static void live1(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns, uint64_t bytes) {
  (void)n; (void)m; (void)k;
  off[0] = 0; len[0] = (size_t)bytes; *ns = 1;
}
static void live_t01(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) { live1(n, m, k, off, len, ns, n * 4ull); }
static void snap_t01(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { (void)m; (void)k; *xs = (size_t)(n * 4ull); *ys = (size_t)(n * 4ull); }
static void roof_t01(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)m; (void)k; *f = 2.0 * (double)n; *b = 12.0 * (double)n; *p = 153.6;
}
static void fill_t01(cb_ctx *c, int rep) {
  float *x = c->x, *y = c->y;
  if (rep == 6) {
    int k;
    for (k = 0; k < 8; k++) {
      uint64_t idx = cb_rng_u64() % c->n;
      if (k & 1) x[idx] = (k & 2) ? 1048576.f : -1048576.f;
      else y[idx] = (k & 2) ? 1048576.f : -1048576.f;
    }
  } else if (rep == 7) {
    uint64_t e;
    for (e = 0; e < c->n; e++) { x[e] = 1.f; y[e] = -c->a; }
  } else {
    cb_fill_f32(x, c->n);
    cb_fill_f32(y, c->n);
  }
}
static void check_t01(cb_ctx *c) {
  float *x0 = c->x0, *y0 = c->y0, *o = c->o;
  uint64_t e;
  for (e = 0; e < c->n; e++) {
    float of;
    double r, err, bound, ratio;
    memcpy(&of, o + e, 4);
    if (!isfinite((double)of)) { fail(c, "fail_correct", "non-finite"); return; }
    r = (double)c->a * (double)x0[e] + (double)y0[e];
    err = fabs((double)of - r);
    bound = cb_saxpy_bound(c->a, x0[e], y0[e]);
    if (bound < 1e-30) bound = 1e-30;
    ratio = err / bound;
    if (ratio > c->max_ratio) c->max_ratio = ratio;
    if (err > bound + 1e-12) {
      snprintf(c->reason, c->reason_n, "correctness at %llu", (unsigned long long)e);
      c->fail = "fail_correct"; c->pass = 0; c->failed = 1;
      return;
    }
  }
}

static uint64_t need_t02(uint64_t n, uint64_t m, uint64_t k) { (void)m; (void)k; return n * 8ull + 4096ull; }
static void bufs_t02(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) {
  bufs_f32(n, m, k, x, y, o); *y = 4096; *o = 4096;
}
static void live_t02(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) { (void)n; (void)m; (void)k; live1(0, 0, 0, off, len, ns, 96); }
static void snap_t02(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { (void)m; (void)k; *xs = (size_t)(n * 4ull); *ys = 0; }
static void roof_t02(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)m; (void)k; *f = (double)n; *b = 4.0 * (double)n; *p = 153.6;
}
static void fill_t02(cb_ctx *c, int rep) {
  float *x = c->x;
  if (rep == 6) {
    int k;
    for (k = 0; k < 8; k++) {
      uint64_t idx = cb_rng_u64() % c->n;
      x[idx] = (k & 2) ? 1048576.f : -1048576.f;
    }
  } else if (rep == 7) {
    float mu = (float)((int)(cb_rng_u64() % 2001ull) - 1000);
    cb_fill_normal(x, c->n, mu, 1000.f);
  } else cb_fill_f32(x, c->n);
}
static void check_t02(cb_ctx *c) {
  float *x0 = c->x0, *o = c->o;
  double got = 0, ref = 0, abs_sum = 0, err, bound, ratio;
  unsigned si;
  uint64_t e;
  for (si = 0; si < (unsigned)c->spes; si++) {
    float p;
    memcpy(&p, (unsigned char *)o + si * 16, 4);
    if (!isfinite((double)p)) { fail(c, "fail_correct", "non-finite partial"); return; }
    got += (double)p;
  }
  for (e = 0; e < c->n; e++) { ref += x0[e]; abs_sum += fabs((double)x0[e]); }
  bound = (4096.0 + ceil(log2((double)c->n)) + 8.0) * (1.0 / 8388608.0) * abs_sum;
  if (bound < 1e-30) bound = 1e-30;
  err = fabs(got - ref);
  ratio = err / bound;
  if (ratio > c->max_ratio) c->max_ratio = ratio;
  if (err > bound) fail(c, "fail_correct", "sum correctness");
}

static uint64_t need_t03(uint64_t n, uint64_t m, uint64_t k) { (void)m; (void)k; return n * 32ull; }
static void bufs_t03(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) {
  (void)m; (void)k;
  *x = *y = (size_t)((n * 8ull + 15ull) & ~15ull);
  *o = 4096;
}
static void snap_t03(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { (void)m; (void)k; *xs = *ys = (size_t)(n * 8ull); }
static void roof_t03(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)m; (void)k; *f = 2.0 * (double)n; *b = 16.0 * (double)n; *p = 10.98;
}
static void fill_t03(cb_ctx *c, int rep) {
  double *x = c->x, *y = c->y;
  if (rep == 6) {
    int k;
    for (k = 0; k < 8; k++) {
      uint64_t idx = cb_rng_u64() % c->n;
      if (k & 1) x[idx] = (k & 2) ? 1048576.0 : -1048576.0;
      else y[idx] = (k & 2) ? 1048576.0 : -1048576.0;
    }
  } else if (rep == 7) {
    uint64_t e;
    for (e = 0; e < c->n; e++) {
      x[e] = (e & 1) ? -1048576.0 : 1048576.0;
      y[e] = (e & 1) ? 1048576.0 : -1048576.0;
    }
  } else { cb_fill_f64(x, c->n); cb_fill_f64(y, c->n); }
}
static void check_t03(cb_ctx *c) {
  double *x0 = c->x0, *y0 = c->y0, *o = c->o;
  double got = 0, ref = 0, abs_sum = 0, err, bound, ratio;
  unsigned si;
  uint64_t e;
  for (si = 0; si < (unsigned)c->spes; si++) {
    double p;
    memcpy(&p, (unsigned char *)o + si * 16, 8);
    if (!isfinite(p)) { fail(c, "fail_correct", "non-finite partial"); return; }
    got += p;
  }
  for (e = 0; e < c->n; e++) {
    double prod = x0[e] * y0[e];
    ref += prod;
    abs_sum += fabs(prod);
  }
  bound = (4096.0 + ceil(log2((double)c->n)) + 8.0) * (1.0 / 9007199254740992.0) * abs_sum;
  if (bound < 1e-30) bound = 1e-30;
  err = fabs(got - ref);
  ratio = err / bound;
  if (ratio > c->max_ratio) c->max_ratio = ratio;
  if (err > bound) fail(c, "fail_correct", "dot correctness");
}

static uint64_t need_gemm(uint64_t n, uint64_t m, uint64_t k, unsigned es) {
  return ((uint64_t)m * k + (uint64_t)k * n + (uint64_t)m * n) * es + 4096ull;
}
static uint64_t need_t04(uint64_t n, uint64_t m, uint64_t k) { return need_gemm(n, m, k, 8); }
static uint64_t need_t05(uint64_t n, uint64_t m, uint64_t k) { return need_gemm(n, m, k, 16); }
static void bufs_gemm(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o, unsigned es) {
  *x = (size_t)((m * k * es + 15ull) & ~15ull);
  *y = (size_t)((k * n * es + 15ull) & ~15ull);
  *o = (size_t)((m * n * es + 15ull) & ~15ull);
}
static void bufs_t04(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) { bufs_gemm(n, m, k, x, y, o, 4); }
static void bufs_t05(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) { bufs_gemm(n, m, k, x, y, o, 8); }
static void live_t04(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) { live1(n, m, k, off, len, ns, m * n * 4ull); }
static void live_t05(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) { live1(n, m, k, off, len, ns, m * n * 8ull); }
static uint64_t out_t04(uint64_t n, uint64_t m, uint64_t k) { (void)k; return m * n * 4ull; }
static uint64_t out_t05(uint64_t n, uint64_t m, uint64_t k) { (void)k; return m * n * 8ull; }
static void snap_t04(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { *xs = (size_t)(m * k * 4ull); *ys = (size_t)(k * n * 4ull); }
static void snap_t05(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { *xs = (size_t)(m * k * 8ull); *ys = (size_t)(k * n * 8ull); }
static void roof_t04(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  *f = 2.0 * (double)m * (double)n * (double)k;
  *b = 4.0 * ((double)m * (double)k + (double)k * (double)n + (double)m * (double)n);
  *p = 153.6;
}
static void roof_t05(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  roof_t04(n, m, k, f, b, p);
  *b *= 2.0;
  *p = 10.98;
}
static void fill_t04(cb_ctx *c, int rep) {
  float *x = c->x, *y = c->y;
  uint64_t e, ab = c->m * c->k, bb = c->k * c->n;
  if (rep == 6) {
    for (e = 0; e < 8; e++) {
      if (e & 1) x[cb_rng_u64() % ab] = (e & 2) ? 1024.f : -1024.f;
      else y[cb_rng_u64() % bb] = (e & 2) ? 1024.f : -1024.f;
    }
    return;
  }
  if (rep == 7) {
    for (e = 0; e < ab; e++) {
      uint64_t i = e / c->k, t = e % c->k;
      x[e] = (i == t ? 1.f : 0.f) + ((e & 1) ? 0.001f : -0.001f);
    }
  } else for (e = 0; e < ab; e++) x[e] = cb_rand_f32();
  for (e = 0; e < bb; e++) y[e] = cb_rand_f32();
}
static void fill_t05(cb_ctx *c, int rep) {
  double *x = c->x, *y = c->y;
  uint64_t e, ab = c->m * c->k, bb = c->k * c->n;
  if (rep == 6) {
    for (e = 0; e < 8; e++) {
      if (e & 1) x[cb_rng_u64() % ab] = (e & 2) ? 1024.0 : -1024.0;
      else y[cb_rng_u64() % bb] = (e & 2) ? 1024.0 : -1024.0;
    }
    return;
  }
  if (rep == 7) {
    for (e = 0; e < ab; e++) {
      uint64_t i = e / c->k, t = e % c->k;
      x[e] = (i == t ? 1.0 : 0.0) + ((e & 1) ? 0.001 : -0.001);
    }
  } else cb_fill_f64(x, ab);
  cb_fill_f64(y, bb);
}
static void check_t04(cb_ctx *c) {
  float *A = c->x0, *B = c->y0, *C = c->o;
  uint64_t i, j, t;
  double *bt = malloc(c->n * c->k * sizeof(double));
  if (!bt) { fail(c, "fail_env", "ref alloc"); return; }
  for (t = 0; t < c->k && !c->failed; t++)
    for (j = 0; j < c->n; j++) bt[j * c->k + t] = (double)B[t * c->n + j];
  for (i = 0; i < c->m && !c->failed; i++)
    for (j = 0; j < c->n && !c->failed; j++) {
      double ref = 0, abs_sum = 0, err, bound, ratio;
      float of;
      double *b = bt + j * c->k;
      for (t = 0; t < c->k; t++) {
        double prod = (double)A[i * c->k + t] * b[t];
        ref += prod; abs_sum += fabs(prod);
      }
      memcpy(&of, C + i * c->n + j, 4);
      if (!isfinite((double)of)) { fail(c, "fail_correct", "non-finite gemm"); break; }
      bound = (c->k + 8.0) * (1.0 / 8388608.0) * abs_sum;
      if (bound < 1e-30) bound = 1e-30;
      err = fabs((double)of - ref);
      ratio = err / bound;
      if (ratio > c->max_ratio) c->max_ratio = ratio;
      if (err > bound) {
        snprintf(c->reason, c->reason_n, "gemm at %llu,%llu", (unsigned long long)i, (unsigned long long)j);
        c->fail = "fail_correct"; c->pass = 0; c->failed = 1;
      }
    }
  free(bt);
}
static void check_t05(cb_ctx *c) {
  double *A = c->x0, *B = c->y0, *C = c->o;
  uint64_t i, j, t;
  double *bt = malloc(c->n * c->k * sizeof(double));
  if (!bt) { fail(c, "fail_env", "ref alloc"); return; }
  for (t = 0; t < c->k && !c->failed; t++)
    for (j = 0; j < c->n; j++) bt[j * c->k + t] = B[t * c->n + j];
  for (i = 0; i < c->m && !c->failed; i++)
    for (j = 0; j < c->n && !c->failed; j++) {
      double ref = 0, abs_sum = 0, err, bound, ratio, of = C[i * c->n + j];
      double *b = bt + j * c->k;
      for (t = 0; t < c->k; t++) {
        double prod = A[i * c->k + t] * b[t];
        ref += prod; abs_sum += fabs(prod);
      }
      if (!isfinite(of)) { fail(c, "fail_correct", "non-finite dgemm"); break; }
      bound = (c->k + 8.0) * (1.0 / 9007199254740992.0) * abs_sum;
      if (bound < 1e-30) bound = 1e-30;
      err = fabs(of - ref);
      ratio = err / bound;
      if (ratio > c->max_ratio) c->max_ratio = ratio;
      if (err > bound) {
        snprintf(c->reason, c->reason_n, "dgemm at %llu,%llu", (unsigned long long)i, (unsigned long long)j);
        c->fail = "fail_correct"; c->pass = 0; c->failed = 1;
      }
    }
  free(bt);
}

static uint64_t need_t06(uint64_t n, uint64_t m, uint64_t k) { (void)k; return m * n * 24ull + 4096ull; }
static void bufs_t06(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) {
  (void)k;
  *x = (size_t)((m * n * 8ull + 15ull) & ~15ull);
  *y = 4096;
  *o = *x;
}
static void live_t06(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) { live1(n, m, k, off, len, ns, m * n * 8ull); }
static uint64_t out_t06(uint64_t n, uint64_t m, uint64_t k) { (void)k; return m * n * 8ull; }
static void snap_t06(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { (void)k; *xs = (size_t)(m * n * 8ull); *ys = 0; }
static void roof_t06(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)k;
  *f = 5.0 * (double)n * log2((double)n) * (double)m;
  *b = 16.0 * (double)m * (double)n;
  *p = 153.6;
}
static void dim_t06(int si, uint64_t *n, uint64_t *m, uint64_t *k) {
  *n = si == 0 ? 1024ull : 4096ull;
  *m = si == 0 ? 1024ull : 256ull;
  *k = *n;
}
static void fill_t06(cb_ctx *c, int rep) {
  float *x = c->x;
  uint64_t e, count = c->m * c->n * 2ull;
  if (rep == 7) {
    uint64_t b;
    for (b = 0; b < c->m; b++) {
      uint64_t f = 1 + (b * 3) % c->n, i;
      for (i = 0; i < c->n; i++) {
        double th = 6.283185307179586 * (double)f * (double)i / (double)c->n;
        x[(b * c->n + i) * 2] = (float)cos(th);
        x[(b * c->n + i) * 2 + 1] = (float)sin(th);
      }
    }
  } else if (rep == 6) {
    for (e = 0; e < 8; e++) x[cb_rng_u64() % count] = (e & 1) ? 1048576.f : -1048576.f;
  } else cb_fill_f32(x, count);
}
static void check_t06(cb_ctx *c) {
  double ratio = 0;
  int ok = cb_fft_l2_ok(c->x0, c->o, c->n, c->m, &ratio);
  if (ok < 0) fail(c, "fail_env", "ref alloc");
  else if (!ok) fail(c, "fail_correct", "fft l2");
  if (ratio > c->max_ratio) c->max_ratio = ratio;
}

static uint64_t t07_bytes(uint64_t n, uint64_t m) {
  uint64_t oh = m >= 2 ? m - 2 : 0, ow = n >= 2 ? n - 2 : 0;
  return oh * ((ow + 3ull) & ~3ull) * 4ull;
}
static uint64_t need_t07(uint64_t n, uint64_t m, uint64_t k) { (void)k; return m * n * 12ull + 4096ull; }
static void bufs_t07(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) {
  (void)k;
  *x = (size_t)((m * n * 4ull + 15ull) & ~15ull);
  *y = 4096;
  *o = (size_t)(t07_bytes(n, m) + 15ull) & ~15ull;
  if (*o < 16) *o = 16;
}
static void live_t07(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) { (void)k; live1(n, m, 0, off, len, ns, t07_bytes(n, m)); }
static uint64_t out_t07(uint64_t n, uint64_t m, uint64_t k) { (void)k; return t07_bytes(n, m); }
static void snap_t07(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { (void)k; *xs = (size_t)(m * n * 4ull); *ys = 36; }
static void roof_t07(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  double oh = m >= 2 ? (double)m - 2.0 : 0.0;
  double ow = n >= 2 ? (double)n - 2.0 : 0.0;
  (void)k;
  *f = 18.0 * oh * ow;
  *b = 4.0 * ((double)m * (double)n + 9.0 + oh * ow);
  *p = 153.6;
}
static void dim_t07(int si, uint64_t *n, uint64_t *m, uint64_t *k) { (void)si; *n = *m = *k = 2048ull; }
static void fill_t07(cb_ctx *c, int rep) {
  float *x = c->x, *y = c->y;
  uint64_t e, i, j;
  if (rep == 6) {
    for (e = 0; e < 8; e++) x[cb_rng_u64() % (c->m * c->n)] = (e & 1) ? 1048576.f : -1048576.f;
  } else if (rep == 7) {
    for (i = 0; i < c->m; i++)
      for (j = 0; j < c->n; j++) x[i * c->n + j] = ((i + j) & 1) ? 1.f : -1.f;
    for (e = 0; e < 9; e++) y[e] = 1.f;
  } else {
    cb_fill_f32(x, c->m * c->n);
    for (e = 0; e < 9; e++) y[e] = cb_rand_f32();
  }
}
static void check_t07(cb_ctx *c) {
  double ratio = 0;
  int ok = cb_conv_ok(c->x0, c->y0, c->o, c->m, c->n, &ratio);
  if (!ok) fail(c, "fail_correct", "conv");
  if (ratio > c->max_ratio) c->max_ratio = ratio;
}

static uint64_t need_t08(uint64_t n, uint64_t m, uint64_t k) { (void)m; (void)k; return n * 16ull + 65536ull; }
static void bufs_t08(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) {
  (void)m; (void)k;
  *x = (size_t)(((n + 63ull) * 4ull + 31ull) & ~15ull);
  *y = 4096;
  *o = (size_t)((n * 4ull + 31ull) & ~15ull);
}
static void snap_t08(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { (void)m; (void)k; *xs = (size_t)((n + 63ull) * 4ull); *ys = 256; }
static void roof_t08(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)m; (void)k;
  *f = 128.0 * (double)n;
  *b = 4.0 * ((double)n + 63.0 + 64.0 + (double)n);
  *p = 153.6;
}
static void fill_t08(cb_ctx *c, int rep) {
  float *x = c->x, *y = c->y;
  uint64_t e;
  if (rep == 6) {
    for (e = 0; e < 8; e++) x[cb_rng_u64() % (c->n + 63)] = (e & 1) ? 1048576.f : -1048576.f;
  } else if (rep == 7) {
    for (e = 0; e < c->n + 63; e++) x[e] = (e % 64ull) == 0 ? 1.f : 0.f;
    for (e = 0; e < 64; e++) y[e] = (e == 0) ? 1.f : 0.25f;
  } else {
    cb_fill_f32(x, c->n + 63);
    for (e = 0; e < 64; e++) y[e] = cb_rand_f32();
  }
}
static void check_t08(cb_ctx *c) {
  double ratio = 0;
  int ok = cb_fir_ok(c->x0, c->y0, c->o, c->n, &ratio);
  if (!ok) fail(c, "fail_correct", "fir");
  if (ratio > c->max_ratio) c->max_ratio = ratio;
}

#define EX(ID) \
static uint64_t need_e##ID(uint64_t n, uint64_t m, uint64_t k) { \
  size_t x, y, o; uint64_t need; \
  cb_extra_layout(ID, n, m, k, &x, &y, &o, &need); return need; } \
static void bufs_e##ID(uint64_t n, uint64_t m, uint64_t k, size_t *x, size_t *y, size_t *o) { \
  uint64_t need; cb_extra_layout(ID, n, m, k, x, y, o, &need); (void)need; } \
static void live_e##ID(uint64_t n, uint64_t m, uint64_t k, size_t off[2], size_t len[2], int *ns) { \
  *ns = cb_extra_live(ID, n, m, k, off, len); } \
static void snap_e##ID(uint64_t n, uint64_t m, uint64_t k, size_t *xs, size_t *ys) { \
  *xs = cb_extra_xsnap(ID, n, m, k); *ys = cb_extra_ysnap(ID, n, m, k); }
EX(9) EX(10) EX(11) EX(12) EX(13) EX(14) EX(15)
static uint64_t out_n4(uint64_t n, uint64_t m, uint64_t k) { (void)m; (void)k; return n * 4ull; }
static uint64_t out_t11(uint64_t n, uint64_t m, uint64_t k) { (void)n; (void)m; (void)k; return 6ull * 256ull * 4ull; }
static uint64_t out_t12(uint64_t n, uint64_t m, uint64_t k) { (void)k; return m * n * 4ull; }
static uint64_t out_t13(uint64_t n, uint64_t m, uint64_t k) { (void)m; (void)k; return n * 16ull; }
static void roof_t09(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)m; (void)k; *f = (double)n; *b = 8.0 * (double)n; *p = 153.6;
}
static void roof_t10(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)m; (void)k; *f = (double)n * log2((double)n); *b = 0; *p = 153.6;
}
static void roof_t11(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)m; (void)k; *f = (double)n; *b = (double)n; *p = 153.6;
}
static void roof_t12(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)k; *f = (double)m * (double)n; *b = 8.0 * (double)m * (double)n; *p = 153.6;
}
static void roof_t13(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)m; (void)k; *f = 20.0 * (double)n * (double)n; *b = 32.0 * (double)n; *p = 153.6;
}
static void roof_t14(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)k; *f = 2.0 * (double)n * (double)m; *b = 12.0 * (double)n * (double)m; *p = 153.6;
}
static void roof_t15(uint64_t n, uint64_t m, uint64_t k, double *f, double *b, double *p) {
  (void)n; (void)m; (void)k; *f = 0; *b = 0; *p = 153.6;
}
static void dim_t14(int si, uint64_t *n, uint64_t *m, uint64_t *k) { (void)si; *m = 8; *k = *n; }
static void fill_extra(cb_ctx *c, int rep) {
  cb_extra_fill(c->task, rep, c->x, c->y, c->o, c->n, c->m, c->k, &c->r, &c->sig, c->turn);
}
static void check_extra(cb_ctx *c) {
  double ratio = 0;
  int ok = cb_extra_check(c->task, c->x0, c->y0, c->o, c->n, c->m, c->k, c->spes, c->r, c->sig, &ratio);
  if (ok < 0) fail(c, "fail_env", "ref alloc");
  else if (!ok) fail(c, "fail_correct", "extra");
  if (ratio > c->max_ratio) c->max_ratio = ratio;
}

static const cb_rec RECS[] = {
  { 1, 1, 1, need_t01, bufs_f32, live_t01, 0, 0, live_n4b, 0, snap_t01, roof_t01, 0, fill_t01, check_t01 },
  { 2, 0, 0, need_t02, bufs_t02, live_t02, poison_t02, poison_left_t02, out_96, 0, snap_t02, roof_t02, 0, fill_t02, check_t02 },
  { 3, 1, 0, need_t03, bufs_t03, live_t02, poison_t03, poison_left_t03, out_96, 0, snap_t03, roof_t03, 0, fill_t03, check_t03 },
  { 4, 1, 0, need_t04, bufs_t04, live_t04, 0, 0, out_t04, 0, snap_t04, roof_t04, 0, fill_t04, check_t04 },
  { 5, 1, 0, need_t05, bufs_t05, live_t05, 0, 0, out_t05, 0, snap_t05, roof_t05, 0, fill_t05, check_t05 },
  { 6, 1, 0, need_t06, bufs_t06, live_t06, 0, 0, out_t06, 0, snap_t06, roof_t06, dim_t06, fill_t06, check_t06 },
  { 7, 1, 0, need_t07, bufs_t07, live_t07, poison_t07, poison_left_t07, out_t07, 0, snap_t07, roof_t07, dim_t07, fill_t07, check_t07 },
  { 8, 1, 0, need_t08, bufs_t08, live_t01, 0, 0, live_n4b, 0, snap_t08, roof_t08, 0, fill_t08, check_t08 },
  { 9, 1, 0, need_e9, bufs_e9, live_e9, 0, 0, out_n4, 0, snap_e9, roof_t09, 0, fill_extra, check_extra },
  { 10, 1, 0, need_e10, bufs_e10, live_e10, 0, 0, out_n4, 0, snap_e10, roof_t10, 0, fill_extra, check_extra },
  { 11, 1, 0, need_e11, bufs_e11, live_e11, poison_t11, poison_left_t11, out_t11, 0, snap_e11, roof_t11, 0, fill_extra, check_extra },
  { 12, 1, 0, need_e12, bufs_e12, live_e12, 0, 0, out_t12, 0, snap_e12, roof_t12, 0, fill_extra, check_extra },
  { 13, 1, 0, need_e13, bufs_e13, live_e13, 0, 0, out_t13, 0, snap_e13, roof_t13, 0, fill_extra, check_extra },
  { 14, 1, 0, need_e14, bufs_e14, live_e14, 0, 0, out_n4, 0, snap_e14, roof_t14, dim_t14, fill_extra, check_extra },
  { 15, 1, 0, need_e15, bufs_e15, live_e15, 0, 0, out_n4, out_n4, snap_e15, roof_t15, 0, fill_extra, check_extra },
};
const cb_rec *cb_rec_get(int task_id) {
  int i;
  for (i = 0; i < 15; i++) if (RECS[i].id == task_id) return &RECS[i];
  return 0;
}
