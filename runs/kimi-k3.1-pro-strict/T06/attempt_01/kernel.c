#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <math.h>
#include <stdint.h>

typedef vector float v4sf;
typedef vector unsigned int v4su;
typedef vector unsigned char v16uc;

/* One vector holds the same complex sample from two independent transforms. */
static v4sf fft_data[8192] __attribute__((aligned(128)));
/* First quadrant, stored as (real, imag, real, imag). */
static v4sf fft_tw[2048] __attribute__((aligned(128)));
/* Two 4096-byte DMA staging areas (512 complex samples per transform). */
static v4sf dma_stage[2][256] __attribute__((aligned(128)));

static const v4su SWAP_C = {
  0x04050607u, 0x00010203u, 0x0c0d0e0fu, 0x08090a0bu
};
static const v4su PAIR_LO = {
  0x00010203u, 0x04050607u, 0x10111213u, 0x14151617u
};
static const v4su PAIR_HI = {
  0x08090a0bu, 0x0c0d0e0fu, 0x18191a1bu, 0x1c1d1e1fu
};
static const v4su NEG_REAL = {
  0x80000000u, 0u, 0x80000000u, 0u
};
static const v4su NEG_IMAG = {
  0u, 0x80000000u, 0u, 0x80000000u
};
static const v4su NEG_BOTH = {
  0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u
};

static inline __attribute__((always_inline)) v4sf
shuf_c(v4sf a, v4sf b, v4su mask)
{
  return spu_shuffle(a, b, (v16uc)mask);
}

static inline __attribute__((always_inline)) v4sf
xor_sign(v4sf a, v4su sign)
{
  return (v4sf)spu_xor((v4su)a, sign);
}

/* Multiply two complex values (in two lanes) by the same complex w. */
static inline __attribute__((always_inline)) v4sf
complex_mul(v4sf v, v4sf w)
{
  v4sf vs = shuf_c(v, v, SWAP_C);
  v4sf ws = xor_sign(shuf_c(w, w, SWAP_C), NEG_REAL);
  return spu_madd(vs, ws, spu_mul(v, w));
}

/* w[k] = exp(-2*pi*i*k/N), for 0 <= k < 3*N/4. */
static inline __attribute__((always_inline)) v4sf
get_twiddle(unsigned int k, unsigned int quarter)
{
  if (k < quarter)
    return fft_tw[k];
  if (k < 2u * quarter) {
    /* Multiplication by -i. */
    return xor_sign(shuf_c(fft_tw[k - quarter],
                           fft_tw[k - quarter], SWAP_C), NEG_IMAG);
  }
  return xor_sign(fft_tw[k - 2u * quarter], NEG_BOTH);
}

static inline __attribute__((always_inline)) v4sf
rotate_minus_i(v4sf a)
{
  return xor_sign(shuf_c(a, a, SWAP_C), NEG_IMAG);
}

static inline __attribute__((always_inline)) void
radix4_body(unsigned int p, unsigned int h,
            v4sf a, v4sf b, v4sf c, v4sf d)
{
  v4sf u0 = spu_add(a, c);
  v4sf u1 = spu_sub(a, c);
  v4sf u2 = spu_add(b, d);
  v4sf u3 = rotate_minus_i(spu_sub(b, d));

  fft_data[p]         = spu_add(u0, u2);
  fft_data[p + 2u*h]  = spu_sub(u0, u2);
  fft_data[p + h]     = spu_add(u1, u3);
  fft_data[p + 3u*h]  = spu_sub(u1, u3);
}

static void fft_pair(unsigned int n, unsigned int logn)
{
  unsigned int i, j, bit, len, h, step, base, quarter;

  /* Binary digit reversal also gives the required mixed radix 2/4 order. */
  j = 0;
  for (i = 1; i + 1u < n; ++i) {
    bit = n >> 1;
    while (j & bit) {
      j ^= bit;
      bit >>= 1;
    }
    j ^= bit;
    if (i < j) {
      v4sf t = fft_data[i];
      fft_data[i] = fft_data[j];
      fft_data[j] = t;
    }
  }

  if (logn & 1u) {
    for (i = 0; i < n; i += 2u) {
      v4sf a = fft_data[i];
      v4sf b = fft_data[i + 1u];
      fft_data[i] = spu_add(a, b);
      fft_data[i + 1u] = spu_sub(a, b);
    }
    len = 8;
  } else {
    len = 4;
  }

  quarter = n >> 2;
  for (; len <= n; len <<= 2) {
    h = len >> 2;
    step = n / len;
    for (base = 0; base < n; base += len) {
      v4sf a, b, c, d;

      /* All three twiddles are one at j == 0. */
      a = fft_data[base];
      b = fft_data[base + h];
      c = fft_data[base + 2u*h];
      d = fft_data[base + 3u*h];
      radix4_body(base, h, a, b, c, d);

      for (j = 1; j < h; ++j) {
        unsigned int p = base + j;
        unsigned int e = j * step;
        a = fft_data[p];
        b = complex_mul(fft_data[p + h], fft_tw[e]);
        c = complex_mul(fft_data[p + 2u*h],
                        get_twiddle(2u*e, quarter));
        d = complex_mul(fft_data[p + 3u*h],
                        get_twiddle(3u*e, quarter));
        radix4_body(p, h, a, b, c, d);
      }
    }
  }
}

