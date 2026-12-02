#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

/* =========================================================================
 * Cell BE SPU High-Performance Parallel Adaptive MSD Radix + SIMD Sort (T10)
 * ========================================================================= */

typedef vector unsigned int vec_u32_a __attribute__((may_alias));

#define IO_N        2048u   /* 8 KiB per double-buffered DMA stream */
#define WBUF_N      96u     /* 384 B (3 cache lines) per scatter write buffer */
#define WBUF_POOL   272u    /* 256 active + 16 in-flight DMA buffers */
#define MAX_LOCAL   12280u  /* Max bucket size sorted directly in Local Store */
#define BIG_STACK_N 256u    /* Max disjoint big buckets (>12280 elems) */

#define MODE_SCATTER    0u
#define MODE_ALL_EQUAL  1u
#define MODE_REHIST     2u
#define MODE_FILL_HIST  3u

typedef struct {
  uint32_t off;
  uint32_t sz;
  uint32_t guess_shift;
  uint32_t src_id; /* 0 = ea_in[0], 1 = scratch0, 2 = scratch1 */
} big_task_t;

/* -------------------------------------------------------------------------
 * Shared 112 KiB Workspace (time-multiplexed across phases)
 * ------------------------------------------------------------------------- */
static union {
  struct {
    vector unsigned int h[4][256];
  } hist;
  struct {
    uint32_t pool[WBUF_POOL][WBUF_N];
    uint32_t wptr[256][4];
    uint64_t dest_ea[256];
  } sc;
  struct {
    uint32_t lead[CB_MAX_SPE][256][4];
    uint32_t trail[CB_MAX_SPE][256][4];
    uint32_t ring[16][4];
  } st;
  struct {
    uint32_t buf0[16384];
    uint32_t buf1[12288];
  } loc;
} ws __attribute__((aligned(128)));

/* -------------------------------------------------------------------------
 * Persistent / Inter-SPE Buffers (~40 KiB total outside ws)
 * ------------------------------------------------------------------------- */
static uint32_t io_buf[2][IO_N] __attribute__((aligned(128)));
static uint32_t g_lead_buf[256][4] __attribute__((aligned(128)));
static uint32_t g_trail_buf[256][4] __attribute__((aligned(128)));
static uint32_t g_all_slot_cnt[CB_MAX_SPE][256] __attribute__((aligned(128)));

static uint32_t g_my_hist[256] __attribute__((aligned(128)));
static uint32_t g_my_slot_off[256] __attribute__((aligned(128)));
static uint32_t g_bucket_off[256] __attribute__((aligned(128)));
static uint32_t g_bucket_cnt[256] __attribute__((aligned(128)));

static uint32_t g_local_h[256] __attribute__((aligned(16)));
static uint32_t g_local_off[256] __attribute__((aligned(16)));
static uint8_t  g_owner[256] __attribute__((aligned(16)));

static big_task_t g_big_stack[BIG_STACK_N];

/* Barrier & small control buffers (accessed via ea_ls) */
static volatile uint32_t g_bar_arr[CB_MAX_SPE][4] __attribute__((aligned(16)));
static volatile uint32_t g_bar_go[4] __attribute__((aligned(16)));
static uint32_t g_bar_tmp[4] __attribute__((aligned(16)));
static uint32_t g_bar_gen = 0u;

static uint32_t g_comm_minmax[CB_MAX_SPE][4] __attribute__((aligned(16)));
static uint32_t g_global_info[4] __attribute__((aligned(16)));
static uint32_t g_rmw_tmp[4] __attribute__((aligned(16)));

/* Scatter ring state */
static uint32_t g_inflight_buf[16];
static uint32_t g_inflight_head;

/* -------------------------------------------------------------------------
 * SIMD Shuffle & Mask Constants
 * ------------------------------------------------------------------------- */
static const vector unsigned char SHUF_SWAP_HALVES = {
  8, 9, 10, 11, 12, 13, 14, 15,  0, 1, 2, 3, 4, 5, 6, 7
};
static const vector unsigned char SHUF_SWAP_PAIRS = {
  4, 5, 6, 7,  0, 1, 2, 3,  12, 13, 14, 15,  8, 9, 10, 11
};
static const vector unsigned char SHUF_REV4 = {
  12, 13, 14, 15,  8, 9, 10, 11,  4, 5, 6, 7,  0, 1, 2, 3
};
static const vector unsigned char SHUF_SWAP_INNER = {
  0, 1, 2, 3,  8, 9, 10, 11,  4, 5, 6, 7,  12, 13, 14, 15
};
static const vector unsigned char SHUF_LO2 = {
  0, 1, 2, 3, 16, 17, 18, 19,  4, 5, 6, 7, 20, 21, 22, 23
};
static const vector unsigned char SHUF_HI2 = {
  8, 9, 10, 11, 24, 25, 26, 27, 12, 13, 14, 15, 28, 29, 30, 31
};
static const vector unsigned char SHUF_LO64 = {
  0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23
};
static const vector unsigned char SHUF_HI64 = {
  8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31
};
static const vector unsigned char SHUF_SPLAT0 = {
  0, 1, 2, 3,  0, 1, 2, 3,  0, 1, 2, 3,  0, 1, 2, 3
};

static const vector unsigned int MASK_HI2   = { 0u, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu };
static const vector unsigned int MASK_ODD   = { 0u, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu };
static const vector unsigned int MASK_INNER = { 0u, 0u, 0xFFFFFFFFu, 0u };

/* -------------------------------------------------------------------------
 * DMA & Barrier Helpers
 * ------------------------------------------------------------------------- */
static inline void wait_tag(uint32_t tag) {
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
}

static void dma_get_large(void *ls, uint64_t ea, uint32_t bytes, uint32_t tag) {
  unsigned char *p = (unsigned char *)ls;
  while (bytes > 0u) {
    uint32_t chunk = bytes > 16384u ? 16384u : bytes;
    mfc_get(p, ea, chunk, tag, 0, 0);
    p += chunk;
    ea += (uint64_t)chunk;
    bytes -= chunk;
  }
}

static void dma_put_large(const void *ls, uint64_t ea, uint32_t bytes, uint32_t tag) {
  unsigned char *p = (unsigned char *)ls;
  while (bytes > 0u) {
    uint32_t chunk = bytes > 16384u ? 16384u : bytes;
    mfc_put(p, ea, chunk, tag, 0, 0);
    p += chunk;
    ea += (uint64_t)chunk;
    bytes -= chunk;
  }
}

static void spe_barrier(const cb_ctrl_t *c) {
  uint32_t nspe = c->spe_count;
  __asm__ volatile("" ::: "memory");
  mfc_write_tag_mask(0xFFFFFFFFu);
  mfc_read_tag_status_all();
  if (nspe <= 1u) {
    __asm__ volatile("" ::: "memory");
    return;
  }
  uint32_t me = c->spe_index;
  uint32_t gen = ++g_bar_gen;
  g_bar_tmp[0] = gen;
  if (me == 0u) {
    for (uint32_t s = 1u; s < nspe; s++) {
      while ((uint32_t)(g_bar_arr[s][0] - gen) >= 0x80000000u) {
      }
    }
    for (uint32_t s = 1u; s < nspe; s++) {
      uint64_t dst = c->ea_ls[s] + (uint64_t)(uintptr_t)&g_bar_go[0];
      mfc_put((void *)&g_bar_tmp[0], dst, 16u, 0u, 0u, 0u);
    }
    wait_tag(0u);
  } else {
    uint64_t dst = c->ea_ls[0] + (uint64_t)(uintptr_t)&g_bar_arr[me][0];
    mfc_put((void *)&g_bar_tmp[0], dst, 16u, 0u, 0u, 0u);
    wait_tag(0u);
    while ((uint32_t)(g_bar_go[0] - gen) >= 0x80000000u) {
    }
  }
  __asm__ volatile("" ::: "memory");
}

