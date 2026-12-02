/* T13: N-body acceleration on the SPU.
   a_i = sum_{j != i} m_j * r_ij / (r^2 + eps2)^(3/2), eps2 = 0.01, G = 1.
   Self terms are exactly zero, so they are not masked.
   Blocked single-precision accumulation stays inside the 2^-13 budget
   under round-toward-zero. One Newton step on frsqest is ~24 bits. */

#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>

typedef vector float vfloat __attribute__((__may_alias__));
typedef vector unsigned char vuc;

typedef struct __attribute__((aligned(16))) {
  float x, y, z, m;
} part_t;

typedef struct __attribute__((aligned(16))) {
  float x, y, z, w;
} out_t;

#define JTILE 1024u
#define ITILE 128u
#define BLOCK 128u

#define TAG_J0 0u
#define TAG_J1 1u
#define TAG_IO 2u

static part_t j_aos[2][JTILE] __attribute__((aligned(128)));
static float soa_x[JTILE] __attribute__((aligned(128)));
static float soa_y[JTILE] __attribute__((aligned(128)));
static float soa_z[JTILE] __attribute__((aligned(128)));
static float soa_m[JTILE] __attribute__((aligned(128)));
static part_t ibuf[ITILE + 4] __attribute__((aligned(128)));
static vector float acc_x[ITILE + 4] __attribute__((aligned(128)));
static vector float acc_y[ITILE + 4] __attribute__((aligned(128)));
static vector float acc_z[ITILE + 4] __attribute__((aligned(128)));
static out_t obuf[ITILE + 4] __attribute__((aligned(128)));

static inline void membar(void) {
  __asm__ __volatile__("" ::: "memory");
}

static inline void dma_wait(unsigned int tag) {
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
  membar();
}

static inline void dma_get_nb(void *ls, unsigned long long ea, unsigned int n,
                             unsigned int tag) {
  if (n) mfc_get((volatile void *)ls, ea, n, tag, 0, 0);
}

static inline void dma_put_nb(void *ls, unsigned long long ea, unsigned int n,
                             unsigned int tag) {
  if (n) mfc_put((volatile void *)ls, ea, n, tag, 0, 0);
}

static inline void dma_get_sync(void *ls, unsigned long long ea, unsigned int n,
                               unsigned int tag) {
  unsigned char *p = (unsigned char *)ls;
  while (n) {
    unsigned int c = n > 16384u ? 16384u : n;
    mfc_get((volatile void *)p, ea, c, tag, 0, 0);
    dma_wait(tag);
    p += c;
    ea += c;
    n -= c;
  }
}

static inline void dma_put_sync(void *ls, unsigned long long ea, unsigned int n,
                               unsigned int tag) {
  unsigned char *p = (unsigned char *)ls;
  membar();
  while (n) {
    unsigned int c = n > 16384u ? 16384u : n;
    mfc_put((volatile void *)p, ea, c, tag, 0, 0);
    dma_wait(tag);
    p += c;
    ea += c;
    n -= c;
  }
}

static inline float hsum(vector float v) {
  v = spu_add(v, spu_rlqwbyte(v, 8));
  v = spu_add(v, spu_rlqwbyte(v, 4));
  return spu_extract(v, 0);
}