int cb_kernel(const cb_ctrl_t *c)
{
  unsigned int n = (unsigned int)c->n;
  unsigned int logn = 0;
  unsigned int quarter = n >> 2;
  unsigned int k;
  uint64_t base_batches, rem, first, count, b;
  float phase;

  while ((1u << logn) < n)
    ++logn;

  /* Only the first quadrant needs libm calls; derive the rest by symmetry. */
  phase = -6.2831853071795864769f / (float)n;
  for (k = 0; k < quarter; ++k) {
    float angle = phase * (float)k;
    float wr = cosf(angle);
    float wi = sinf(angle);
    fft_tw[k] = (v4sf){wr, wi, wr, wi};
  }

  base_batches = c->m / c->spe_count;
  rem = c->m % c->spe_count;
  count = base_batches + (c->spe_index < rem ? 1u : 0u);
  first = (uint64_t)c->spe_index * base_batches +
          (c->spe_index < rem ? c->spe_index : rem);

  for (b = 0; b < count; b += 2u) {
    int pair = (b + 1u < count);
    uint64_t transform = first + b;
    unsigned long long ea0 = c->ea_in[0] + transform * (uint64_t)n * 8ull;
    unsigned long long ea1 = ea0 + (uint64_t)n * 8ull;
    unsigned long long eo0 = c->ea_out[0] + transform * (uint64_t)n * 8ull;
    unsigned long long eo1 = eo0 + (uint64_t)n * 8ull;
    unsigned int s;

    /* DMA contiguous transform-major input, then interleave two transforms. */
    for (s = 0; s < n; s += 512u) {
      unsigned int left = n - s;
      unsigned int samples = left < 512u ? left : 512u;
      unsigned int bytes = samples * 8u;
      unsigned int q;

      mfc_get(dma_stage[0], ea0 + (uint64_t)s * 8ull, bytes, 0, 0, 0);
      if (pair)
        mfc_get(dma_stage[1], ea1 + (uint64_t)s * 8ull, bytes, 1, 0, 0);
      else
        mfc_get(dma_stage[1], ea0 + (uint64_t)s * 8ull, bytes, 1, 0, 0);
      mfc_write_tag_mask(3);
      mfc_read_tag_status_all();

      for (q = 0; q < samples; q += 2u) {
        v4sf x = dma_stage[0][q >> 1];
        v4sf y = dma_stage[1][q >> 1];
        fft_data[s + q] = shuf_c(x, y, PAIR_LO);
        fft_data[s + q + 1u] = shuf_c(x, y, PAIR_HI);
      }
    }

    fft_pair(n, logn);

    /* Restore transform-major layout and write both complete transforms. */
    for (s = 0; s < n; s += 512u) {
      unsigned int left = n - s;
      unsigned int samples = left < 512u ? left : 512u;
      unsigned int bytes = samples * 8u;
      unsigned int q;

      for (q = 0; q < samples; q += 2u) {
        v4sf x = fft_data[s + q];
        v4sf y = fft_data[s + q + 1u];
        dma_stage[0][q >> 1] = shuf_c(x, y, PAIR_LO);
        dma_stage[1][q >> 1] = shuf_c(x, y, PAIR_HI);
      }

      mfc_put(dma_stage[0], eo0 + (uint64_t)s * 8ull, bytes, 0, 0, 0);
      if (pair)
        mfc_put(dma_stage[1], eo1 + (uint64_t)s * 8ull, bytes, 1, 0, 0);
      mfc_write_tag_mask(3);
      mfc_read_tag_status_all();
    }
  }

  return 0;
}