/* Split [off, off + sz) across nspe SPEs with 16-byte aligned internal splits */
static void slice_aligned(uint32_t off, uint32_t sz, uint32_t me, uint32_t nspe,
                          uint32_t *out_off, uint32_t *out_cnt) {
  if (nspe <= 1u) {
    *out_off = off;
    *out_cnt = sz;
    return;
  }
  uint32_t end = off + sz;
  uint32_t first_aln = (off + 3u) & ~3u;
  uint32_t last_aln = end & ~3u;
  if (last_aln <= first_aln) {
    if (me == 0u) {
      *out_off = off;
      *out_cnt = sz;
    } else {
      *out_off = end;
      *out_cnt = 0u;
    }
    return;
  }
  uint32_t nq = (last_aln - first_aln) >> 2;
  uint64_t qb, qc;
  cb_slice(nq, me, nspe, &qb, &qc);
  uint32_t s_begin = first_aln + ((uint32_t)qb << 2);
  uint32_t s_end = s_begin + ((uint32_t)qc << 2);
  if (me == 0u) s_begin = off;
  if (me == nspe - 1u) s_end = end;
  *out_off = s_begin;
  *out_cnt = s_end - s_begin;
}

/* -------------------------------------------------------------------------
 * Branchless SIMD Sorting Primitives (100% Unsigned 32-bit)
 * ------------------------------------------------------------------------- */
#define CMP_SWAP_V(a, b) do { \
  vector unsigned int _gt = spu_cmpgt((a), (b)); \
  vector unsigned int _lo = spu_sel((a), (b), _gt); \
  vector unsigned int _hi = spu_sel((b), (a), _gt); \
  (a) = _lo; \
  (b) = _hi; \
} while (0)

static inline vector unsigned int bitonic_clean4(vector unsigned int v) {
  vector unsigned int t = spu_shuffle(v, v, SHUF_SWAP_HALVES);
  vector unsigned int m = spu_xor(spu_cmpgt(v, t), MASK_HI2);
  v = spu_sel(v, t, m);
  t = spu_shuffle(v, v, SHUF_SWAP_PAIRS);
  m = spu_xor(spu_cmpgt(v, t), MASK_ODD);
  v = spu_sel(v, t, m);
  return v;
}

static inline vector unsigned int sort4_vec(vector unsigned int v) {
  vector unsigned int t = spu_shuffle(v, v, SHUF_SWAP_PAIRS);
  vector unsigned int m = spu_xor(spu_cmpgt(v, t), MASK_ODD);
  v = spu_sel(v, t, m);
  t = spu_shuffle(v, v, SHUF_SWAP_HALVES);
  m = spu_xor(spu_cmpgt(v, t), MASK_HI2);
  v = spu_sel(v, t, m);
  t = spu_shuffle(v, v, SHUF_SWAP_INNER);
  m = spu_xor(spu_cmpgt(v, t), MASK_INNER);
  v = spu_sel(v, t, m);
  return v;
}

static inline void merge4x4(vector unsigned int a, vector unsigned int b,
                            vector unsigned int *lo_out, vector unsigned int *hi_out) {
  vector unsigned int br = spu_shuffle(b, b, SHUF_REV4);
  vector unsigned int gt = spu_cmpgt(a, br);
  vector unsigned int lo = spu_sel(a, br, gt);
  vector unsigned int hi = spu_sel(br, a, gt);
  *lo_out = bitonic_clean4(lo);
  *hi_out = bitonic_clean4(hi);
}

static inline void sort8_vecs(vector unsigned int *a, vector unsigned int *b) {
  vector unsigned int v0 = sort4_vec(*a);
  vector unsigned int v1 = sort4_vec(*b);
  merge4x4(v0, v1, a, b);
}

static inline void sort16_vecs(vector unsigned int *p0, vector unsigned int *p1,
                               vector unsigned int *p2, vector unsigned int *p3) {
  vector unsigned int v0 = *p0, v1 = *p1, v2 = *p2, v3 = *p3;
  /* 4-lane vertical sorting network */
  CMP_SWAP_V(v0, v1);
  CMP_SWAP_V(v2, v3);
  CMP_SWAP_V(v0, v2);
  CMP_SWAP_V(v1, v3);
  CMP_SWAP_V(v1, v2);
  /* 4x4 transpose -> 4 sorted 4-vectors */
  vector unsigned int t0 = spu_shuffle(v0, v1, SHUF_LO2);
  vector unsigned int t1 = spu_shuffle(v0, v1, SHUF_HI2);
  vector unsigned int t2 = spu_shuffle(v2, v3, SHUF_LO2);
  vector unsigned int t3 = spu_shuffle(v2, v3, SHUF_HI2);
  v0 = spu_shuffle(t0, t2, SHUF_LO64);
  v1 = spu_shuffle(t0, t2, SHUF_HI64);
  v2 = spu_shuffle(t1, t3, SHUF_LO64);
  v3 = spu_shuffle(t1, t3, SHUF_HI64);
  /* 4+4 -> 8 merges */
  merge4x4(v0, v1, &v0, &v1);
  merge4x4(v2, v3, &v2, &v3);
  /* 8+8 -> 16 bitonic merge */
  vector unsigned int r0 = spu_shuffle(v3, v3, SHUF_REV4);
  vector unsigned int r1 = spu_shuffle(v2, v2, SHUF_REV4);
  CMP_SWAP_V(v0, r0);
  CMP_SWAP_V(v1, r1);
  CMP_SWAP_V(v0, v1);
  CMP_SWAP_V(r0, r1);
  *p0 = bitonic_clean4(v0);
  *p1 = bitonic_clean4(v1);
  *p2 = bitonic_clean4(r0);
  *p3 = bitonic_clean4(r1);
}

static void simd_merge_vecs(const vec_u32_a *A, uint32_t na,
                            const vec_u32_a *B, uint32_t nb,
                            vec_u32_a *out) {
  vector unsigned int va = A[0];
  vector unsigned int vb = B[0];
  uint32_t ia = 1u, ib = 1u, io = 0u;
  vector unsigned int vlo, vhi;
  merge4x4(va, vb, &vlo, &vhi);
  out[io++] = vlo;

  while (ia < na && ib < nb) {
    vector unsigned int next_a = A[ia];
    vector unsigned int next_b = B[ib];
    vector unsigned int gt = spu_cmpgt(next_b, next_a);
    vector unsigned int mask = spu_shuffle(gt, gt, SHUF_SPLAT0);
    vector unsigned int vnext = spu_sel(next_b, next_a, mask);
    uint32_t take_a = spu_extract(gt, 0) & 1u;
    ia += take_a;
    ib += 1u - take_a;
    merge4x4(vhi, vnext, &vlo, &vhi);
    out[io++] = vlo;
  }
  while (ia < na) {
    merge4x4(vhi, A[ia++], &vlo, &vhi);
    out[io++] = vlo;
  }
  while (ib < nb) {
    merge4x4(vhi, B[ib++], &vlo, &vhi);
    out[io++] = vlo;
  }
  out[io] = vhi;
}

/* Bottom-up branchless SIMD merge sort. n_pad must be a multiple of 16 >= 16. */
static uint32_t *simd_merge_sort(uint32_t *a, uint32_t *tmp, uint32_t n_pad) {
  uint32_t nv = n_pad >> 2;
  vec_u32_a *src = (vec_u32_a *)a;
  vec_u32_a *dst = (vec_u32_a *)tmp;

  for (uint32_t i = 0u; i < nv; i += 4u) {
    vector unsigned int v0 = src[i];
    vector unsigned int v1 = src[i + 1u];
    vector unsigned int v2 = src[i + 2u];
    vector unsigned int v3 = src[i + 3u];
    sort16_vecs(&v0, &v1, &v2, &v3);
    src[i]      = v0;
    src[i + 1u] = v1;
    src[i + 2u] = v2;
    src[i + 3u] = v3;
  }

  for (uint32_t run = 4u; run < nv; run <<= 1) {
    for (uint32_t i = 0u; i < nv; i += (run << 1)) {
      if (i + run < nv) {
        uint32_t nb = nv - (i + run);
        if (nb > run) nb = run;
        simd_merge_vecs(src + i, run, src + i + run, nb, dst + i);
      } else {
        uint32_t rem = nv - i;
        for (uint32_t j = 0u; j < rem; j++) {
          dst[i + j] = src[i + j];
        }
      }
    }
    vec_u32_a *sw = src;
    src = dst;
    dst = sw;
  }
  return (uint32_t *)src;
}

