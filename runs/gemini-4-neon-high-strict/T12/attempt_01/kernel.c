#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

_Static_assert(sizeof(mfc_list_element_t) == 8, "mfc_list_element_t must be 8 bytes");

#define TAG_BASE 2u

typedef union {
  mfc_list_element_t el[128];
  vec_uint4 vec[64];
} dma_list_t;

/* 2 x 64 KiB (128x128 float) double-buffered in-place tiles = 128 KiB BSS */
static vec_float4 tile_buf[2][128u * 32u] __attribute__((aligned(128)));
static dma_list_t list_get[2] __attribute__((aligned(128)));
static dma_list_t list_put[2] __attribute__((aligned(128)));

static inline void compiler_barrier(void) {
  __asm__ volatile("" ::: "memory");
}

typedef struct {
  uint32_t nt;
  uint32_t tile;
  uint32_t split_pen;
  uint32_t last_sz;
} dim_plan_t;

typedef struct {
  uint32_t i0;
  uint32_t j0;
  uint32_t bh;
  uint32_t bw;
} tile_info_t;

static inline dim_plan_t make_dim_plan(uint32_t len, uint32_t tile) {
  dim_plan_t p;
  p.tile = tile;
  if (len <= tile) {
    p.nt = (len > 0u) ? 1u : 0u;
    p.split_pen = len;
    p.last_sz = len;
    return p;
  }
  uint32_t full = len / tile;
  uint32_t rem = len - full * tile;
  if (rem == 0u) {
    p.nt = full;
    p.split_pen = tile;
    p.last_sz = tile;
  } else if (rem >= (tile >> 1)) {
    p.nt = full + 1u;
    p.split_pen = tile;
    p.last_sz = rem;
  } else {
    /* Split (tile + rem) into (tile/2) and (tile/2 + rem) to avoid narrow tail DMAs */
    p.nt = full + 1u;
    p.split_pen = tile >> 1;
    p.last_sz = (tile >> 1) + rem;
  }
  return p;
}

static inline void dim_tile_range(const dim_plan_t *p, uint32_t t,
                                  uint32_t *off, uint32_t *sz) {
  if (t + 2u < p->nt) {
    *off = t * p->tile;
    *sz = p->tile;
  } else if (t + 2u == p->nt) {
    *off = t * p->tile;
    *sz = p->split_pen;
  } else if (p->nt == 1u) {
    *off = 0u;
    *sz = p->last_sz;
  } else {
    *off = (p->nt - 2u) * p->tile + p->split_pen;
    *sz = p->last_sz;
  }
}

/*
 * Skewed diagonal bijection over [0, nr) x [0, nc):
 * Ensures simultaneous DMAs across all SPEs and both double-buffer slots hit
 * distinct XDR DRAM banks/channels on both reads (A) and writes (out).
 */
static inline tile_info_t get_tile_info(uint32_t idx,
                                        const dim_plan_t *rp,
                                        const dim_plan_t *cp) {
  uint32_t nr = rp->nt;
  uint32_t nc = cp->nt;
  uint32_t r = idx % nr;
  uint32_t d = idx / nr;
  uint32_t ti = (r + d) % nr;
  uint32_t tj = (ti + d) % nc;
  tile_info_t info;
  dim_tile_range(rp, ti, &info.i0, &info.bh);
  dim_tile_range(cp, tj, &info.j0, &info.bw);
  return info;
}

static inline void build_dma_list(dma_list_t *list_buf,
                                  uint64_t ea_start,
                                  uint32_t row_bytes,
                                  uint32_t stride_bytes,
                                  uint32_t num_rows) {
  uint32_t eal0 = (uint32_t)ea_start;
  uint32_t eal1 = eal0 + stride_bytes;
  uint32_t stride2 = stride_bytes << 1;
  vec_uint4 cur = { row_bytes, eal0, row_bytes, eal1 };
  vec_uint4 step = { 0u, stride2, 0u, stride2 };
  vec_uint4 * __restrict__ vlist = list_buf->vec;
  uint32_t nvec = num_rows >> 1;
  for (uint32_t k = 0u; k < nvec; ++k) {
    vlist[k] = cur;
    cur = spu_add(cur, step);
  }
}

