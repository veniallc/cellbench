#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include "cb_kernel.h"

/* 16 KiB is the largest MFC transfer. Two of them overlap get with the add loop. */
#define CB_CHUNK 16384

static vec_float4 bufs[2][CB_CHUNK / 16] __attribute__((aligned(128)));
static unsigned char tailbuf[64] __attribute__((aligned(16)));
static float outw[4] __attribute__((aligned(16)));

static inline void dma_wait(unsigned int tag) {
  mfc_write_tag_mask(1u << tag);
  (void)mfc_read_tag_status_all();
  __asm__ volatile("" ::: "memory");
}

static inline void dma_get(void *ls, uint64_t ea, unsigned int sz, unsigned int tag) {
  mfc_get(ls, (unsigned long long)ea, sz, tag, 0, 0);
}

/* Four-wide horizontal sum. Each input element is added once. */
static inline float hsum4(vec_float4 v) {
  vec_float4 s = spu_add(v, spu_rlqwbyte(v, 8));
  s = spu_add(s, spu_rlqwbyte(s, 4));
  return spu_extract(s, 0);
}

/*
 * Fold eight vector accumulators into one double.
 * A chunk is at most 1024 vectors, so each lane sees well under 4096 adds.
 * The running total stays in double so the chunk floats are not re-summed in float.
 */
static inline double fold8(vec_float4 a0, vec_float4 a1, vec_float4 a2, vec_float4 a3,
                           vec_float4 a4, vec_float4 a5, vec_float4 a6, vec_float4 a7) {
  vec_float4 s0 = spu_add(a0, a1);
  vec_float4 s1 = spu_add(a2, a3);
  vec_float4 s2 = spu_add(a4, a5);
  vec_float4 s3 = spu_add(a6, a7);
  vec_float4 t0 = spu_add(s0, s1);
  vec_float4 t1 = spu_add(s2, s3);
  return (double)hsum4(spu_add(t0, t1));
}

static inline double sum_aligned(const vec_float4 *restrict vp, uint32_t nvec) {
  vec_float4 a0 = spu_splats(0.0f);
  vec_float4 a1 = spu_splats(0.0f);
  vec_float4 a2 = spu_splats(0.0f);
  vec_float4 a3 = spu_splats(0.0f);
  vec_float4 a4 = spu_splats(0.0f);
  vec_float4 a5 = spu_splats(0.0f);
  vec_float4 a6 = spu_splats(0.0f);
  vec_float4 a7 = spu_splats(0.0f);

  if (nvec >= 8u) {
    vec_float4 v0 = vp[0];
    vec_float4 v1 = vp[1];
    vec_float4 v2 = vp[2];
    vec_float4 v3 = vp[3];
    vec_float4 v4 = vp[4];
    vec_float4 v5 = vp[5];
    vec_float4 v6 = vp[6];
    vec_float4 v7 = vp[7];
    uint32_t i = 8u;
    while (i + 8u <= nvec) {
      a0 = spu_add(a0, v0); v0 = vp[i + 0];
      a1 = spu_add(a1, v1); v1 = vp[i + 1];
      a2 = spu_add(a2, v2); v2 = vp[i + 2];
      a3 = spu_add(a3, v3); v3 = vp[i + 3];
      a4 = spu_add(a4, v4); v4 = vp[i + 4];
      a5 = spu_add(a5, v5); v5 = vp[i + 5];
      a6 = spu_add(a6, v6); v6 = vp[i + 6];
      a7 = spu_add(a7, v7); v7 = vp[i + 7];
      i += 8u;
    }
    a0 = spu_add(a0, v0);
    a1 = spu_add(a1, v1);
    a2 = spu_add(a2, v2);
    a3 = spu_add(a3, v3);
    a4 = spu_add(a4, v4);
    a5 = spu_add(a5, v5);
    a6 = spu_add(a6, v6);
    a7 = spu_add(a7, v7);
    for (; i < nvec; i++)
      a0 = spu_add(a0, vp[i]);
  } else {
    for (uint32_t i = 0; i < nvec; i++)
      a0 = spu_add(a0, vp[i]);
  }
  return fold8(a0, a1, a2, a3, a4, a5, a6, a7);
}