/* In-place symmetric SIMD bitonic sort for power-of-2 quadword counts (nv >= 4) */
static void simd_bitonic_sort_pow2(vec_u32_a *v, uint32_t nv) {
  for (uint32_t i = 0u; i < nv; i += 4u) {
    vector unsigned int v0 = v[i];
    vector unsigned int v1 = v[i + 1u];
    vector unsigned int v2 = v[i + 2u];
    vector unsigned int v3 = v[i + 3u];
    sort16_vecs(&v0, &v1, &v2, &v3);
    v[i]      = v0;
    v[i + 1u] = v1;
    v[i + 2u] = v2;
    v[i + 3u] = v3;
  }
  for (uint32_t s = 4u; s < nv; s <<= 1) {
    uint32_t step = s << 1;
    for (uint32_t base = 0u; base < nv; base += step) {
      /* Symmetric flip-and-compare stage */
      for (uint32_t j = 0u; j < s; j++) {
        uint32_t k = base + step - 1u - j;
        vector unsigned int a = v[base + j];
        vector unsigned int b = spu_shuffle(v[k], v[k], SHUF_REV4);
        CMP_SWAP_V(a, b);
        v[base + j] = a;
        v[k] = spu_shuffle(b, b, SHUF_REV4);
      }
      /* Bitonic clean stages across quadwords */
      for (uint32_t d = s >> 1; d >= 1u; d >>= 1) {
        uint32_t d2 = d << 1;
        for (uint32_t off = base; off < base + step; off += d2) {
          for (uint32_t j = 0u; j < d; j++) {
            vector unsigned int a = v[off + j];
            vector unsigned int b = v[off + j + d];
            CMP_SWAP_V(a, b);
            v[off + j] = a;
            v[off + j + d] = b;
          }
        }
      }
      /* Intra-quadword bitonic clean */
      for (uint32_t j = 0u; j < step; j++) {
        v[base + j] = bitonic_clean4(v[base + j]);
      }
    }
  }
}

/* -------------------------------------------------------------------------
 * In-LS Hybrid Bucket Sort: 1-pass 8-bit MSD Radix + SIMD Bitonic/Merge
 * Precondition: 0 <= sz <= MAX_LOCAL (12280), buf0 has 16384 elems, buf1 has 12288.
 * Returns pointer (buf0 or buf1) holding sz sorted elements at [0..sz).
 * ------------------------------------------------------------------------- */
static uint32_t *local_sort(uint32_t *buf0, uint32_t *buf1, uint32_t sz, uint32_t parent_shift) {
  if (sz <= 1u || parent_shift == 0u) return buf0;

  if (sz <= 4u) {
    for (uint32_t i = sz; i < 4u; i++) buf0[i] = 0xFFFFFFFFu;
    vec_u32_a *vp = (vec_u32_a *)buf0;
    vp[0] = sort4_vec(vp[0]);
    return buf0;
  }
  if (sz <= 8u) {
    for (uint32_t i = sz; i < 8u; i++) buf0[i] = 0xFFFFFFFFu;
    vec_u32_a *vp = (vec_u32_a *)buf0;
    vector unsigned int v0 = vp[0], v1 = vp[1];
    sort8_vecs(&v0, &v1);
    vp[0] = v0;
    vp[1] = v1;
    return buf0;
  }
  if (sz <= 16u) {
    for (uint32_t i = sz; i < 16u; i++) buf0[i] = 0xFFFFFFFFu;
    vec_u32_a *vp = (vec_u32_a *)buf0;
    vector unsigned int v0 = vp[0], v1 = vp[1], v2 = vp[2], v3 = vp[3];
    sort16_vecs(&v0, &v1, &v2, &v3);
    vp[0] = v0; vp[1] = v1; vp[2] = v2; vp[3] = v3;
    return buf0;
  }
  if (sz <= 384u) {
    uint32_t sz_pad = (sz + 15u) & ~15u;
    for (uint32_t i = sz; i < sz_pad; i++) buf0[i] = 0xFFFFFFFFu;
    return simd_merge_sort(buf0, buf1, sz_pad);
  }

  /* Combined min/max + 8-bit histogram at guess_shift */
  uint32_t guess_shift = (parent_shift >= 8u) ? (parent_shift - 8u) : 0u;
  memset(g_local_h, 0, sizeof(g_local_h));

  uint32_t nq = sz >> 2;
  vec_u32_a *vp = (vec_u32_a *)buf0;
  vector unsigned int vmin = spu_splats(0xFFFFFFFFu);
  vector unsigned int vmax = spu_splats(0u);
  vector signed int vneg_g = spu_splats(-(int)guess_shift);
  vector unsigned int v255 = spu_splats(255u);

  for (uint32_t i = 0u; i < nq; i++) {
    vector unsigned int v = vp[i];
    vmin = spu_sel(vmin, v, spu_cmpgt(vmin, v));
    vmax = spu_sel(vmax, v, spu_cmpgt(v, vmax));
    vector unsigned int d = spu_and(spu_rlmask(v, vneg_g), v255);
    g_local_h[spu_extract(d, 0)]++;
    g_local_h[spu_extract(d, 1)]++;
    g_local_h[spu_extract(d, 2)]++;
    g_local_h[spu_extract(d, 3)]++;
  }
  uint32_t smin = spu_extract(vmin, 0);
  uint32_t smax = spu_extract(vmax, 0);
  for (int lane = 1; lane < 4; lane++) {
    uint32_t lo = spu_extract(vmin, lane);
    uint32_t hi = spu_extract(vmax, lane);
    if (lo < smin) smin = lo;
    if (hi > smax) smax = hi;
  }
  for (uint32_t i = nq << 2; i < sz; i++) {
    uint32_t v = buf0[i];
    if (v < smin) smin = v;
    if (v > smax) smax = v;
    g_local_h[(v >> guess_shift) & 255u]++;
  }

  if (smin == smax) return buf0;

  uint32_t xor_mask = smin ^ smax;
  uint32_t msb = 31u - (uint32_t)__builtin_clz((unsigned int)xor_mask);
  uint32_t sub_shift = guess_shift;
  uint32_t ideal_shift = (msb >= 7u) ? (msb - 7u) : 0u;

  if (sub_shift != ideal_shift &&
      !(sub_shift <= msb && msb <= sub_shift + 7u && msb >= sub_shift + 5u)) {
    sub_shift = ideal_shift;
    memset(g_local_h, 0, sizeof(g_local_h));
    vector signed int vneg_s = spu_splats(-(int)sub_shift);
    for (uint32_t i = 0u; i < nq; i++) {
      vector unsigned int d = spu_and(spu_rlmask(vp[i], vneg_s), v255);
      g_local_h[spu_extract(d, 0)]++;
      g_local_h[spu_extract(d, 1)]++;
      g_local_h[spu_extract(d, 2)]++;
      g_local_h[spu_extract(d, 3)]++;
    }
    for (uint32_t i = nq << 2; i < sz; i++) {
      g_local_h[(buf0[i] >> sub_shift) & 255u]++;
    }
  }

  /* Fast path: only low 8 bits vary -> emit directly from histogram */
  if (sub_shift == 0u) {
    uint32_t base_hi = smin & ~0xFFu;
    uint32_t out_pos = 0u;
    for (uint32_t b = 0u; b < 256u; b++) {
      uint32_t c = g_local_h[b];
      if (c == 0u) continue;
      uint32_t val = base_hi | b;
      for (uint32_t j = 0u; j < c; j++) {
        buf1[out_pos++] = val;
      }
    }
    return buf1;
  }

  /* Prefix sums */
  uint32_t sum = 0u;
  for (uint32_t b = 0u; b < 256u; b++) {
    g_local_off[b] = sum;
    sum += g_local_h[b];
  }

  /* 1-pass 8-bit MSD scatter: buf0 -> buf1 */
  {
    vector signed int vneg_s = spu_splats(-(int)sub_shift);
    for (uint32_t i = 0u; i < nq; i++) {
      vector unsigned int v = vp[i];
      vector unsigned int d = spu_and(spu_rlmask(v, vneg_s), v255);
      uint32_t d0 = spu_extract(d, 0);
      uint32_t d1 = spu_extract(d, 1);
      uint32_t d2 = spu_extract(d, 2);
      uint32_t d3 = spu_extract(d, 3);
      buf1[g_local_off[d0]++] = spu_extract(v, 0);
      buf1[g_local_off[d1]++] = spu_extract(v, 1);
      buf1[g_local_off[d2]++] = spu_extract(v, 2);
      buf1[g_local_off[d3]++] = spu_extract(v, 3);
    }
    for (uint32_t i = nq << 2; i < sz; i++) {
      uint32_t v = buf0[i];
      uint32_t d = (v >> sub_shift) & 255u;
      buf1[g_local_off[d]++] = v;
    }
  }

  /* Sort each sub-bucket in-place inside buf1 using buf0 as aligned scratch */
  uint32_t tmp16[16] __attribute__((aligned(16)));
  uint32_t off = 0u;
  for (uint32_t b = 0u; b < 256u; b++) {
    uint32_t c = g_local_h[b];
    if (c <= 1u) {
      off += c;
      continue;
    }
    uint32_t *p = buf1 + off;
    if (c == 2u) {
      uint32_t x0 = p[0], x1 = p[1];
      p[0] = (x0 < x1) ? x0 : x1;
      p[1] = (x0 < x1) ? x1 : x0;
    } else if (c <= 4u) {
      for (uint32_t j = 0u; j < c; j++) tmp16[j] = p[j];
      for (uint32_t j = c; j < 4u; j++) tmp16[j] = 0xFFFFFFFFu;
      vec_u32_a *tv = (vec_u32_a *)tmp16;
      tv[0] = sort4_vec(tv[0]);
      for (uint32_t j = 0u; j < c; j++) p[j] = tmp16[j];
    } else if (c <= 8u) {
      for (uint32_t j = 0u; j < c; j++) tmp16[j] = p[j];
      for (uint32_t j = c; j < 8u; j++) tmp16[j] = 0xFFFFFFFFu;
      vec_u32_a *tv = (vec_u32_a *)tmp16;
      vector unsigned int v0 = tv[0], v1 = tv[1];
      sort8_vecs(&v0, &v1);
      tv[0] = v0; tv[1] = v1;
      for (uint32_t j = 0u; j < c; j++) p[j] = tmp16[j];
    } else if (c <= 16u) {
      for (uint32_t j = 0u; j < c; j++) tmp16[j] = p[j];
      for (uint32_t j = c; j < 16u; j++) tmp16[j] = 0xFFFFFFFFu;
      vec_u32_a *tv = (vec_u32_a *)tmp16;
      vector unsigned int v0 = tv[0], v1 = tv[1], v2 = tv[2], v3 = tv[3];
      sort16_vecs(&v0, &v1, &v2, &v3);
      tv[0] = v0; tv[1] = v1; tv[2] = v2; tv[3] = v3;
      for (uint32_t j = 0u; j < c; j++) p[j] = tmp16[j];
    } else if (c <= 8192u) {
      memcpy(buf0, p, c * 4u);
      uint32_t c_pad = (c + 15u) & ~15u;
      for (uint32_t j = c; j < c_pad; j++) buf0[j] = 0xFFFFFFFFu;
      uint32_t *res = simd_merge_sort(buf0, buf0 + 8192, c_pad);
      memcpy(p, res, c * 4u);
    } else {
      /* Rare skewed sub-bucket: 8192 < c <= 12280 -> check all-equal else in-place 16K bitonic */
      memcpy(buf0, p, c * 4u);
      uint32_t cmin = buf0[0], cmax = buf0[0];
      for (uint32_t j = 1u; j < c; j++) {
        uint32_t val = buf0[j];
        if (val < cmin) cmin = val;
        if (val > cmax) cmax = val;
      }
      if (cmin != cmax) {
        for (uint32_t j = c; j < 16384u; j++) buf0[j] = 0xFFFFFFFFu;
        simd_bitonic_sort_pow2((vec_u32_a *)buf0, 4096u);
        memcpy(p, buf0, c * 4u);
      }
    }
    off += c;
  }
  return buf1;
}

