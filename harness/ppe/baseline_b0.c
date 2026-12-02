#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
static void b0_one(float *a, unsigned n) {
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
void cb_b0_fft(const float *in, float *out, uint64_t N, uint64_t B) {
  uint64_t b;
  for (b = 0; b < B; b++) {
    float *dst = out + b * N * 2;
    memcpy(dst, in + b * N * 2, N * 8);
    b0_one(dst, (unsigned)N);
  }
}
void cb_b0_fir(const float *x, const float *h, float *y, uint64_t n) {
  uint64_t i, t;
  for (i = 0; i < n; i++) {
    float s = 0.f;
    for (t = 0; t < 64; t++) s += h[t] * x[i + t];
    y[i] = s;
  }
}
void cb_b0_conv(const float *img, const float *w, float *o, uint64_t H, uint64_t W) {
  uint64_t i, j, di, dj, ow = W - 2, stride = (ow + 3ull) & ~3ull;
  for (i = 0; i + 2 < H; i++)
    for (j = 0; j + 2 < W; j++) {
      float s = 0.f;
      for (di = 0; di < 3; di++)
        for (dj = 0; dj < 3; dj++)
          s += w[di * 3 + dj] * img[(i + di) * W + j + dj];
      o[i * stride + j] = s;
    }
}
void cb_b0_saxpy(float a, const float *x, const float *y, float *o, uint64_t n) {
  uint64_t i;
  for (i = 0; i < n; i++)
    o[i] = a * x[i] + y[i];
}
void cb_b0_gemm(const float *A, const float *B, float *C, uint64_t m, uint64_t n, uint64_t k) {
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
      float s = 0.f;
      const float *a = A + i * k, *b = bt + j * k;
      for (t = 0; t < k; t++) s += a[t] * b[t];
      C[i * n + j] = s;
    }
}
void cb_b0_dgemm(const double *A, const double *B, double *C, uint64_t m, uint64_t n, uint64_t k) {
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
      double s = 0.0;
      const double *a = A + i * k, *b = bt + j * k;
      for (t = 0; t < k; t++) s += a[t] * b[t];
      C[i * n + j] = s;
    }
}
void cb_b0_dot(const double *x, const double *y, double *out, uint64_t n) {
  double s = 0.0;
  uint64_t i;
  for (i = 0; i < n; i++) s += x[i] * y[i];
  *out = s;
}
void cb_b0_sum(const float *x, double *out, uint64_t n) {
  double s = 0.0;
  uint64_t i;
  for (i = 0; i < n; i++) s += x[i];
  *out = s;
}