static void aos_to_soa(const part_t *src, unsigned n) {
  const vuc pat_lo = (vuc){0, 1, 2, 3, 16, 17, 18, 19,
                            4, 5, 6, 7, 20, 21, 22, 23};
  const vuc pat_hi = (vuc){8, 9, 10, 11, 24, 25, 26, 27,
                            12, 13, 14, 15, 28, 29, 30, 31};
  const vuc pat_x = (vuc){0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23};
  const vuc pat_y = (vuc){8, 9, 10, 11, 12, 13, 14, 15,
                           24, 25, 26, 27, 28, 29, 30, 31};
  unsigned j = 0;
  for (; j + 4 <= n; j += 4) {
    vfloat v0 = *(const vfloat *)(src + j);
    vfloat v1 = *(const vfloat *)(src + j + 1);
    vfloat v2 = *(const vfloat *)(src + j + 2);
    vfloat v3 = *(const vfloat *)(src + j + 3);
    vfloat p0 = spu_shuffle(v0, v1, pat_lo);
    vfloat p1 = spu_shuffle(v0, v1, pat_hi);
    vfloat p2 = spu_shuffle(v2, v3, pat_lo);
    vfloat p3 = spu_shuffle(v2, v3, pat_hi);
    *(vfloat *)(soa_x + j) = spu_shuffle(p0, p2, pat_x);
    *(vfloat *)(soa_y + j) = spu_shuffle(p0, p2, pat_y);
    *(vfloat *)(soa_z + j) = spu_shuffle(p1, p3, pat_x);
    *(vfloat *)(soa_m + j) = spu_shuffle(p1, p3, pat_y);
  }
}

/* Four i particles against a SoA j stream. tax/tay/taz are 4-lane partial sums. */
#define M_DX(k) vector float dx##k = spu_sub(xj, xi##k);
#define M_DY(k) vector float dy##k = spu_sub(yj, yi##k);
#define M_DZ(k) vector float dz##k = spu_sub(zj, zi##k);
#define M_R1(k) vector float r##k = spu_madd(dx##k, dx##k, veps);
#define M_R2(k) r##k = spu_madd(dy##k, dy##k, r##k);
#define M_R3(k) r##k = spu_madd(dz##k, dz##k, r##k);
#define M_RS(k) vector float inv##k = spu_rsqrte(r##k);
#define M_Y2(k) vector float y2##k = spu_mul(inv##k, inv##k);
#define M_T(k) vector float t##k = spu_nmsub(spu_mul(r##k, vhalf), y2##k, v15);
#define M_UP(k) inv##k = spu_mul(inv##k, t##k);
#define M_Y2B(k) y2##k = spu_mul(inv##k, inv##k);
#define M_S(k) vector float s##k = spu_mul(spu_mul(y2##k, inv##k), mj);
#define M_AX(k) ax##k = spu_madd(s##k, dx##k, ax##k);
#define M_AY(k) ay##k = spu_madd(s##k, dy##k, ay##k);
#define M_AZ(k) az##k = spu_madd(s##k, dz##k, az##k);
#define FOR4(M) M(0) M(1) M(2) M(3)

__attribute__((noinline))
static void accum4(const part_t *ip, unsigned n,
                   vector float *tax, vector float *tay, vector float *taz) {
  vector float xi0 = spu_splats(ip[0].x);
  vector float yi0 = spu_splats(ip[0].y);
  vector float zi0 = spu_splats(ip[0].z);
  vector float xi1 = spu_splats(ip[1].x);
  vector float yi1 = spu_splats(ip[1].y);
  vector float zi1 = spu_splats(ip[1].z);
  vector float xi2 = spu_splats(ip[2].x);
  vector float yi2 = spu_splats(ip[2].y);
  vector float zi2 = spu_splats(ip[2].z);
  vector float xi3 = spu_splats(ip[3].x);
  vector float yi3 = spu_splats(ip[3].y);
  vector float zi3 = spu_splats(ip[3].z);

  vector float veps = spu_splats(0.01f);
  vector float vhalf = spu_splats(0.5f);
  vector float v15 = spu_splats(1.5f);
  vector float vzero = spu_splats(0.0f);

  unsigned base = 0;
  while (base < n) {
    unsigned pend = base + BLOCK;
    if (pend > n) pend = n;

    vector float ax0 = vzero, ax1 = vzero, ax2 = vzero, ax3 = vzero;
    vector float ay0 = vzero, ay1 = vzero, ay2 = vzero, ay3 = vzero;
    vector float az0 = vzero, az1 = vzero, az2 = vzero, az3 = vzero;

    for (unsigned p = base; p < pend; p += 4) {
      vector float xj = *(const vfloat *)(soa_x + p);
      vector float yj = *(const vfloat *)(soa_y + p);
      vector float zj = *(const vfloat *)(soa_z + p);
      vector float mj = *(const vfloat *)(soa_m + p);
      FOR4(M_DX)
      FOR4(M_DY)
      FOR4(M_DZ)
      FOR4(M_R1)
      FOR4(M_R2)
      FOR4(M_R3)
      FOR4(M_RS)
      FOR4(M_Y2)
      FOR4(M_T)
      FOR4(M_UP)
      FOR4(M_Y2B)
      FOR4(M_S)
      FOR4(M_AX)
      FOR4(M_AY)
      FOR4(M_AZ)
    }

    tax[0] = spu_add(tax[0], ax0);
    tax[1] = spu_add(tax[1], ax1);
    tax[2] = spu_add(tax[2], ax2);
    tax[3] = spu_add(tax[3], ax3);
    tay[0] = spu_add(tay[0], ay0);
    tay[1] = spu_add(tay[1], ay1);
    tay[2] = spu_add(tay[2], ay2);
    tay[3] = spu_add(tay[3], ay3);
    taz[0] = spu_add(taz[0], az0);
    taz[1] = spu_add(taz[1], az1);
    taz[2] = spu_add(taz[2], az2);
    taz[3] = spu_add(taz[3], az3);
    base = pend;
  }
}