/* Reassemble a byte-offset float stream. `carry` is the previous aligned quad. */
static inline double sum_unaligned(const vec_float4 *restrict vp, uint32_t nvec,
                                  vec_float4 carry, vec_float4 *carry_out,
                                  vec_uchar16 mask) {
  vec_float4 a0 = spu_splats(0.0f);
  vec_float4 a1 = spu_splats(0.0f);
  vec_float4 a2 = spu_splats(0.0f);
  vec_float4 a3 = spu_splats(0.0f);
  vec_float4 a4 = spu_splats(0.0f);
  vec_float4 a5 = spu_splats(0.0f);
  vec_float4 a6 = spu_splats(0.0f);
  vec_float4 a7 = spu_splats(0.0f);
  vec_float4 c = carry;

  if (nvec == 0u) {
    *carry_out = carry;
    return 0.0;
  }

  uint32_t i = 0u;
  for (; i + 8u <= nvec; i += 8u) {
    vec_float4 n0 = vp[i + 0];
    vec_float4 n1 = vp[i + 1];
    vec_float4 n2 = vp[i + 2];
    vec_float4 n3 = vp[i + 3];
    vec_float4 n4 = vp[i + 4];
    vec_float4 n5 = vp[i + 5];
    vec_float4 n6 = vp[i + 6];
    vec_float4 n7 = vp[i + 7];
    a0 = spu_add(a0, spu_shuffle(c, n0, mask));
    a1 = spu_add(a1, spu_shuffle(n0, n1, mask));
    a2 = spu_add(a2, spu_shuffle(n1, n2, mask));
    a3 = spu_add(a3, spu_shuffle(n2, n3, mask));
    a4 = spu_add(a4, spu_shuffle(n3, n4, mask));
    a5 = spu_add(a5, spu_shuffle(n4, n5, mask));
    a6 = spu_add(a6, spu_shuffle(n5, n6, mask));
    a7 = spu_add(a7, spu_shuffle(n6, n7, mask));
    c = n7;
  }
  for (; i < nvec; i++) {
    vec_float4 n = vp[i];
    a0 = spu_add(a0, spu_shuffle(c, n, mask));
    c = n;
  }
  *carry_out = c;
  return fold8(a0, a1, a2, a3, a4, a5, a6, a7);
}

/* 1..3 floats at an arbitrary byte address. The enclosing 16-byte lines are mapped. */
static inline double sum_tail(uint64_t ea, uint32_t nfloat) {
  uint64_t base = ea & ~15ull;
  unsigned int skip = (unsigned int)(ea - base);
  unsigned int bytes = nfloat * 4u;
  unsigned int need = (skip + bytes + 15u) & ~15u;
  double s = 0.0;
  unsigned int i;

  dma_get(tailbuf, base, need, 0);
  dma_wait(0);
  for (i = 0; i < nfloat; i++) {
    float f;
    __builtin_memcpy(&f, tailbuf + skip + i * 4u, 4);
    s += (double)f;
  }
  return s;
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count64;
  double partial = 0.0;

  cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count64);

  if (count64) {
    uint64_t start = c->ea_in[0] + begin * 4ull;
    uint32_t count = (uint32_t)count64;
    uint32_t off = (uint32_t)(start & 15ull);
    uint64_t base = start & ~15ull;
    uint64_t nbytes = (uint64_t)count * 4ull;
    uint64_t region = (off + nbytes + 15ull) & ~15ull;

    if (count < 4u) {
      partial = sum_tail(start, count);
    } else {
      uint32_t vecs_left = count >> 2;
      uint32_t rem = count & 3u;
      uint64_t ea = base;
      uint64_t left = region;
      unsigned buf = 0;
      unsigned cur_sz = (unsigned)(left > CB_CHUNK ? CB_CHUNK : left);
      vec_uchar16 mask = spu_splats((unsigned char)0);
      vec_float4 carry = spu_splats(0.0f);
      int have_carry = 0;

      if (off) {
        unsigned char pat[16];
        int pi;
        for (pi = 0; pi < 16; pi++)
          pat[pi] = (unsigned char)(off + pi);
        __builtin_memcpy(&mask, pat, 16);
      }

      dma_get(bufs[0], ea, cur_sz, 0);
      ea += cur_sz;
      left -= cur_sz;

      for (;;) {
        unsigned next_sz = 0;
        if (left) {
          next_sz = (unsigned)(left > CB_CHUNK ? CB_CHUNK : left);
          dma_get(bufs[buf ^ 1u], ea, next_sz, buf ^ 1u);
          ea += next_sz;
          left -= next_sz;
        }

        dma_wait(buf);

        if (vecs_left) {
          const vec_float4 *vp = bufs[buf];
          uint32_t nq = cur_sz >> 4;
          if (off == 0u) {
            uint32_t nvec = nq < vecs_left ? nq : vecs_left;
            vecs_left -= nvec;
            partial += sum_aligned(vp, nvec);
          } else {
            uint32_t qi = 0;
            uint32_t avail, nvec;
            vec_float4 new_carry;
            if (!have_carry && nq) {
              carry = vp[0];
              have_carry = 1;
              qi = 1;
            }
            avail = nq - qi;
            nvec = avail < vecs_left ? avail : vecs_left;
            vecs_left -= nvec;
            partial += sum_unaligned(vp + qi, nvec, carry, &new_carry, mask);
            carry = new_carry;
          }
        }

        if (!next_sz)
          break;
        buf ^= 1u;
        cur_sz = next_sz;
      }

      if (rem)
        partial += sum_tail(start + (uint64_t)(count & ~3u) * 4ull, rem);
    }
  }

  outw[0] = (float)partial;
  outw[1] = 0.0f;
  outw[2] = 0.0f;
  outw[3] = 0.0f;
  __asm__ volatile("" ::: "memory");
  mfc_put(outw,
          (unsigned long long)c->ea_out[0] + (unsigned long long)c->spe_index * 16ull,
          16, 0, 0, 0);
  dma_wait(0);
  return 0;
}