/* -------------------------------------------------------------------------
 * Phase 1: Double-Buffered Parallel Histogram + Min/Max
 * ------------------------------------------------------------------------- */
static void compute_hist_minmax(uint64_t src_ea, uint32_t my_off, uint32_t my_cnt,
                                uint32_t shift, int do_minmax,
                                uint32_t *out_min, uint32_t *out_max) {
  memset(ws.hist.h, 0, sizeof(ws.hist.h));
  uint32_t smin = 0xFFFFFFFFu;
  uint32_t smax = 0u;

  if (my_cnt == 0u) {
    memset(g_my_hist, 0, sizeof(g_my_hist));
    if (do_minmax) {
      *out_min = smin;
      *out_max = smax;
    }
    return;
  }

  vector unsigned int vmin = spu_splats(0xFFFFFFFFu);
  vector unsigned int vmax = spu_splats(0u);
  vector unsigned int vone = spu_splats(1u);
  vector unsigned int v255 = spu_splats(255u);
  vector signed int vneg_shift = spu_splats(-(int)shift);

  vector unsigned int *h0 = ws.hist.h[0];
  vector unsigned int *h1 = ws.hist.h[1];
  vector unsigned int *h2 = ws.hist.h[2];
  vector unsigned int *h3 = ws.hist.h[3];

  uint32_t cur_pos = my_off;
  uint32_t end_pos = my_off + my_cnt;
  uint32_t skip0 = cur_pos & 3u;
  uint32_t q_start = cur_pos & ~3u;
  uint32_t avail0 = IO_N - skip0;
  uint32_t cur_take = (end_pos - cur_pos < avail0) ? (end_pos - cur_pos) : avail0;
  uint32_t dma_e0 = (skip0 + cur_take + 3u) & ~3u;

  mfc_get(io_buf[0], src_ea + (uint64_t)q_start * 4ULL, dma_e0 * 4u, 2u, 0u, 0u);
  cur_pos += cur_take;

  uint32_t bidx = 0u;
  uint32_t cur_skip = skip0;

  while (cur_take > 0u) {
    uint32_t nidx = bidx ^ 1u;
    uint32_t next_take = 0u;
    if (cur_pos < end_pos) {
      next_take = (end_pos - cur_pos < IO_N) ? (end_pos - cur_pos) : IO_N;
      uint32_t dma_e = (next_take + 3u) & ~3u;
      mfc_get(io_buf[nidx], src_ea + (uint64_t)cur_pos * 4ULL, dma_e * 4u, 2u + nidx, 0u, 0u);
      cur_pos += next_take;
    }

    wait_tag(2u + bidx);

    uint32_t *ptr = io_buf[bidx] + cur_skip;
    uint32_t rem = cur_take;

    /* Leading unaligned elements (at most 3, first chunk only) */
    while (rem > 0u && (((uintptr_t)ptr) & 15u) != 0u) {
      uint32_t v = *ptr++;
      if (v < smin) smin = v;
      if (v > smax) smax = v;
      uint32_t d = (v >> shift) & 255u;
      h0[d] = spu_add(h0[d], vone);
      rem--;
    }

    /* Aligned 4-wide vector loop */
    uint32_t nq = rem >> 2;
    const vec_u32_a *vp = (const vec_u32_a *)ptr;
    if (do_minmax) {
      for (uint32_t i = 0u; i < nq; i++) {
        vector unsigned int v = vp[i];
        vmin = spu_sel(vmin, v, spu_cmpgt(vmin, v));
        vmax = spu_sel(vmax, v, spu_cmpgt(v, vmax));
        vector unsigned int d = spu_and(spu_rlmask(v, vneg_shift), v255);
        uint32_t d0 = spu_extract(d, 0);
        uint32_t d1 = spu_extract(d, 1);
        uint32_t d2 = spu_extract(d, 2);
        uint32_t d3 = spu_extract(d, 3);
        h0[d0] = spu_add(h0[d0], vone);
        h1[d1] = spu_add(h1[d1], vone);
        h2[d2] = spu_add(h2[d2], vone);
        h3[d3] = spu_add(h3[d3], vone);
      }
    } else {
      for (uint32_t i = 0u; i < nq; i++) {
        vector unsigned int v = vp[i];
        vector unsigned int d = spu_and(spu_rlmask(v, vneg_shift), v255);
        uint32_t d0 = spu_extract(d, 0);
        uint32_t d1 = spu_extract(d, 1);
        uint32_t d2 = spu_extract(d, 2);
        uint32_t d3 = spu_extract(d, 3);
        h0[d0] = spu_add(h0[d0], vone);
        h1[d1] = spu_add(h1[d1], vone);
        h2[d2] = spu_add(h2[d2], vone);
        h3[d3] = spu_add(h3[d3], vone);
      }
    }

    /* Trailing elements (at most 3, last chunk only) */
    ptr += (nq << 2);
    rem &= 3u;
    while (rem > 0u) {
      uint32_t v = *ptr++;
      if (v < smin) smin = v;
      if (v > smax) smax = v;
      uint32_t d = (v >> shift) & 255u;
      h0[d] = spu_add(h0[d], vone);
      rem--;
    }

    bidx = nidx;
    cur_skip = 0u;
    cur_take = next_take;
  }

  for (uint32_t b = 0u; b < 256u; b++) {
    g_my_hist[b] = spu_extract(h0[b], 0) + spu_extract(h1[b], 0)
                 + spu_extract(h2[b], 0) + spu_extract(h3[b], 0);
  }
  if (do_minmax) {
    for (int lane = 0; lane < 4; lane++) {
      uint32_t lo = spu_extract(vmin, lane);
      uint32_t hi = spu_extract(vmax, lane);
      if (lo < smin) smin = lo;
      if (hi > smax) smax = hi;
    }
    *out_min = smin;
    *out_max = smax;
  }
}