static inline void issue_tile_get(vec_float4 *buf,
                                  dma_list_t *list_buf,
                                  uint64_t ea_in,
                                  uint64_t n,
                                  const tile_info_t *info,
                                  uint32_t tag,
                                  int fenced) {
  uint64_t row_stride = n << 2;
  uint64_t ea_start = ea_in + (((uint64_t)info->i0 * n + (uint64_t)info->j0) << 2);
  uint32_t row_bytes = info->bw << 2;
  uint32_t bh = info->bh;
  uint64_t ea_end = ea_start + (uint64_t)(bh - 1u) * row_stride + (uint64_t)(row_bytes - 1u);

  if (__builtin_expect((ea_start >> 32) == (ea_end >> 32), 1)) {
    build_dma_list(list_buf, ea_start, row_bytes, (uint32_t)row_stride, bh);
    compiler_barrier();
    if (fenced) {
      mfc_getlf((void *)buf, ea_start, (void *)list_buf->el, bh << 3, tag, 0u, 0u);
    } else {
      mfc_getl((void *)buf, ea_start, (void *)list_buf->el, bh << 3, tag, 0u, 0u);
    }
  } else {
    if (fenced) {
      mfc_write_tag_mask(1u << tag);
      mfc_read_tag_status_all();
    }
    compiler_barrier();
    unsigned char *dst = (unsigned char *)buf;
    uint64_t ea = ea_start;
    for (uint32_t k = 0u; k < bh; ++k) {
      mfc_get(dst, ea, row_bytes, tag, 0u, 0u);
      dst += row_bytes;
      ea += row_stride;
    }
  }
}

static inline void issue_tile_put(vec_float4 *buf,
                                  dma_list_t *list_buf,
                                  uint64_t ea_out,
                                  uint64_t m,
                                  const tile_info_t *info,
                                  uint32_t tag) {
  uint64_t row_stride = m << 2;
  uint64_t ea_start = ea_out + (((uint64_t)info->j0 * m + (uint64_t)info->i0) << 2);
  uint32_t row_bytes = info->bh << 2;
  uint32_t bw = info->bw;
  uint64_t ea_end = ea_start + (uint64_t)(bw - 1u) * row_stride + (uint64_t)(row_bytes - 1u);

  if (__builtin_expect((ea_start >> 32) == (ea_end >> 32), 1)) {
    build_dma_list(list_buf, ea_start, row_bytes, (uint32_t)row_stride, bw);
    compiler_barrier();
    mfc_putl((void *)buf, ea_start, (void *)list_buf->el, bw << 3, tag, 0u, 0u);
  } else {
    compiler_barrier();
    unsigned char *src = (unsigned char *)buf;
    uint64_t ea = ea_start;
    for (uint32_t k = 0u; k < bw; ++k) {
      mfc_put(src, ea, row_bytes, tag, 0u, 0u);
      src += row_bytes;
      ea += row_stride;
    }
  }
}

/*
 * In-place block transpose using 6 odd-pipe shufb + 2 even-pipe selb per 4x4 block.
 * Dual-issues selb on the even pipe alongside shufb/lqd/stqd on the odd pipe.
 */