#undef M_DX
#undef M_DY
#undef M_DZ
#undef M_R1
#undef M_R2
#undef M_R3
#undef M_RS
#undef M_Y2
#undef M_T
#undef M_UP
#undef M_Y2B
#undef M_S
#undef M_AX
#undef M_AY
#undef M_AZ
#undef FOR4

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count;
  cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
  if (count == 0 || c->n == 0) return 0;

  unsigned nj = (unsigned)c->n;
  unsigned long long in_ea = (unsigned long long)c->ea_in[0];
  unsigned long long out_ea = (unsigned long long)c->ea_out[0];

  uint64_t i0 = begin;
  uint64_t iend = begin + count;

  while (i0 < iend) {
    unsigned icount = ITILE;
    if ((uint64_t)icount > iend - i0) icount = (unsigned)(iend - i0);

    dma_get_sync(ibuf, in_ea + i0 * 16ull, icount * 16u, TAG_IO);

    unsigned n4 = (icount + 3u) & ~3u;
    for (unsigned k = icount; k < n4; k++) ibuf[k] = ibuf[0];

    vector float z = spu_splats(0.0f);
    for (unsigned i = 0; i < n4; i++) {
      acc_x[i] = z;
      acc_y[i] = z;
      acc_z[i] = z;
    }

    unsigned cur_count = nj > JTILE ? JTILE : nj;
    unsigned next_pos = cur_count;
    unsigned cur = 0;
    dma_get_nb(j_aos[0], in_ea, cur_count * 16u, TAG_J0);

    while (cur_count) {
      unsigned nxt = 0;
      if (next_pos < nj) {
        nxt = nj - next_pos;
        if (nxt > JTILE) nxt = JTILE;
        dma_get_nb(j_aos[cur ^ 1u],
                   in_ea + (unsigned long long)next_pos * 16ull,
                   nxt * 16u, cur ^ 1u);
      }
      dma_wait(cur);
      aos_to_soa(j_aos[cur], cur_count);
      for (unsigned ii = 0; ii < n4; ii += 4)
        accum4(ibuf + ii, cur_count, acc_x + ii, acc_y + ii, acc_z + ii);
      if (!nxt) break;
      next_pos += nxt;
      cur_count = nxt;
      cur ^= 1u;
    }

    for (unsigned i = 0; i < icount; i++) {
      obuf[i].x = hsum(acc_x[i]);
      obuf[i].y = hsum(acc_y[i]);
      obuf[i].z = hsum(acc_z[i]);
      obuf[i].w = 0.0f;
    }
    dma_put_sync(obuf, out_ea + i0 * 16ull, icount * 16u, TAG_IO);
    i0 += icount;
  }
  return 0;
}
