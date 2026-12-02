#define _GNU_SOURCE
#include <altivec.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
typedef struct { float a; const float *x; const float *y; float *o; uint64_t begin, end; } b1job;
static void b1_work(b1job *j) {
  uint64_t i = j->begin;
  vector float va = vec_splats(j->a);
  while (i < j->end && ((uintptr_t)(j->x + i) & 15u)) {
    j->o[i] = j->a * j->x[i] + j->y[i];
    i++;
  }
  for (; i + 4 <= j->end; i += 4) {
    vector float vx = vec_ld(0, j->x + i);
    vector float vy = vec_ld(0, j->y + i);
    vec_st(vec_madd(va, vx, vy), 0, j->o + i);
  }
  for (; i < j->end; i++)
    j->o[i] = j->a * j->x[i] + j->y[i];
}
static b1job jobs[2];
static pthread_t th[2];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int epoch, arrived, stop, started;
static void *worker(void *arg) {
  int id = (int)(intptr_t)arg;
  int seen = 0;
  cpu_set_t set;
  CPU_ZERO(&set);
  CPU_SET(id & 1, &set);
  pthread_setaffinity_np(pthread_self(), sizeof set, &set);
  for (;;) {
    pthread_mutex_lock(&mu);
    while (epoch == seen && !stop) pthread_cond_wait(&cv, &mu);
    if (stop) { pthread_mutex_unlock(&mu); return 0; }
    seen = epoch;
    pthread_mutex_unlock(&mu);
    b1_work(&jobs[id]);
    pthread_mutex_lock(&mu);
    arrived++;
    if (arrived == 2) pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
  }
}
void cb_b1_gemm(const float *A, const float *B, float *C, uint64_t m, uint64_t n, uint64_t k) {
  static float *bt;
  static size_t bt_cap;
  size_t need = (size_t)(n * k);
  uint64_t i, j, t;
  if (need > bt_cap) {
    float *nb = realloc(bt, need * sizeof(float));
    if (!nb) abort();
    bt = nb;
    bt_cap = need;
  }
  for (t = 0; t < k; t++)
    for (j = 0; j < n; j++) bt[j * k + t] = B[t * n + j];
  for (i = 0; i < m; i++)
    for (j = 0; j < n; j++) {
      float s0 = 0.f, s1 = 0.f, s2 = 0.f, s3 = 0.f;
      const float *a = A + i * k, *b = bt + j * k;
      for (t = 0; t + 4 <= k; t += 4) {
        s0 += a[t] * b[t];
        s1 += a[t + 1] * b[t + 1];
        s2 += a[t + 2] * b[t + 2];
        s3 += a[t + 3] * b[t + 3];
      }
      for (; t < k; t++) s0 += a[t] * b[t];
      C[i * n + j] = s0 + s1 + s2 + s3;
    }
}
void cb_b1_dgemm(const double *A, const double *B, double *C, uint64_t m, uint64_t n, uint64_t k) {
  static double *bt;
  static size_t bt_cap;
  size_t need = (size_t)(n * k);
  uint64_t i, j, t;
  if (need > bt_cap) {
    double *nb = realloc(bt, need * sizeof(double));
    if (!nb) abort();
    bt = nb;
    bt_cap = need;
  }
  for (t = 0; t < k; t++)
    for (j = 0; j < n; j++) bt[j * k + t] = B[t * n + j];
  for (i = 0; i < m; i++)
    for (j = 0; j < n; j++) {
      double s0 = 0.0, s1 = 0.0, s2 = 0.0, s3 = 0.0;
      const double *a = A + i * k, *b = bt + j * k;
      for (t = 0; t + 4 <= k; t += 4) {
        s0 += a[t] * b[t];
        s1 += a[t + 1] * b[t + 1];
        s2 += a[t + 2] * b[t + 2];
        s3 += a[t + 3] * b[t + 3];
      }
      for (; t < k; t++) s0 += a[t] * b[t];
      C[i * n + j] = s0 + s1 + s2 + s3;
    }
}
static void b1_one(float *a, unsigned n) {
  unsigned i, j = 0, len;
  for (i = 1; i < n; i++) {
    unsigned bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      float tr = a[2 * i], ti = a[2 * i + 1];
      a[2 * i] = a[2 * j]; a[2 * i + 1] = a[2 * j + 1];
      a[2 * j] = tr; a[2 * j + 1] = ti;
    }
  }
  for (len = 2; len <= n; len <<= 1) {
    unsigned half = len >> 1;
    float ang = -6.283185307179586f / (float)len;
    float wr0 = cosf(ang), wi0 = sinf(ang);
    for (i = 0; i < n; i += len) {
      float wr = 1.f, wi = 0.f;
      unsigned k;
      for (k = 0; k < half; k++) {
        float ur = a[2 * (i + k)], ui = a[2 * (i + k) + 1];
        float vr = a[2 * (i + k + half)] * wr - a[2 * (i + k + half) + 1] * wi;
        float vi = a[2 * (i + k + half)] * wi + a[2 * (i + k + half) + 1] * wr;
        a[2 * (i + k)] = ur + vr; a[2 * (i + k) + 1] = ui + vi;
        a[2 * (i + k + half)] = ur - vr; a[2 * (i + k + half) + 1] = ui - vi;
        float nwr = wr * wr0 - wi * wi0;
        wi = wr * wi0 + wi * wr0; wr = nwr;
      }
    }
  }
}
typedef struct { const float *in; float *out; uint64_t N, begin, end; } b1fftjob;
static void *b1_fft_worker(void *arg) {
  b1fftjob *j = arg;
  uint64_t b;
  for (b = j->begin; b < j->end; b++) {
    memcpy(j->out + b * j->N * 2, j->in + b * j->N * 2, j->N * 8);
    b1_one(j->out + b * j->N * 2, (unsigned)j->N);
  }
  return 0;
}
void cb_b1_fft(const float *in, float *out, uint64_t N, uint64_t B) {
  b1fftjob j0 = {in, out, N, 0, B / 2}, j1 = {in, out, N, B / 2, B};
  pthread_t t;
  if (pthread_create(&t, 0, b1_fft_worker, &j1) != 0) {
    j0.end = B; b1_fft_worker(&j0); return;
  }
  b1_fft_worker(&j0);
  pthread_join(t, 0);
}
void cb_b1_fir(const float *x, const float *h, float *y, uint64_t n) {
  uint64_t i = 0, t;
  for (; i + 4 <= n; i += 4) {
    float a0 = 0, a1 = 0, a2 = 0, a3 = 0;
    for (t = 0; t < 64; t++) {
      float ht = h[t];
      a0 += ht * x[i + t];
      a1 += ht * x[i + 1 + t];
      a2 += ht * x[i + 2 + t];
      a3 += ht * x[i + 3 + t];
    }
    y[i] = a0; y[i + 1] = a1; y[i + 2] = a2; y[i + 3] = a3;
  }
  for (; i < n; i++) {
    float s = 0.f;
    for (t = 0; t < 64; t++) s += h[t] * x[i + t];
    y[i] = s;
  }
}
void cb_b1_conv(const float *img, const float *w, float *o, uint64_t H, uint64_t W) {
  uint64_t i, j, ow = W - 2, stride = (ow + 3ull) & ~3ull;
  for (i = 0; i + 2 < H; i++)
    for (j = 0; j + 2 < W; j++) {
      const float *r0 = img + i * W + j, *r1 = r0 + W, *r2 = r1 + W;
      o[i * stride + j] =
        w[0] * r0[0] + w[1] * r0[1] + w[2] * r0[2] +
        w[3] * r1[0] + w[4] * r1[1] + w[5] * r1[2] +
        w[6] * r2[0] + w[7] * r2[1] + w[8] * r2[2];
    }
}
void cb_b1_dot(const double *x, const double *y, double *out, uint64_t n) {
  double s0 = 0.0, s1 = 0.0, s2 = 0.0, s3 = 0.0;
  uint64_t i = 0;
  for (; i + 4 <= n; i += 4) {
    s0 += x[i] * y[i];
    s1 += x[i + 1] * y[i + 1];
    s2 += x[i + 2] * y[i + 2];
    s3 += x[i + 3] * y[i + 3];
  }
  for (; i < n; i++) s0 += x[i] * y[i];
  *out = s0 + s1 + s2 + s3;
}
void cb_b1_sum(const float *x, double *out, uint64_t n) {
  uint64_t i = 0, mid = n / 2;
  double s0 = 0.0, s1 = 0.0;
  union { vector float v; float f[4]; } acc;
  acc.v = (vector float){0, 0, 0, 0};
  (void)mid;
  for (; i + 4 <= n; i += 4)
    acc.v = vec_add(acc.v, vec_ld(0, x + i));
  s0 = (double)acc.f[0] + acc.f[1] + acc.f[2] + acc.f[3];
  for (; i < n; i++) s1 += x[i];
  *out = s0 + s1;
}
void cb_b1_saxpy(float a, const float *x, const float *y, float *o, uint64_t n) {
  uint64_t mid = n / 2;
  if (!started) {
    pthread_create(&th[0], 0, worker, (void *)0);
    pthread_create(&th[1], 0, worker, (void *)1);
    started = 1;
  }
  jobs[0] = (b1job){a, x, y, o, 0, mid};
  jobs[1] = (b1job){a, x, y, o, mid, n};
  pthread_mutex_lock(&mu);
  arrived = 0;
  epoch++;
  pthread_cond_broadcast(&cv);
  while (arrived < 2) pthread_cond_wait(&cv, &mu);
  pthread_mutex_unlock(&mu);
}