static inline __attribute__((always_inline)) void
transpose_nb_inplace(vec_float4 * __restrict__ vbuf, uint32_t nb, uint32_t vstride) {
  const vec_uchar16 p_hi_w = {
    0x00,0x01,0x02,0x03, 0x10,0x11,0x12,0x13,
    0x04,0x05,0x06,0x07, 0x14,0x15,0x16,0x17
  };
  const vec_uchar16 p_lo_w = {
    0x08,0x09,0x0A,0x0B, 0x18,0x19,0x1A,0x1B,
    0x0C,0x0D,0x0E,0x0F, 0x1C,0x1D,0x1E,0x1F
  };
  const vec_uchar16 p_hi_w_swap = {
    0x04,0x05,0x06,0x07, 0x14,0x15,0x16,0x17,
    0x00,0x01,0x02,0x03, 0x10,0x11,0x12,0x13
  };
  const vec_uchar16 p_lo_w_swap = {
    0x0C,0x0D,0x0E,0x0F, 0x1C,0x1D,0x1E,0x1F,
    0x08,0x09,0x0A,0x0B, 0x18,0x19,0x1A,0x1B
  };
  const vec_uchar16 p_swap_d = {
    0x08,0x09,0x0A,0x0B, 0x0C,0x0D,0x0E,0x0F,
    0x10,0x11,0x12,0x13, 0x14,0x15,0x16,0x17
  };
  const vec_uint4 mask_lo64 = {
    0u, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu
  };

  const uint32_t s1 = vstride;
  const uint32_t s2 = vstride * 2u;
  const uint32_t s3 = vstride * 3u;
  const uint32_t s4 = vstride * 4u;

  for (uint32_t br = 0u; br < nb; ++br) {
    vec_float4 *pd = vbuf + br * s4 + br;
    {
      vec_float4 a0 = pd[0];
      vec_float4 a1 = pd[s1];
      vec_float4 a2 = pd[s2];
      vec_float4 a3 = pd[s3];

      vec_float4 t0 = spu_shuffle(a0, a1, p_hi_w);
      vec_float4 t1 = spu_shuffle(a0, a1, p_lo_w);
      vec_float4 t2 = spu_shuffle(a2, a3, p_hi_w_swap);
      vec_float4 t3 = spu_shuffle(a2, a3, p_lo_w_swap);

      pd[0]  = spu_sel(t0, t2, mask_lo64);
      pd[s1] = spu_shuffle(t0, t2, p_swap_d);
      pd[s2] = spu_sel(t1, t3, mask_lo64);
      pd[s3] = spu_shuffle(t1, t3, p_swap_d);
    }

    vec_float4 *pa = pd + 1;
    vec_float4 *pb = pd + s4;
    for (uint32_t bc = br + 1u; bc < nb; ++bc, pa += 1, pb += s4) {
      vec_float4 a0 = pa[0];
      vec_float4 a1 = pa[s1];
      vec_float4 a2 = pa[s2];
      vec_float4 a3 = pa[s3];

      vec_float4 b0 = pb[0];
      vec_float4 b1 = pb[s1];
      vec_float4 b2 = pb[s2];
      vec_float4 b3 = pb[s3];

      vec_float4 ta0 = spu_shuffle(a0, a1, p_hi_w);
      vec_float4 ta1 = spu_shuffle(a0, a1, p_lo_w);
      vec_float4 ta2 = spu_shuffle(a2, a3, p_hi_w_swap);
      vec_float4 ta3 = spu_shuffle(a2, a3, p_lo_w_swap);

      vec_float4 tb0 = spu_shuffle(b0, b1, p_hi_w);
      vec_float4 tb1 = spu_shuffle(b0, b1, p_lo_w);
      vec_float4 tb2 = spu_shuffle(b2, b3, p_hi_w_swap);
      vec_float4 tb3 = spu_shuffle(b2, b3, p_lo_w_swap);

      vec_float4 oa0 = spu_sel(ta0, ta2, mask_lo64);
      vec_float4 oa1 = spu_shuffle(ta0, ta2, p_swap_d);
      vec_float4 oa2 = spu_sel(ta1, ta3, mask_lo64);
      vec_float4 oa3 = spu_shuffle(ta1, ta3, p_swap_d);

      vec_float4 ob0 = spu_sel(tb0, tb2, mask_lo64);
      vec_float4 ob1 = spu_shuffle(tb0, tb2, p_swap_d);
      vec_float4 ob2 = spu_sel(tb1, tb3, mask_lo64);
      vec_float4 ob3 = spu_shuffle(tb1, tb3, p_swap_d);

      pb[0]  = oa0;
      pb[s1] = oa1;
      pb[s2] = oa2;
      pb[s3] = oa3;

      pa[0]  = ob0;
      pa[s1] = ob1;
      pa[s2] = ob2;
      pa[s3] = ob3;
    }
  }
}

static __attribute__((noinline)) void
transpose_128x128_inplace(vec_float4 * __restrict__ vbuf) {
  transpose_nb_inplace(vbuf, 32u, 32u);
}

static __attribute__((noinline)) void
transpose_64x64_inplace(vec_float4 * __restrict__ vbuf) {
  transpose_nb_inplace(vbuf, 16u, 16u);
}