/* -------------------------------------------------------------------------
 * Phase 2: Double-Buffered 256-Way MSD Scatter (384B Write-Combining Pool)
 * ------------------------------------------------------------------------- */
static void flush_bucket(uint32_t d) {
  uint32_t *wp = ws.sc.wptr[d];
  uint32_t buf_idx = wp[2];
  uint32_t *base = ws.sc.pool[buf_idx];
  uint32_t is_lead = wp[3];
  uint64_t ea = ws.sc.dest_ea[d];

  uint32_t k = g_inflight_head;
  wait_tag(4u + k);
  uint32_t free_idx = g_inflight_buf[k];

  if (is_lead) {
    g_lead_buf[d][0] = base[0];
    g_lead_buf[d][1] = base[1];
    g_lead_buf[d][2] = base[2];
    g_lead_buf[d][3] = base[3];
    mfc_put((void *)(base + 4), ea + 16ULL, (WBUF_N - 4u) * 4u, 4u + k, 0u, 0u);
    wp[3] = 0u;
  } else {
    mfc_put((void *)base, ea, WBUF_N * 4u, 4u + k, 0u, 0u);
  }

  ws.sc.dest_ea[d] = ea + (uint64_t)(WBUF_N * 4u);
  g_inflight_buf[k] = buf_idx;
  g_inflight_head = (k + 1u) & 15u;

  uint32_t *nb = ws.sc.pool[free_idx];
  wp[0] = (uint32_t)(uintptr_t)nb;
  wp[1] = (uint32_t)(uintptr_t)(nb + WBUF_N);
  wp[2] = free_idx;
}

static inline void scatter_elem(uint32_t v, uint32_t d) {
  uint32_t *wp = ws.sc.wptr[d];
  uint32_t p = wp[0];
  *(uint32_t *)(uintptr_t)p = v;
  p += 4u;
  wp[0] = p;
  if (__builtin_expect(p == wp[1], 0)) {
    flush_bucket(d);
  }
}

static void scatter_pass(uint64_t src_ea, uint64_t dst_ea,
                         uint32_t my_off, uint32_t my_cnt, uint32_t shift) {
  for (uint32_t b = 0u; b < 256u; b++) {
    uint32_t L = g_my_slot_off[b];
    uint32_t L_rem = L & 3u;
    uint32_t *base = ws.sc.pool[b];
    ws.sc.wptr[b][0] = (uint32_t)(uintptr_t)(base + L_rem);
    ws.sc.wptr[b][1] = (uint32_t)(uintptr_t)(base + WBUF_N);
    ws.sc.wptr[b][2] = b;
    ws.sc.wptr[b][3] = (L_rem != 0u) ? 1u : 0u;
    ws.sc.dest_ea[b] = dst_ea + (uint64_t)(L & ~3u) * 4ULL;
  }
  for (uint32_t k = 0u; k < 16u; k++) {
    g_inflight_buf[k] = 256u + k;
  }
  g_inflight_head = 0u;

  if (my_cnt > 0u) {
    vector unsigned int v255 = spu_splats(255u);
    vector signed int vneg_shift = spu_splats(-(int)shift);

    uint32_t cur_pos = my_off;
    uint32_t end_pos = my_off + my_cnt;
    uint32_t skip0 = cur_pos & 3u;
    uint32_t q_start = cur_pos & ~3u;
    uint32_t avail0 = IO_N - skip0;
    uint32_t cur_take = (end_pos - cur_pos < avail0) ? (end_pos - cur_pos) : avail0;
    uint32_t dma_e0 = (skip0 + cur_take + 3u) & ~3u;

    mfc_get(io_buf[0], src_ea + (uint64_t)q_start * 4ULL, dma_e0 * 4u, 2u, 0u, 0u);
    cur_pos += cur_take;

    uint32_t bidx = 0u;
    uint32_t cur_skip = skip0;

    while (cur_take > 0u) {
      uint32_t nidx = bidx ^ 1u;
      uint32_t next_take = 0u;
      if (cur_pos < end_pos) {
        next_take = (end_pos - cur_pos < IO_N) ? (end_pos - cur_pos) : IO_N;
        uint32_t dma_e = (next_take + 3u) & ~3u;
        mfc_get(io_buf[nidx], src_ea + (uint64_t)cur_pos * 4ULL, dma_e * 4u, 2u + nidx, 0u, 0u);
        cur_pos += next_take;
      }

      wait_tag(2u + bidx);

      uint32_t *ptr = io_buf[bidx] + cur_skip;
      uint32_t rem = cur_take;

      while (rem > 0u && (((uintptr_t)ptr) & 15u) != 0u) {
        uint32_t v = *ptr++;
        scatter_elem(v, (v >> shift) & 255u);
        rem--;
      }

      uint32_t nq = rem >> 2;
      const vec_u32_a *vp = (const vec_u32_a *)ptr;
      for (uint32_t i = 0u; i < nq; i++) {
        vector unsigned int v = vp[i];
        vector unsigned int d = spu_and(spu_rlmask(v, vneg_shift), v255);
        scatter_elem(spu_extract(v, 0), spu_extract(d, 0));
        scatter_elem(spu_extract(v, 1), spu_extract(d, 1));
        scatter_elem(spu_extract(v, 2), spu_extract(d, 2));
        scatter_elem(spu_extract(v, 3), spu_extract(d, 3));
      }

      ptr += (nq << 2);
      rem &= 3u;
      while (rem > 0u) {
        uint32_t v = *ptr++;
        scatter_elem(v, (v >> shift) & 255u);
        rem--;
      }

      bidx = nidx;
      cur_skip = 0u;
      cur_take = next_take;
    }
  }

  /* Flush remaining elements in each non-empty bucket */
  for (uint32_t b = 0u; b < 256u; b++) {
    if (g_my_hist[b] == 0u) continue;
    uint32_t *wp = ws.sc.wptr[b];
    uint32_t buf_idx = wp[2];
    uint32_t *base = ws.sc.pool[buf_idx];
    uint32_t n_in = (wp[0] - (uint32_t)(uintptr_t)base) >> 2;
    uint32_t is_lead = wp[3];
    uint64_t ea = ws.sc.dest_ea[b];
    uint32_t start_e = 0u;

    if (is_lead) {
      g_lead_buf[b][0] = base[0];
      g_lead_buf[b][1] = base[1];
      g_lead_buf[b][2] = base[2];
      g_lead_buf[b][3] = base[3];
      if (n_in <= 4u) continue;
      start_e = 4u;
      ea += 16ULL;
    }

    uint32_t full_end = n_in & ~3u;
    if (full_end > start_e) {
      uint32_t k = g_inflight_head;
      wait_tag(4u + k);
      mfc_put((void *)(base + start_e), ea, (full_end - start_e) * 4u, 4u + k, 0u, 0u);
      g_inflight_buf[k] = buf_idx;
      g_inflight_head = (k + 1u) & 15u;
    }

    if ((n_in & 3u) != 0u) {
      g_trail_buf[b][0] = base[full_end];
      g_trail_buf[b][1] = base[full_end + 1u];
      g_trail_buf[b][2] = base[full_end + 2u];
      g_trail_buf[b][3] = base[full_end + 3u];
    }
  }
}

