#include "cb_rng.h"
#include <math.h>
#include <stdint.h>
#include <string.h>
static float bits_to_f(uint32_t u) {
  float f;
  memcpy(&f, &u, 4);
  return f;
}
float cb_rand_f32(void) {
  uint64_t r = cb_rng_u64();
  uint32_t exp, mant, sign, bits;
  if ((r & 0xffu) == 0) return 0.f;
  exp = 107u + (uint32_t)(r % 40u); /* 2^-20 .. just under 2^20 */
  mant = (uint32_t)(cb_rng_u64() & 0x7fffffu);
  sign = (uint32_t)(cb_rng_u64() & 1u);
  bits = (sign << 31) | (exp << 23) | mant;
  return bits_to_f(bits);
}
void cb_fill_f64(double *p, uint64_t n) {
  uint64_t i;
  for (i = 0; i < n; i++) p[i] = (double)cb_rand_f32();
}
void cb_fill_f32(float *p, uint64_t n) {
  uint64_t i;
  for (i = 0; i < n; i++) p[i] = cb_rand_f32();
}
void cb_fill_normal(float *p, uint64_t n, float mu, float sigma) {
  uint64_t i;
  for (i = 0; i + 1 < n; i += 2) {
    double u1 = ((double)(cb_rng_u64() >> 11) + 1.0) / 9007199254740992.0;
    double u2 = ((double)(cb_rng_u64() >> 11) + 0.5) / 9007199254740992.0;
    double r = sqrt(-2.0 * log(u1));
    double ang = 6.283185307179586 * u2;
    p[i] = mu + sigma * (float)(r * cos(ang));
    p[i + 1] = mu + sigma * (float)(r * sin(ang));
  }
  if (n & 1ull) p[n - 1] = mu;
}