static __attribute__((noinline)) void
transpose_general_inplace(vec_float4 * __restrict__ vbuf, uint32_t bh, uint32_t bw) {
  uint32_t use64 = (bh <= 64u && bw <= 64u);
  uint32_t vstride = use64 ? 16u : 32u;
  uint32_t vw = bw >> 2;
  uint32_t vh = bh >> 2;

  /* Unpack rows from stride vw to fixed stride vstride (descending, overlap-safe) */
  if (vw < vstride) {
    for (uint32_t r = bh - 1u; r > 0u; --r) {
      vec_float4 *src = vbuf + r * vw;
      vec_float4 *dst = vbuf + r * vstride;
      for (uint32_t c = vw; c-- > 0u; ) {
        dst[c] = src[c];
      }
    }
  }

  uint32_t nb = ((bh > bw) ? bh : bw) >> 2;
  if (use64) {
    transpose_nb_inplace(vbuf, nb, 16u);
  } else {
    transpose_nb_inplace(vbuf, nb, 32u);
  }

  /* Pack rows from fixed stride vstride to stride vh (ascending, overlap-safe) */
  if (vh < vstride) {
    for (uint32_t j = 1u; j < bw; ++j) {
      vec_float4 *src = vbuf + j * vstride;
      vec_float4 *dst = vbuf + j * vh;
      for (uint32_t c = 0u; c < vh; ++c) {
        dst[c] = src[c];
      }
    }
  }
}

static inline void transpose_tile_inplace(vec_float4 *vbuf, uint32_t bh, uint32_t bw) {
  if (__builtin_expect(bh == 128u && bw == 128u, 1)) {
    transpose_128x128_inplace(vbuf);
  } else if (bh == 64u && bw == 64u) {
    transpose_64x64_inplace(vbuf);
  } else {
    transpose_general_inplace(vbuf, bh, bw);
  }
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t m64 = c->m;
  uint64_t n64 = c->n;
  uint32_t spe = c->spe_index;
  uint32_t nspe = c->spe_count;

  if (m64 == 0ull || n64 == 0ull || nspe == 0u || spe >= nspe) {
    return 0;
  }

  uint32_t m = (uint32_t)m64;
  uint32_t n = (uint32_t)n64;
  uint64_t ea_in = c->ea_in[0];
  uint64_t ea_out = c->ea_out[0];

  /* Prefer 128x128 tiles (512-byte cache-line bursts); drop to 64x64 if few tiles imbalance SPEs */
  dim_plan_t rp = make_dim_plan(m, 128u);
  dim_plan_t cp = make_dim_plan(n, 128u);
  uint32_t total = rp.nt * cp.nt;
  if (nspe > 1u && total < 6u * nspe && (total % nspe) != 0u) {
    rp = make_dim_plan(m, 64u);
    cp = make_dim_plan(n, 64u);
    total = rp.nt * cp.nt;
  }

  if (spe >= total) {
    return 0;
  }

  uint32_t my_count = (total - 1u - spe) / nspe + 1u;
  tile_info_t cur_info[2];

  /* Prime double-buffered pipeline with first 1 or 2 tiles */
  cur_info[0] = get_tile_info(spe, &rp, &cp);
  issue_tile_get(tile_buf[0], &list_get[0], ea_in, n64, &cur_info[0], TAG_BASE + 0u, 0);

  if (my_count >= 2u) {
    cur_info[1] = get_tile_info(spe + nspe, &rp, &cp);
    issue_tile_get(tile_buf[1], &list_get[1], ea_in, n64, &cur_info[1], TAG_BASE + 1u, 0);
  }

  for (uint32_t t = 0u; t < my_count; ++t) {
    uint32_t slot = t & 1u;
    uint32_t tag = TAG_BASE + slot;

    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
    compiler_barrier();

    transpose_tile_inplace(tile_buf[slot], cur_info[slot].bh, cur_info[slot].bw);

    issue_tile_put(tile_buf[slot], &list_put[slot], ea_out, m64, &cur_info[slot], tag);

    if (t + 2u < my_count) {
      uint32_t next_idx = spe + (t + 2u) * nspe;
      cur_info[slot] = get_tile_info(next_idx, &rp, &cp);
      issue_tile_get(tile_buf[slot], &list_get[slot], ea_in, n64, &cur_info[slot], tag, 1);
    }
  }

  /* Drain all outstanding PUTs */
  mfc_write_tag_mask((1u << TAG_BASE) | (1u << (TAG_BASE + 1u)));
  mfc_read_tag_status_all();
  compiler_barrier();

  return 0;
}
