#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static void fft_dit(double *re, double *im, unsigned n) {
  unsigned i, j, len;
  j = 0;
  for (i = 1; i < n; i++) {
    unsigned bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      double tr = re[i], ti = im[i];
      re[i] = re[j]; im[i] = im[j]; re[j] = tr; im[j] = ti;
    }
  }
  for (len = 2; len <= n; len <<= 1) {
    unsigned half = len >> 1;
    double ang = -6.283185307179586 / (double)len;
    double wr0 = cos(ang), wi0 = sin(ang);
    for (i = 0; i < n; i += len) {
      double wr = 1.0, wi = 0.0;
      unsigned k;
      for (k = 0; k < half; k++) {
        double ur = re[i + k], ui = im[i + k];
        double vr = re[i + k + half] * wr - im[i + k + half] * wi;
        double vi = re[i + k + half] * wi + im[i + k + half] * wr;
        re[i + k] = ur + vr; im[i + k] = ui + vi;
        re[i + k + half] = ur - vr; im[i + k + half] = ui - vi;
        double nwr = wr * wr0 - wi * wi0;
        wi = wr * wi0 + wi * wr0; wr = nwr;
      }
    }
  }
}
int cb_fft_l2_ok(const float *x, const float *o, uint64_t N, uint64_t B, double *ratio) {
  double *re = malloc(N * sizeof(double)), *im = malloc(N * sizeof(double));
  uint64_t b;
  double worst = 0.0;
  if (!re || !im) { free(re); free(im); return -1; }
  for (b = 0; b < B; b++) {
    uint64_t i;
    double l2x = 0.0, l2e = 0.0, bound;
    const float *in = x + b * N * 2, *out = o + b * N * 2;
    for (i = 0; i < N; i++) {
      re[i] = (double)in[2 * i]; im[i] = (double)in[2 * i + 1];
      l2x += re[i] * re[i] + im[i] * im[i];
    }
    fft_dit(re, im, (unsigned)N);
    for (i = 0; i < N; i++) {
      double or_ = (double)out[2 * i], oi_ = (double)out[2 * i + 1];
      double er, ei;
      if (!isfinite(or_) || !isfinite(oi_)) { *ratio = 1e9; free(re); free(im); return 0; }
      er = or_ - re[i]; ei = oi_ - im[i];
      l2e += er * er + ei * ei;
    }
    bound = 5.0 * log2((double)N) * (1.0 / 8388608.0) * sqrt(l2x) * sqrt((double)N);
    if (bound < 1e-30) bound = 1e-30;
    l2e = sqrt(l2e);
    if (l2e / bound > worst) worst = l2e / bound;
    if (l2e > bound) { *ratio = worst; free(re); free(im); return 0; }
  }
  *ratio = worst;
  free(re); free(im);
  return 1;
}
int cb_fir_ok(const float *x, const float *h, const float *y, uint64_t n, double *ratio) {
  uint64_t i, t;
  double worst = 0.0;
  for (i = 0; i < n; i++) {
    double ref = 0.0, abs_sum = 0.0, err, bound;
    if (!isfinite((double)y[i])) { *ratio = 1e9; return 0; }
    for (t = 0; t < 64; t++) {
      double prod = (double)h[t] * (double)x[i + t];
      ref += prod; abs_sum += fabs(prod);
    }
    bound = 72.0 * (1.0 / 8388608.0) * abs_sum;
    if (bound < 1e-30) bound = 1e-30;
    err = fabs((double)y[i] - ref);
    if (err / bound > worst) worst = err / bound;
    if (err > bound) { *ratio = worst; return 0; }
  }
  *ratio = worst;
  return 1;
}
int cb_conv_ok(const float *img, const float *w, const float *o, uint64_t H, uint64_t W, double *ratio) {
  uint64_t i, j, di, dj, ow = W - 2, stride = (ow + 3ull) & ~3ull;
  double worst = 0.0;
  for (i = 0; i + 2 < H; i++)
    for (j = 0; j + 2 < W; j++) {
      double ref = 0.0, abs_sum = 0.0, err, bound;
      float of = o[i * stride + j];
      for (di = 0; di < 3; di++)
        for (dj = 0; dj < 3; dj++) {
          double prod = (double)w[di * 3 + dj] * (double)img[(i + di) * W + j + dj];
          ref += prod; abs_sum += fabs(prod);
        }
      if (!isfinite((double)of)) { *ratio = 1e9; return 0; }
      bound = 13.0 * (1.0 / 8388608.0) * abs_sum;
      if (bound < 1e-30) bound = 1e-30;
      err = fabs((double)of - ref);
      if (err / bound > worst) worst = err / bound;
      if (err > bound) { *ratio = worst; return 0; }
    }
  *ratio = worst;
  return 1;
}
void cb_ref_saxpy(float a, const float *x, const float *y, double *ref, uint64_t n) {
  uint64_t i;
  for (i = 0; i < n; i++)
    ref[i] = (double)a * (double)x[i] + (double)y[i];
}
double cb_saxpy_bound(float a, float x, float y) {
  const double u = 1.0 / 8388608.0; /* 2^-23 */
  return 2.0 * u * (fabs((double)a * (double)x) + fabs((double)y));
}
