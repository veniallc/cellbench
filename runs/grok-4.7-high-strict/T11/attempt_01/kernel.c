#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <string.h>

typedef vector unsigned char vuc;

static unsigned char buf[2][16384] __attribute__((aligned(128)));
static uint32_t hist[16][256] __attribute__((aligned(128)));
static uint32_t out[256] __attribute__((aligned(128)));

static inline __attribute__((always_inline)) vuc load_v(const void *p) {
  vuc v;
  __builtin_memcpy(&v, p, 16);
  return v;
}

/* Word 0 covers every byte: after OR with rotates of 4 and 8, each byte of
 * word 0 is the OR of one residue class mod 4, together all 16 bytes. */
static inline __attribute__((always_inline)) int bytes_all_zero(vuc d) {
  d = spu_or(d, spu_rlqwbyte(d, 4));
  d = spu_or(d, spu_rlqwbyte(d, 8));
  return spu_extract((vector unsigned int)d, 0) == 0u;
}

static inline __attribute__((always_inline)) int vec_uniform(vuc v) {
  return bytes_all_zero(spu_xor(v, spu_rlqwbyte(v, 1)));
}

static inline __attribute__((always_inline)) void acc_vec(vuc v) {
  unsigned w0 = spu_extract((vector unsigned int)v, 0);
  unsigned w1 = spu_extract((vector unsigned int)v, 1);
  unsigned w2 = spu_extract((vector unsigned int)v, 2);
  unsigned w3 = spu_extract((vector unsigned int)v, 3);

  hist[ 0][ w0 >> 24]++;
  hist[ 1][(w0 >> 16) & 255u]++;
  hist[ 2][(w0 >>  8) & 255u]++;
  hist[ 3][ w0        & 255u]++;
  hist[ 4][ w1 >> 24]++;
  hist[ 5][(w1 >> 16) & 255u]++;
  hist[ 6][(w1 >>  8) & 255u]++;
  hist[ 7][ w1        & 255u]++;
  hist[ 8][ w2 >> 24]++;
  hist[ 9][(w2 >> 16) & 255u]++;
  hist[10][(w2 >>  8) & 255u]++;
  hist[11][ w2        & 255u]++;
  hist[12][ w3 >> 24]++;
  hist[13][(w3 >> 16) & 255u]++;
  hist[14][(w3 >>  8) & 255u]++;
  hist[15][ w3        & 255u]++;
}

static void accumulate(const unsigned char *p, unsigned n) {
  while (n && ((uintptr_t)p & 15u)) {
    hist[0][*p++]++;
    n--;
  }

  p = (const unsigned char *)__builtin_assume_aligned(p, 16);
  unsigned nvec = n >> 4;
  unsigned i = 0;

#pragma GCC unroll 1
  while (i < nvec) {
    vuc v = load_v(p + (i << 4));
    if (__builtin_expect(vec_uniform(v), 0)) {
      unsigned refb = (unsigned)spu_extract(v, 0) & 255u;
      uint32_t run = 16u;
      i++;
      while (i + 8u <= nvec) {
        vuc x0 = spu_xor(load_v(p + ((i + 0u) << 4)), v);
        vuc x1 = spu_xor(load_v(p + ((i + 1u) << 4)), v);
        vuc x2 = spu_xor(load_v(p + ((i + 2u) << 4)), v);
        vuc x3 = spu_xor(load_v(p + ((i + 3u) << 4)), v);
        vuc x4 = spu_xor(load_v(p + ((i + 4u) << 4)), v);
        vuc x5 = spu_xor(load_v(p + ((i + 5u) << 4)), v);
        vuc x6 = spu_xor(load_v(p + ((i + 6u) << 4)), v);
        vuc x7 = spu_xor(load_v(p + ((i + 7u) << 4)), v);
        vuc d0 = spu_or(spu_or(x0, x1), spu_or(x2, x3));
        vuc d1 = spu_or(spu_or(x4, x5), spu_or(x6, x7));
        if (__builtin_expect(!bytes_all_zero(spu_or(d0, d1)), 0))
          break;
        run += 128u;
        i += 8u;
      }
      while (i < nvec &&
             __builtin_expect(bytes_all_zero(spu_xor(load_v(p + (i << 4)), v)), 1)) {
        run += 16u;
        i++;
      }
      hist[0][refb] += run;
    } else {
      acc_vec(v);
      i++;
    }
  }

  p += nvec << 4;
  n &= 15u;
  while (n--)
    hist[0][*p++]++;
}

static void put_hist(unsigned long long ea) {
  mfc_put(out, ea, 1024u, 0u, 0u, 0u);
  mfc_write_tag_mask(1u);
  (void)mfc_read_tag_status_all();
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count;
  cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);

  unsigned long long oa =
      (unsigned long long)(c->ea_out[0] + (uint64_t)c->spe_index * 1024ull);

  if (count == 0ull) {
    memset(out, 0, sizeof out);
    put_hist(oa);
    return 0;
  }

  unsigned long long ea = (unsigned long long)(c->ea_in[0] + begin);
  uint64_t left = count;
  unsigned skip = (unsigned)(ea & 15ull);
  unsigned len = 16384u - skip;
  if ((uint64_t)len > left)
    len = (unsigned)left;

  mfc_get(buf[0], ea & ~15ull, (len + skip + 15u) & ~15u, 0u, 0u, 0u);
  memset(hist, 0, sizeof hist);
  mfc_write_tag_mask(1u);
  (void)mfc_read_tag_status_all();
  __asm__ __volatile__("" ::: "memory");

  unsigned slot = 0u;
  for (;;) {
    unsigned char *data = buf[slot] + skip;
    uint64_t nleft = left - len;
    unsigned long long nea = ea + len;

    if (nleft) {
      unsigned nskip = (unsigned)(nea & 15ull);
      unsigned nlen = 16384u - nskip;
      if ((uint64_t)nlen > nleft)
        nlen = (unsigned)nleft;
      unsigned nslot = slot ^ 1u;
      mfc_get(buf[nslot], nea & ~15ull, (nlen + nskip + 15u) & ~15u, nslot, 0u, 0u, 0u);
      accumulate(data, len);
      mfc_write_tag_mask(1u << nslot);
      (void)mfc_read_tag_status_all();
      __asm__ __volatile__("" ::: "memory");
      slot = nslot;
      skip = nskip;
      len = nlen;
      ea = nea;
      left = nleft;
    } else {
      accumulate(data, len);
      break;
    }
  }

  for (unsigned b = 0u; b < 256u; b++) {
    out[b] = hist[0][b] + hist[1][b] + hist[2][b] + hist[3][b] +
             hist[4][b] + hist[5][b] + hist[6][b] + hist[7][b] +
             hist[8][b] + hist[9][b] + hist[10][b] + hist[11][b] +
             hist[12][b] + hist[13][b] + hist[14][b] + hist[15][b];
  }
  put_hist(oa);
  return 0;
}