/* -------------------------------------------------------------------------
 * SPE 0 Partial-Quadword Stitcher (Race-Free, 100% 16-Byte Aligned)
 * ------------------------------------------------------------------------- */
typedef struct {
  uint64_t dst_ea;
  uint32_t cur_q;
  uint32_t cur_mask;
  uint32_t cur_val[4];
  uint32_t ring_idx;
} stitcher_t;

static void stitch_flush(stitcher_t *st) {
  if (st->cur_mask == 0u) return;
  uint64_t ea = st->dst_ea + (uint64_t)st->cur_q * 16ULL;
  if (st->cur_mask == 0xFu) {
    uint32_t k = st->ring_idx;
    wait_tag(4u + k);
    ws.st.ring[k][0] = st->cur_val[0];
    ws.st.ring[k][1] = st->cur_val[1];
    ws.st.ring[k][2] = st->cur_val[2];
    ws.st.ring[k][3] = st->cur_val[3];
    mfc_put((void *)ws.st.ring[k], ea, 16u, 4u + k, 0u, 0u);
    st->ring_idx = (k + 1u) & 15u;
  } else {
    mfc_get((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
    wait_tag(1u);
    for (uint32_t lane = 0u; lane < 4u; lane++) {
      if (st->cur_mask & (1u << lane)) {
        g_rmw_tmp[lane] = st->cur_val[lane];
      }
    }
    mfc_put((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
    wait_tag(1u);
  }
  st->cur_mask = 0u;
}

static inline void stitch_add(stitcher_t *st, uint32_t q, uint32_t lo_lane,
                              uint32_t hi_lane, const uint32_t src[4]) {
  if (q != st->cur_q) {
    if (st->cur_mask != 0u) stitch_flush(st);
    st->cur_q = q;
  }
  for (uint32_t lane = lo_lane; lane < hi_lane; lane++) {
    st->cur_val[lane] = src[lane];
    st->cur_mask |= (1u << lane);
  }
}

static inline void stitch_segment(stitcher_t *st, uint32_t L, uint32_t R,
                                  const uint32_t lead[4], const uint32_t trail[4]) {
  uint32_t L_q = L >> 2;
  uint32_t L_rem = L & 3u;
  uint32_t R_q = R >> 2;
  uint32_t R_rem = R & 3u;
  if (L_rem != 0u) {
    uint32_t last_q = (R - 1u) >> 2;
    if (L_q == last_q) {
      stitch_add(st, L_q, L_rem, ((R - 1u) & 3u) + 1u, lead);
      return;
    }
    stitch_add(st, L_q, L_rem, 4u, lead);
  }
  if (R_rem != 0u) {
    stitch_add(st, R_q, 0u, R_rem, trail);
  }
}

static void pull_all_lead_trail(const cb_ctrl_t *c) {
  memcpy(ws.st.lead[0], g_lead_buf, sizeof(g_lead_buf));
  memcpy(ws.st.trail[0], g_trail_buf, sizeof(g_trail_buf));
  uint32_t nspe = c->spe_count;
  for (uint32_t s = 1u; s < nspe; s++) {
    uint64_t l_ea = c->ea_ls[s] + (uint64_t)(uintptr_t)&g_lead_buf[0][0];
    uint64_t t_ea = c->ea_ls[s] + (uint64_t)(uintptr_t)&g_trail_buf[0][0];
    mfc_get((void *)ws.st.lead[s], l_ea, sizeof(g_lead_buf), 1u, 0u, 0u);
    mfc_get((void *)ws.st.trail[s], t_ea, sizeof(g_trail_buf), 1u, 0u, 0u);
  }
  if (nspe > 1u) wait_tag(1u);
}

static void stitch_scatter_spe0(const cb_ctrl_t *c, uint64_t dst_ea) {
  pull_all_lead_trail(c);
  stitcher_t st;
  st.dst_ea = dst_ea;
  st.cur_q = 0xFFFFFFFFu;
  st.cur_mask = 0u;
  st.ring_idx = 0u;

  uint32_t nspe = c->spe_count;
  for (uint32_t b = 0u; b < 256u; b++) {
    uint32_t L = g_bucket_off[b];
    for (uint32_t s = 0u; s < nspe; s++) {
      uint32_t cnt = g_all_slot_cnt[s][b];
      if (cnt == 0u) continue;
      uint32_t R = L + cnt;
      stitch_segment(&st, L, R, ws.st.lead[s][b], ws.st.trail[s][b]);
      L = R;
    }
  }
  stitch_flush(&st);
}

static void stitch_small_out_spe0(const cb_ctrl_t *c, uint64_t out_ea) {
  pull_all_lead_trail(c);
  stitcher_t st;
  st.dst_ea = out_ea;
  st.cur_q = 0xFFFFFFFFu;
  st.cur_mask = 0u;
  st.ring_idx = 0u;

  for (uint32_t b = 0u; b < 256u; b++) {
    uint32_t cnt = g_bucket_cnt[b];
    if (cnt == 0u || cnt > MAX_LOCAL) continue;
    uint32_t s = g_owner[b];
    uint32_t L = g_bucket_off[b];
    uint32_t R = L + cnt;
    stitch_segment(&st, L, R, ws.st.lead[s][b], ws.st.trail[s][b]);
  }
  stitch_flush(&st);
}

/* -------------------------------------------------------------------------
 * Parallel Direct Fills to ea_out (All-Equal & 8-Bit Histogram Fill)
 * ------------------------------------------------------------------------- */
static void parallel_fill_equal(const cb_ctrl_t *c, uint32_t off, uint32_t sz, uint32_t val) {
  uint32_t me = c->spe_index;
  uint32_t nspe = c->spe_count;
  uint64_t out_ea = c->ea_out[0];

  vec_u32_a *vp = (vec_u32_a *)io_buf[0];
  vector unsigned int vval = spu_splats((unsigned int)val);
  for (uint32_t i = 0u; i < (IO_N >> 2); i++) vp[i] = vval;

  uint32_t end = off + sz;
  uint32_t L_aln = (off + 3u) & ~3u;
  uint32_t R_aln = end & ~3u;
  if (R_aln > L_aln) {
    uint32_t nq = (R_aln - L_aln) >> 2;
    uint64_t qb, qc;
    cb_slice(nq, me, nspe, &qb, &qc);
    uint32_t pos = L_aln + ((uint32_t)qb << 2);
    uint32_t rem = (uint32_t)qc << 2;
    while (rem > 0u) {
      uint32_t chunk = rem > IO_N ? IO_N : rem;
      mfc_put((void *)io_buf[0], out_ea + (uint64_t)pos * 4ULL, chunk * 4u, 2u, 0u, 0u);
      pos += chunk;
      rem -= chunk;
    }
  }

  spe_barrier(c);
  if (me == 0u) {
    if (off & 3u) {
      uint64_t ea = out_ea + (uint64_t)(off & ~3u) * 4ULL;
      mfc_get((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
      wait_tag(1u);
      for (uint32_t lane = off & 3u; lane < 4u; lane++) g_rmw_tmp[lane] = val;
      mfc_put((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
      wait_tag(1u);
    }
    if (end & 3u) {
      uint64_t ea = out_ea + (uint64_t)R_aln * 4ULL;
      mfc_get((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
      wait_tag(1u);
      for (uint32_t lane = 0u; lane < (end & 3u); lane++) g_rmw_tmp[lane] = val;
      mfc_put((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
      wait_tag(1u);
    }
  }
  spe_barrier(c);
}

static uint32_t hist_val_at(uint32_t idx, uint32_t base_hi) {
  for (uint32_t b = 0u; b < 256u; b++) {
    uint32_t cnt = g_bucket_cnt[b];
    if (cnt > 0u && idx >= g_bucket_off[b] && idx < g_bucket_off[b] + cnt) {
      return base_hi | b;
    }
  }
  return base_hi;
}

static void parallel_fill_hist(const cb_ctrl_t *c, uint32_t off, uint32_t sz, uint32_t base_hi) {
  uint32_t me = c->spe_index;
  uint32_t nspe = c->spe_count;
  uint64_t out_ea = c->ea_out[0];

  uint32_t end = off + sz;
  uint32_t L_aln = (off + 3u) & ~3u;
  uint32_t R_aln = end & ~3u;

  if (R_aln > L_aln) {
    uint32_t nq = (R_aln - L_aln) >> 2;
    uint64_t qb, qc;
    cb_slice(nq, me, nspe, &qb, &qc);
    uint32_t pos = L_aln + ((uint32_t)qb << 2);
    uint32_t my_end = pos + ((uint32_t)qc << 2);

    uint32_t b = 0u;
    while (b < 255u && g_bucket_off[b] + g_bucket_cnt[b] <= pos) b++;

    uint32_t bidx = 0u;
    while (pos < my_end) {
      uint32_t chunk = (my_end - pos > IO_N) ? IO_N : (my_end - pos);
      wait_tag(2u + bidx);
      uint32_t *dst = io_buf[bidx];
      uint32_t filled = 0u;
      while (filled < chunk) {
        while (g_bucket_off[b] + g_bucket_cnt[b] <= pos + filled) b++;
        uint32_t avail = g_bucket_off[b] + g_bucket_cnt[b] - (pos + filled);
        uint32_t take = (chunk - filled < avail) ? (chunk - filled) : avail;
        uint32_t val = base_hi | b;
        for (uint32_t j = 0u; j < take; j++) dst[filled + j] = val;
        filled += take;
      }
      mfc_put((void *)dst, out_ea + (uint64_t)pos * 4ULL, chunk * 4u, 2u + bidx, 0u, 0u);
      pos += chunk;
      bidx ^= 1u;
    }
  }

  spe_barrier(c);
  if (me == 0u) {
    if (off & 3u) {
      uint64_t ea = out_ea + (uint64_t)(off & ~3u) * 4ULL;
      mfc_get((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
      wait_tag(1u);
      uint32_t base_idx = off & ~3u;
      for (uint32_t lane = off & 3u; lane < 4u; lane++) {
        g_rmw_tmp[lane] = hist_val_at(base_idx + lane, base_hi);
      }
      mfc_put((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
      wait_tag(1u);
    }
    if (end & 3u) {
      uint64_t ea = out_ea + (uint64_t)R_aln * 4ULL;
      mfc_get((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
      wait_tag(1u);
      for (uint32_t lane = 0u; lane < (end & 3u); lane++) {
        g_rmw_tmp[lane] = hist_val_at(R_aln + lane, base_hi);
      }
      mfc_put((void *)g_rmw_tmp, ea, 16u, 1u, 0u, 0u);
      wait_tag(1u);
    }
  }
  spe_barrier(c);
}

/* -------------------------------------------------------------------------
 * SPE 0 Prefix Sum & Broadcast Helper
 * ------------------------------------------------------------------------- */
static void spe0_compute_and_broadcast_offsets(const cb_ctrl_t *c, uint32_t base_off,
                                               uint32_t gmin, uint32_t gmax,
                                               uint32_t shift, uint32_t mode) {
  uint32_t nspe = c->spe_count;
  uint32_t cur = base_off;
  uint32_t per_spe_off[CB_MAX_SPE][256] __attribute__((aligned(16)));

  for (uint32_t b = 0u; b < 256u; b++) {
    g_bucket_off[b] = cur;
    uint32_t bsum = 0u;
    for (uint32_t s = 0u; s < nspe; s++) {
      per_spe_off[s][b] = cur + bsum;
      bsum += g_all_slot_cnt[s][b];
    }
    g_bucket_cnt[b] = bsum;
    cur += bsum;
  }
  memcpy(g_my_slot_off, per_spe_off[0], sizeof(g_my_slot_off));

  g_global_info[0] = gmin;
  g_global_info[1] = gmax;
  g_global_info[2] = shift;
  g_global_info[3] = mode;

  for (uint32_t s = 1u; s < nspe; s++) {
    mfc_put((void *)g_global_info,
            c->ea_ls[s] + (uint64_t)(uintptr_t)&g_global_info[0], 16u, 1u, 0u, 0u);
    mfc_put((void *)g_bucket_off,
            c->ea_ls[s] + (uint64_t)(uintptr_t)&g_bucket_off[0], sizeof(g_bucket_off), 1u, 0u, 0u);
    mfc_put((void *)g_bucket_cnt,
            c->ea_ls[s] + (uint64_t)(uintptr_t)&g_bucket_cnt[0], sizeof(g_bucket_cnt), 1u, 0u, 0u);
    mfc_put((void *)per_spe_off[s],
            c->ea_ls[s] + (uint64_t)(uintptr_t)&g_my_slot_off[0], sizeof(g_my_slot_off), 1u, 0u, 0u);
  }
  if (nspe > 1u) wait_tag(1u);
}

/* -------------------------------------------------------------------------
 * Kernel Entry Point
 * ------------------------------------------------------------------------- */
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t n64 = c->n;
  if (n64 == 0ULL) return 0;

  uint32_t n = (uint32_t)n64;
  uint32_t me = c->spe_index;
  uint32_t nspe = c->spe_count;
  if (nspe == 0u) return 0;

  /* Fast path for small inputs fitting directly in Local Store */
  if (n <= MAX_LOCAL) {
    if (me == 0u) {
      uint32_t n_pad = (n + 3u) & ~3u;
      dma_get_large(ws.loc.buf0, c->ea_in[0], n_pad * 4u, 1u);
      wait_tag(1u);
      uint32_t *res = local_sort(ws.loc.buf0, ws.loc.buf1, n, 32u);
      dma_put_large(res, c->ea_out[0], n_pad * 4u, 1u);
      wait_tag(1u);
    }
    return 0;
  }

  /* Set up ping-pong scratch buffers within [ea_scratch, ea_scratch + scratch_bytes) */
  uint64_t n_pad_bytes = (uint64_t)((n + 3u) & ~3u) * 4ULL;
  uint64_t scratch0, scratch1;
  if (2ULL * n_pad_bytes + 256ULL <= c->scratch_bytes) {
    scratch0 = (c->ea_scratch + 127ULL) & ~127ULL;
    scratch1 = (scratch0 + n_pad_bytes + 127ULL) & ~127ULL;
  } else {
    scratch0 = c->ea_scratch;
    scratch1 = scratch0 + n_pad_bytes;
  }

  uint32_t sp = 0u;
  g_big_stack[sp].off = 0u;
  g_big_stack[sp].sz = n;
  g_big_stack[sp].guess_shift = 24u;
  g_big_stack[sp].src_id = 0u;
  sp++;

  while (sp > 0u) {
    big_task_t t = g_big_stack[--sp];
    uint64_t src_ea, dst_ea;
    uint32_t next_src_id;
    if (t.src_id == 0u) {
      src_ea = c->ea_in[0];
      dst_ea = scratch0;
      next_src_id = 1u;
    } else if (t.src_id == 1u) {
      src_ea = scratch0;
      dst_ea = scratch1;
      next_src_id = 2u;
    } else {
      src_ea = scratch1;
      dst_ea = scratch0;
      next_src_id = 1u;
    }

    uint32_t my_off, my_cnt;
    slice_aligned(t.off, t.sz, me, nspe, &my_off, &my_cnt);

    /* Phase 1: Histogram at guess_shift + min/max */
    uint32_t lmin, lmax;
    compute_hist_minmax(src_ea, my_off, my_cnt, t.guess_shift, 1, &lmin, &lmax);
    g_comm_minmax[me][0] = lmin;
    g_comm_minmax[me][1] = lmax;

    if (me != 0u) {
      mfc_put((void *)g_my_hist,
              c->ea_ls[0] + (uint64_t)(uintptr_t)&g_all_slot_cnt[me][0],
              sizeof(g_my_hist), 1u, 0u, 0u);
      mfc_put((void *)g_comm_minmax[me],
              c->ea_ls[0] + (uint64_t)(uintptr_t)&g_comm_minmax[me][0],
              16u, 1u, 0u, 0u);
    } else {
      memcpy(g_all_slot_cnt[0], g_my_hist, sizeof(g_my_hist));
    }

    spe_barrier(c);

    if (me == 0u) {
      uint32_t gmin = g_comm_minmax[0][0];
      uint32_t gmax = g_comm_minmax[0][1];
      for (uint32_t s = 1u; s < nspe; s++) {
        if (g_comm_minmax[s][0] < gmin) gmin = g_comm_minmax[s][0];
        if (g_comm_minmax[s][1] > gmax) gmax = g_comm_minmax[s][1];
      }
      uint32_t xor_mask = gmin ^ gmax;
      if (xor_mask == 0u) {
        g_global_info[0] = gmin;
        g_global_info[1] = gmax;
        g_global_info[2] = 0u;
        g_global_info[3] = MODE_ALL_EQUAL;
        for (uint32_t s = 1u; s < nspe; s++) {
          mfc_put((void *)g_global_info,
                  c->ea_ls[s] + (uint64_t)(uintptr_t)&g_global_info[0], 16u, 1u, 0u, 0u);
        }
        if (nspe > 1u) wait_tag(1u);
      } else {
        uint32_t msb = 31u - (uint32_t)__builtin_clz((unsigned int)xor_mask);
        uint32_t ideal_shift = (msb >= 7u) ? (msb - 7u) : 0u;
        int reuse = 0;
        if (t.guess_shift == ideal_shift) {
          reuse = 1;
        } else if (t.guess_shift <= msb && msb <= t.guess_shift + 7u) {
          uint32_t bits = msb - t.guess_shift + 1u;
          if ((t.sz >> bits) <= (MAX_LOCAL >> 1)) {
            reuse = 1;
          }
        }
        if (reuse) {
          uint32_t mode = (t.guess_shift == 0u) ? MODE_FILL_HIST : MODE_SCATTER;
          spe0_compute_and_broadcast_offsets(c, t.off, gmin, gmax, t.guess_shift, mode);
        } else {
          g_global_info[0] = gmin;
          g_global_info[1] = gmax;
          g_global_info[2] = ideal_shift;
          g_global_info[3] = MODE_REHIST;
          for (uint32_t s = 1u; s < nspe; s++) {
            mfc_put((void *)g_global_info,
                    c->ea_ls[s] + (uint64_t)(uintptr_t)&g_global_info[0], 16u, 1u, 0u, 0u);
          }
          if (nspe > 1u) wait_tag(1u);
        }
      }
    }

    spe_barrier(c);

    uint32_t gmin  = g_global_info[0];
    uint32_t gmax  = g_global_info[1];
    uint32_t shift = g_global_info[2];
    uint32_t mode  = g_global_info[3];

    if (mode == MODE_ALL_EQUAL) {
      parallel_fill_equal(c, t.off, t.sz, gmin);
      continue;
    }

    if (mode == MODE_REHIST) {
      compute_hist_minmax(src_ea, my_off, my_cnt, shift, 0, &lmin, &lmax);
      if (me != 0u) {
        mfc_put((void *)g_my_hist,
                c->ea_ls[0] + (uint64_t)(uintptr_t)&g_all_slot_cnt[me][0],
                sizeof(g_my_hist), 1u, 0u, 0u);
      } else {
        memcpy(g_all_slot_cnt[0], g_my_hist, sizeof(g_my_hist));
      }
      spe_barrier(c);
      if (me == 0u) {
        uint32_t next_mode = (shift == 0u) ? MODE_FILL_HIST : MODE_SCATTER;
        spe0_compute_and_broadcast_offsets(c, t.off, gmin, gmax, shift, next_mode);
      }
      spe_barrier(c);
      mode = g_global_info[3];
    }

    if (mode == MODE_FILL_HIST) {
      parallel_fill_hist(c, t.off, t.sz, gmin & ~0xFFu);
      continue;
    }

    /* Phase 2: Parallel 256-way MSD Scatter (src_ea -> dst_ea) */
    scatter_pass(src_ea, dst_ea, my_off, my_cnt, shift);
    spe_barrier(c);
    if (me == 0u) {
      stitch_scatter_spe0(c, dst_ea);
    }
    spe_barrier(c);

    /* Phase 3: Parallel Local Sort of Small Buckets -> ea_out */
    uint32_t spe_load[CB_MAX_SPE];
    for (uint32_t s = 0u; s < nspe; s++) spe_load[s] = 0u;
    uint32_t any_small = 0u;
    for (uint32_t b = 0u; b < 256u; b++) {
      uint32_t cnt = g_bucket_cnt[b];
      if (cnt == 0u || cnt > MAX_LOCAL) continue;
      any_small = 1u;
      uint32_t best = 0u;
      uint32_t best_load = spe_load[0];
      for (uint32_t s = 1u; s < nspe; s++) {
        if (spe_load[s] < best_load) {
          best_load = spe_load[s];
          best = s;
        }
      }
      g_owner[b] = (uint8_t)best;
      spe_load[best] += cnt + 256u;
    }

    if (any_small) {
      uint64_t out_ea = c->ea_out[0];
      for (uint32_t b = 0u; b < 256u; b++) {
        uint32_t cnt = g_bucket_cnt[b];
        if (cnt == 0u || cnt > MAX_LOCAL || g_owner[b] != me) continue;

        uint32_t L = g_bucket_off[b];
        uint32_t L_rem = L & 3u;
        uint32_t read_elems = (L_rem + cnt + 3u) & ~3u;

        dma_get_large(ws.loc.buf0, dst_ea + (uint64_t)(L & ~3u) * 4ULL, read_elems * 4u, 1u);
        wait_tag(1u);
        if (L_rem != 0u) {
          memmove(ws.loc.buf0, ws.loc.buf0 + L_rem, cnt * 4u);
        }

        uint32_t *res = local_sort(ws.loc.buf0, ws.loc.buf1, cnt, shift);

        if (L_rem != 0u) {
          memmove(res + L_rem, res, cnt * 4u);
        }

        uint32_t total = L_rem + cnt;
        uint32_t start_e = 0u;
        uint64_t ea = out_ea + (uint64_t)(L & ~3u) * 4ULL;

        if (L_rem != 0u) {
          g_lead_buf[b][0] = res[0];
          g_lead_buf[b][1] = res[1];
          g_lead_buf[b][2] = res[2];
          g_lead_buf[b][3] = res[3];
          if (total <= 4u) continue;
          start_e = 4u;
          ea += 16ULL;
        }

        uint32_t full_end = total & ~3u;
        if (full_end > start_e) {
          dma_put_large(res + start_e, ea, (full_end - start_e) * 4u, 1u);
          wait_tag(1u);
        }

        if ((total & 3u) != 0u) {
          g_trail_buf[b][0] = res[full_end];
          g_trail_buf[b][1] = res[full_end + 1u];
          g_trail_buf[b][2] = res[full_end + 2u];
          g_trail_buf[b][3] = res[full_end + 3u];
        }
      }

      spe_barrier(c);
      if (me == 0u) {
        stitch_small_out_spe0(c, out_ea);
      }
      spe_barrier(c);
    }

    /* Push oversized buckets (> MAX_LOCAL) onto DFS stack */
    uint32_t next_guess = (shift >= 8u) ? (shift - 8u) : 0u;
    for (int bi = 255; bi >= 0; bi--) {
      uint32_t b = (uint32_t)bi;
      uint32_t cnt = g_bucket_cnt[b];
      if (cnt > MAX_LOCAL) {
        g_big_stack[sp].off = g_bucket_off[b];
        g_big_stack[sp].sz = cnt;
        g_big_stack[sp].guess_shift = next_guess;
        g_big_stack[sp].src_id = next_src_id;
        sp++;
      }
    }
  }

  return 0;
}
