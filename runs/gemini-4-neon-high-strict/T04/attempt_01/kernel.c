#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stddef.h>
#include <stdint.h>

typedef __vector float v4f_t;
typedef __vector unsigned char v16u8_t;

typedef struct {
  uint32_t size;
  uint32_t eal;
} dma_list_elem_t;
_Static_assert(sizeof(dma_list_elem_t) == 8, "dma_list_elem_t must be 8 bytes");

#define MB_MAX  88u
#define NB_MAX  128u
#define KB_MAX  64u
#define KB_VECS (KB_MAX / 4u) /* 16 */
#define NB_VECS (NB_MAX / 4u) /* 32 */

#define TAG_AB0 0u
#define TAG_AB1 1u
#define TAG_C   2u

/* Static Local Store buffers (~157 KiB total, well inside 192 KiB ELF cap).
 * Extra row on A_buf and B_buf allows branchless software-pipelined preloads
 * on the final k-loop iteration without out-of-bounds reads. */
static v4f_t A_buf[2][MB_MAX + 1u][KB_VECS] __attribute__((aligned(128)));
static v4f_t B_buf[2][KB_MAX + 1u][NB_VECS] __attribute__((aligned(128)));
static v4f_t C_buf[MB_MAX][NB_VECS]         __attribute__((aligned(128)));

static dma_list_elem_t a_list[2][MB_MAX] __attribute__((aligned(128)));
static dma_list_elem_t b_list[2][KB_MAX] __attribute__((aligned(128)));
static dma_list_elem_t c_list[MB_MAX]    __attribute__((aligned(128)));

typedef struct {
  uint64_t i0;
  uint64_t j0;
  uint64_t k0;
  uint32_t mb;
  uint32_t nb;
  uint32_t kb;
  uint8_t  first_k;
  uint8_t  last_k;
} tile_step_t;

static inline void dma_wait_tag(uint32_t tag) {
  mfc_write_tag_mask(1u << tag);
  (void)mfc_read_tag_status_all();
}

static inline void dma_list_xfer(int is_put, void *ls, uint64_t ea_base,
                                 uint64_t stride_bytes, uint32_t row_bytes,
                                 uint32_t num_rows, dma_list_elem_t *list,
                                 uint32_t tag) {
  if (num_rows == 0u) return;
  uint64_t ea_last = ea_base + (uint64_t)(num_rows - 1u) * stride_bytes;
  if (__builtin_expect((ea_base >> 32) == (ea_last >> 32), 1)) {
    uint64_t ea = ea_base;
    for (uint32_t r = 0u; r < num_rows; r++) {
      list[r].size = row_bytes;
      list[r].eal  = (uint32_t)ea;
      ea += stride_bytes;
    }
    if (is_put) {
      mfc_putl(ls, ea_base, (void *)list, num_rows * 8u, tag, 0, 0);
    } else {
      mfc_getl(ls, ea_base, (void *)list, num_rows * 8u, tag, 0, 0);
    }
  } else {
    uint32_t hi0 = (uint32_t)(ea_base >> 32);
    uint32_t split = 0u;
    uint64_t ea = ea_base;
    for (uint32_t r = 0u; r < num_rows; r++) {
      if ((uint32_t)(ea >> 32) == hi0) split = r + 1u;
      list[r].size = row_bytes;
      list[r].eal  = (uint32_t)ea;
      ea += stride_bytes;
    }
    unsigned char *ls_p = (unsigned char *)ls;
    if (split > 0u) {
      if (is_put) {
        mfc_putl(ls_p, ea_base, (void *)list, split * 8u, tag, 0, 0);
      } else {
        mfc_getl(ls_p, ea_base, (void *)list, split * 8u, tag, 0, 0);
      }
    }
    if (split < num_rows) {
      uint64_t ea2 = ea_base + (uint64_t)split * stride_bytes;
      if (is_put) {
        mfc_putl(ls_p + (size_t)split * row_bytes, ea2,
                 (void *)(list + split), (num_rows - split) * 8u, tag, 0, 0);
      } else {
        mfc_getl(ls_p + (size_t)split * row_bytes, ea2,
                 (void *)(list + split), (num_rows - split) * 8u, tag, 0, 0);
      }
    }
  }
}

static inline void prefetch_ab(const tile_step_t *st, uint32_t buf,
                               uint64_t ea_A, uint64_t ea_B,
                               uint64_t n, uint64_t k) {
  uint32_t tag = (buf == 0u) ? TAG_AB0 : TAG_AB1;
  uint64_t ea_a = ea_A + ((st->i0 * k + st->k0) << 2);
  uint64_t ea_b = ea_B + ((st->k0 * n + st->j0) << 2);
  dma_list_xfer(0, &A_buf[buf][0][0], ea_a, k << 2, st->kb << 2,
                st->mb, a_list[buf], tag);
  dma_list_xfer(0, &B_buf[buf][0][0], ea_b, n << 2, st->nb << 2,
                st->kb, b_list[buf], tag);
}

/* Unpack tightly-DMA'd partial rows in-place to fixed LS stride. */
static inline void unpack_rows_vec(v4f_t *buf, uint32_t num_rows,
                                   uint32_t src_vecs, uint32_t dst_stride_vecs) {
  for (int32_t r = (int32_t)num_rows - 1; r >= 1; r--) {
    const v4f_t *src = buf + (uint32_t)r * src_vecs;
    v4f_t *dst = buf + (uint32_t)r * dst_stride_vecs;
    for (int32_t j = (int32_t)src_vecs - 1; j >= 0; j--) {
      dst[j] = src[j];
    }
  }
}

/* Pack fixed-stride C rows forward in-place for contiguous partial-width mfc_putl. */
static inline void pack_rows_vec(v4f_t *buf, uint32_t num_rows,
                                 uint32_t dst_vecs, uint32_t src_stride_vecs) {
  for (uint32_t r = 1u; r < num_rows; r++) {
    const v4f_t *src = buf + r * src_stride_vecs;
    v4f_t *dst = buf + r * dst_vecs;
    for (uint32_t j = 0u; j < dst_vecs; j++) {
      dst[j] = src[j];
    }
  }
}

static inline int advance_step(const tile_step_t *cur, tile_step_t *nxt,
                               uint64_t m_end, uint64_t m_step,
                               uint64_t n, uint64_t k) {
  uint64_t i0 = cur->i0;
  uint64_t j0 = cur->j0;
  uint64_t k0 = cur->k0 + KB_MAX;
  if (k0 >= k) {
    k0 = 0u;
    j0 += NB_MAX;
    if (j0 >= n) {
      j0 = 0u;
      i0 += m_step;
      if (i0 >= m_end) return 0;
    }
  }
  uint64_t rem_m = m_end - i0;
  uint64_t rem_n = n - j0;
  uint64_t rem_k = k - k0;
  nxt->i0 = i0;
  nxt->j0 = j0;
  nxt->k0 = k0;
  nxt->mb = (uint32_t)(rem_m < m_step ? rem_m : m_step);
  nxt->nb = (uint32_t)(rem_n < NB_MAX ? rem_n : NB_MAX);
  nxt->kb = (uint32_t)(rem_k < KB_MAX ? rem_k : KB_MAX);
  nxt->first_k = (k0 == 0u) ? 1u : 0u;
  nxt->last_k  = (k0 + nxt->kb >= k) ? 1u : 0u;
  return 1;
}

#define FMA_ROW(r, sv, B0, B1, B2, B3, B4, B5, B6, B7) \
  c##r##0 = spu_madd(sv, B0, c##r##0);                 \
  c##r##1 = spu_madd(sv, B1, c##r##1);                 \
  c##r##2 = spu_madd(sv, B2, c##r##2);                 \
  c##r##3 = spu_madd(sv, B3, c##r##3);                 \
  c##r##4 = spu_madd(sv, B4, c##r##4);                 \
  c##r##5 = spu_madd(sv, B5, c##r##5);                 \
  c##r##6 = spu_madd(sv, B6, c##r##6);                 \
  c##r##7 = spu_madd(sv, B7, c##r##7)

#define KSTEP_MID(B0, B1, B2, B3, B4, B5, B6, B7,           \
                  N0, N1, N2, N3, N4, N5, N6, N7,           \
                  PB_OFF, PAT, PAT_NEXT)                    \
  do {                                                      \
    N0 = pb[(PB_OFF) + 0];                                  \
    N1 = pb[(PB_OFF) + 1];                                  \
    s2 = spu_shuffle(a2, a2, PAT);                          \
    FMA_ROW(0, s0, B0, B1, B2, B3, B4, B5, B6, B7);         \
    N2 = pb[(PB_OFF) + 2];                                  \
    N3 = pb[(PB_OFF) + 3];                                  \
    s3 = spu_shuffle(a3, a3, PAT);                          \
    FMA_ROW(1, s1, B0, B1, B2, B3, B4, B5, B6, B7);         \
    N4 = pb[(PB_OFF) + 4];                                  \
    N5 = pb[(PB_OFF) + 5];                                  \
    s0 = spu_shuffle(a4, a4, PAT);                          \
    FMA_ROW(2, s2, B0, B1, B2, B3, B4, B5, B6, B7);         \
    N6 = pb[(PB_OFF) + 6];                                  \
    N7 = pb[(PB_OFF) + 7];                                  \
    s1 = spu_shuffle(a5, a5, PAT);                          \
    FMA_ROW(3, s3, B0, B1, B2, B3, B4, B5, B6, B7);         \
    s2 = spu_shuffle(a6, a6, PAT);                          \
    FMA_ROW(4, s0, B0, B1, B2, B3, B4, B5, B6, B7);         \
    s3 = spu_shuffle(a7, a7, PAT);                          \
    FMA_ROW(5, s1, B0, B1, B2, B3, B4, B5, B6, B7);         \
    s0 = spu_shuffle(a0, a0, PAT_NEXT);                     \
    FMA_ROW(6, s2, B0, B1, B2, B3, B4, B5, B6, B7);         \
    s1 = spu_shuffle(a1, a1, PAT_NEXT);                     \
    FMA_ROW(7, s3, B0, B1, B2, B3, B4, B5, B6, B7);         \
  } while (0)

static __attribute__((noinline)) void compute_tile(
    const tile_step_t *st,
    const v4f_t * restrict A_tile,
    const v4f_t * restrict B_tile,
    v4f_t * restrict C_tile,
    uint64_t ea_C,
    uint64_t n,
    int *c_dma_pending) {
  const uint32_t mb = st->mb;
  const uint32_t nb = st->nb;
  const uint32_t kb4_init = st->kb >> 2;
  const uint32_t nb_tiles = (nb + 31u) >> 5;
  const uint32_t first_k = st->first_k;
  const uint32_t last_k  = st->last_k;

  const v16u8_t pat0 = {0,1,2,3,     0,1,2,3,     0,1,2,3,     0,1,2,3};
  const v16u8_t pat1 = {4,5,6,7,     4,5,6,7,     4,5,6,7,     4,5,6,7};
  const v16u8_t pat2 = {8,9,10,11,   8,9,10,11,   8,9,10,11,   8,9,10,11};
  const v16u8_t pat3 = {12,13,14,15, 12,13,14,15, 12,13,14,15, 12,13,14,15};

  for (uint32_t mi = 0u; mi < mb; mi += 8u) {
    const v4f_t * restrict A_strip = A_tile + mi * KB_VECS;
    v4f_t * restrict C_strip = C_tile + mi * NB_VECS;

    for (uint32_t nt = 0u; nt < nb_tiles; nt++) {
      const uint32_t nj_vec = nt * 8u;
      const v4f_t * restrict pa = A_strip;
      const v4f_t * restrict pb = B_tile + nj_vec;
      v4f_t * restrict pc = C_strip + nj_vec;

      v4f_t c00, c01, c02, c03, c04, c05, c06, c07;
      v4f_t c10, c11, c12, c13, c14, c15, c16, c17;
      v4f_t c20, c21, c22, c23, c24, c25, c26, c27;
      v4f_t c30, c31, c32, c33, c34, c35, c36, c37;
      v4f_t c40, c41, c42, c43, c44, c45, c46, c47;
      v4f_t c50, c51, c52, c53, c54, c55, c56, c57;
      v4f_t c60, c61, c62, c63, c64, c65, c66, c67;
      v4f_t c70, c71, c72, c73, c74, c75, c76, c77;

      if (first_k) {
        const v4f_t z = spu_splats(0.0f);
        c00 = z; c01 = z; c02 = z; c03 = z; c04 = z; c05 = z; c06 = z; c07 = z;
        c10 = z; c11 = z; c12 = z; c13 = z; c14 = z; c15 = z; c16 = z; c17 = z;
        c20 = z; c21 = z; c22 = z; c23 = z; c24 = z; c25 = z; c26 = z; c27 = z;
        c30 = z; c31 = z; c32 = z; c33 = z; c34 = z; c35 = z; c36 = z; c37 = z;
        c40 = z; c41 = z; c42 = z; c43 = z; c44 = z; c45 = z; c46 = z; c47 = z;
        c50 = z; c51 = z; c52 = z; c53 = z; c54 = z; c55 = z; c56 = z; c57 = z;
        c60 = z; c61 = z; c62 = z; c63 = z; c64 = z; c65 = z; c66 = z; c67 = z;
        c70 = z; c71 = z; c72 = z; c73 = z; c74 = z; c75 = z; c76 = z; c77 = z;
      } else {
        c00 = pc[0 * NB_VECS + 0]; c01 = pc[0 * NB_VECS + 1];
        c02 = pc[0 * NB_VECS + 2]; c03 = pc[0 * NB_VECS + 3];
        c04 = pc[0 * NB_VECS + 4]; c05 = pc[0 * NB_VECS + 5];
        c06 = pc[0 * NB_VECS + 6]; c07 = pc[0 * NB_VECS + 7];
        c10 = pc[1 * NB_VECS + 0]; c11 = pc[1 * NB_VECS + 1];
        c12 = pc[1 * NB_VECS + 2]; c13 = pc[1 * NB_VECS + 3];
        c14 = pc[1 * NB_VECS + 4]; c15 = pc[1 * NB_VECS + 5];
        c16 = pc[1 * NB_VECS + 6]; c17 = pc[1 * NB_VECS + 7];
        c20 = pc[2 * NB_VECS + 0]; c21 = pc[2 * NB_VECS + 1];
        c22 = pc[2 * NB_VECS + 2]; c23 = pc[2 * NB_VECS + 3];
        c24 = pc[2 * NB_VECS + 4]; c25 = pc[2 * NB_VECS + 5];
        c26 = pc[2 * NB_VECS + 6]; c27 = pc[2 * NB_VECS + 7];
        c30 = pc[3 * NB_VECS + 0]; c31 = pc[3 * NB_VECS + 1];
        c32 = pc[3 * NB_VECS + 2]; c33 = pc[3 * NB_VECS + 3];
        c34 = pc[3 * NB_VECS + 4]; c35 = pc[3 * NB_VECS + 5];
        c36 = pc[3 * NB_VECS + 6]; c37 = pc[3 * NB_VECS + 7];
        c40 = pc[4 * NB_VECS + 0]; c41 = pc[4 * NB_VECS + 1];
        c42 = pc[4 * NB_VECS + 2]; c43 = pc[4 * NB_VECS + 3];
        c44 = pc[4 * NB_VECS + 4]; c45 = pc[4 * NB_VECS + 5];
        c46 = pc[4 * NB_VECS + 6]; c47 = pc[4 * NB_VECS + 7];
        c50 = pc[5 * NB_VECS + 0]; c51 = pc[5 * NB_VECS + 1];
        c52 = pc[5 * NB_VECS + 2]; c53 = pc[5 * NB_VECS + 3];
        c54 = pc[5 * NB_VECS + 4]; c55 = pc[5 * NB_VECS + 5];
        c56 = pc[5 * NB_VECS + 6]; c57 = pc[5 * NB_VECS + 7];
        c60 = pc[6 * NB_VECS + 0]; c61 = pc[6 * NB_VECS + 1];
        c62 = pc[6 * NB_VECS + 2]; c63 = pc[6 * NB_VECS + 3];
        c64 = pc[6 * NB_VECS + 4]; c65 = pc[6 * NB_VECS + 5];
        c66 = pc[6 * NB_VECS + 6]; c67 = pc[6 * NB_VECS + 7];
        c70 = pc[7 * NB_VECS + 0]; c71 = pc[7 * NB_VECS + 1];
        c72 = pc[7 * NB_VECS + 2]; c73 = pc[7 * NB_VECS + 3];
        c74 = pc[7 * NB_VECS + 4]; c75 = pc[7 * NB_VECS + 5];
        c76 = pc[7 * NB_VECS + 6]; c77 = pc[7 * NB_VECS + 7];
      }

      v4f_t a0 = pa[0 * KB_VECS];
      v4f_t a1 = pa[1 * KB_VECS];
      v4f_t a2 = pa[2 * KB_VECS];
      v4f_t a3 = pa[3 * KB_VECS];
      v4f_t a4 = pa[4 * KB_VECS];
      v4f_t a5 = pa[5 * KB_VECS];
      v4f_t a6 = pa[6 * KB_VECS];
      v4f_t a7 = pa[7 * KB_VECS];

      v4f_t b0 = pb[0];
      v4f_t b1 = pb[1];
      v4f_t b2 = pb[2];
      v4f_t b3 = pb[3];
      v4f_t b4 = pb[4];
      v4f_t b5 = pb[5];
      v4f_t b6 = pb[6];
      v4f_t b7 = pb[7];

      v4f_t bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7;
      v4f_t s0 = spu_shuffle(a0, a0, pat0);
      v4f_t s1 = spu_shuffle(a1, a1, pat0);
      v4f_t s2, s3;

      uint32_t k4 = kb4_init;
      do {
        /* u = 0: compute with b0..b7, preload bn0..bn7 from row +1 */
        KSTEP_MID(b0, b1, b2, b3, b4, b5, b6, b7,
                  bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7,
                  1 * NB_VECS, pat0, pat1);

        /* u = 1: compute with bn0..bn7, preload b0..b7 from row +2 */
        KSTEP_MID(bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7,
                  b0, b1, b2, b3, b4, b5, b6, b7,
                  2 * NB_VECS, pat1, pat2);

        /* u = 2: compute with b0..b7, preload bn0..bn7 from row +3 */
        KSTEP_MID(b0, b1, b2, b3, b4, b5, b6, b7,
                  bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7,
                  3 * NB_VECS, pat2, pat3);

        /* u = 3: advance pa, pb; compute with bn0..bn7 while reloading a0..a7 and b0..b7 */
        pa += 1;
        pb += 4 * NB_VECS;

        b0 = pb[0];
        b1 = pb[1];
        a0 = pa[0 * KB_VECS];
        s2 = spu_shuffle(a2, a2, pat3);
        FMA_ROW(0, s0, bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7);

        b2 = pb[2];
        b3 = pb[3];
        a1 = pa[1 * KB_VECS];
        s3 = spu_shuffle(a3, a3, pat3);
        FMA_ROW(1, s1, bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7);

        b4 = pb[4];
        b5 = pb[5];
        a2 = pa[2 * KB_VECS];
        s0 = spu_shuffle(a4, a4, pat3);
        FMA_ROW(2, s2, bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7);

        b6 = pb[6];
        b7 = pb[7];
        a3 = pa[3 * KB_VECS];
        s1 = spu_shuffle(a5, a5, pat3);
        FMA_ROW(3, s3, bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7);

        a4 = pa[4 * KB_VECS];
        s2 = spu_shuffle(a6, a6, pat3);
        FMA_ROW(4, s0, bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7);

        a5 = pa[5 * KB_VECS];
        s3 = spu_shuffle(a7, a7, pat3);
        FMA_ROW(5, s1, bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7);

        a6 = pa[6 * KB_VECS];
        s0 = spu_shuffle(a0, a0, pat0);
        FMA_ROW(6, s2, bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7);

        a7 = pa[7 * KB_VECS];
        s1 = spu_shuffle(a1, a1, pat0);
        FMA_ROW(7, s3, bn0, bn1, bn2, bn3, bn4, bn5, bn6, bn7);
      } while (--k4 != 0u);

      /* Wait for previous block's C writeback only right before first C_buf store */
      if (__builtin_expect(*c_dma_pending && first_k, 0)) {
        dma_wait_tag(TAG_C);
        *c_dma_pending = 0;
      }

      pc[0 * NB_VECS + 0] = c00; pc[0 * NB_VECS + 1] = c01;
      pc[0 * NB_VECS + 2] = c02; pc[0 * NB_VECS + 3] = c03;
      pc[0 * NB_VECS + 4] = c04; pc[0 * NB_VECS + 5] = c05;
      pc[0 * NB_VECS + 6] = c06; pc[0 * NB_VECS + 7] = c07;
      pc[1 * NB_VECS + 0] = c10; pc[1 * NB_VECS + 1] = c11;
      pc[1 * NB_VECS + 2] = c12; pc[1 * NB_VECS + 3] = c13;
      pc[1 * NB_VECS + 4] = c14; pc[1 * NB_VECS + 5] = c15;
      pc[1 * NB_VECS + 6] = c16; pc[1 * NB_VECS + 7] = c17;
      pc[2 * NB_VECS + 0] = c20; pc[2 * NB_VECS + 1] = c21;
      pc[2 * NB_VECS + 2] = c22; pc[2 * NB_VECS + 3] = c23;
      pc[2 * NB_VECS + 4] = c24; pc[2 * NB_VECS + 5] = c25;
      pc[2 * NB_VECS + 6] = c26; pc[2 * NB_VECS + 7] = c27;
      pc[3 * NB_VECS + 0] = c30; pc[3 * NB_VECS + 1] = c31;
      pc[3 * NB_VECS + 2] = c32; pc[3 * NB_VECS + 3] = c33;
      pc[3 * NB_VECS + 4] = c34; pc[3 * NB_VECS + 5] = c35;
      pc[3 * NB_VECS + 6] = c36; pc[3 * NB_VECS + 7] = c37;
      pc[4 * NB_VECS + 0] = c40; pc[4 * NB_VECS + 1] = c41;
      pc[4 * NB_VECS + 2] = c42; pc[4 * NB_VECS + 3] = c43;
      pc[4 * NB_VECS + 4] = c44; pc[4 * NB_VECS + 5] = c45;
      pc[4 * NB_VECS + 6] = c46; pc[4 * NB_VECS + 7] = c47;
      pc[5 * NB_VECS + 0] = c50; pc[5 * NB_VECS + 1] = c51;
      pc[5 * NB_VECS + 2] = c52; pc[5 * NB_VECS + 3] = c53;
      pc[5 * NB_VECS + 4] = c54; pc[5 * NB_VECS + 5] = c55;
      pc[5 * NB_VECS + 6] = c56; pc[5 * NB_VECS + 7] = c57;
      pc[6 * NB_VECS + 0] = c60; pc[6 * NB_VECS + 1] = c61;
      pc[6 * NB_VECS + 2] = c62; pc[6 * NB_VECS + 3] = c63;
      pc[6 * NB_VECS + 4] = c64; pc[6 * NB_VECS + 5] = c65;
      pc[6 * NB_VECS + 6] = c66; pc[6 * NB_VECS + 7] = c67;
      pc[7 * NB_VECS + 0] = c70; pc[7 * NB_VECS + 1] = c71;
      pc[7 * NB_VECS + 2] = c72; pc[7 * NB_VECS + 3] = c73;
      pc[7 * NB_VECS + 4] = c74; pc[7 * NB_VECS + 5] = c75;
      pc[7 * NB_VECS + 6] = c76; pc[7 * NB_VECS + 7] = c77;
    }

    if (last_k) {
      uint32_t rows = mb - mi;
      if (rows > 8u) rows = 8u;
      if (__builtin_expect(nb < NB_MAX, 0)) {
        pack_rows_vec(C_strip, rows, nb >> 2, NB_VECS);
      }
      uint64_t ea_c = ea_C + (((st->i0 + mi) * n + st->j0) << 2);
      dma_list_xfer(1, C_strip, ea_c, n << 2, nb << 2, rows, &c_list[mi], TAG_C);
      *c_dma_pending = 1;
    }
  }
}

#undef KSTEP_MID
#undef FMA_ROW

int cb_kernel(const cb_ctrl_t *c) {
  const uint64_t m = c->m;
  const uint64_t n = c->n;
  const uint64_t k = c->k;
  const uint64_t ea_A = c->ea_in[0];
  const uint64_t ea_B = c->ea_in[1];
  const uint64_t ea_C = c->ea_out[0];

  uint64_t row_begin = 0u, row_count = 0u;
  cb_slice(m, c->spe_index, c->spe_count, &row_begin, &row_count);
  if (row_count == 0u || n == 0u) return 0;

  const uint64_t m_end = row_begin + row_count;

  if (__builtin_expect(k == 0u, 0)) {
    const v4f_t z = spu_splats(0.0f);
    for (uint32_t r = 0u; r < 8u; r++) {
      for (uint32_t v = 0u; v < NB_VECS; v++) {
        C_buf[r][v] = z;
      }
    }
    for (uint64_t i0 = row_begin; i0 < m_end; i0 += 8u) {
      uint32_t rows = (uint32_t)((m_end - i0) < 8u ? (m_end - i0) : 8u);
      for (uint64_t j0 = 0u; j0 < n; j0 += NB_MAX) {
        uint32_t nb = (uint32_t)((n - j0) < NB_MAX ? (n - j0) : NB_MAX);
        uint64_t ea_c = ea_C + ((i0 * n + j0) << 2);
        dma_list_xfer(1, &C_buf[0][0], ea_c, n << 2, nb << 2, rows, c_list, TAG_C);
        dma_wait_tag(TAG_C);
      }
    }
    return 0;
  }

  /* Balance row strips across the SPE's slice, aligned to 8-row micro-tiles. */
  uint64_t num_m_strips = (row_count + MB_MAX - 1u) / MB_MAX;
  uint64_t m_step = ((row_count + num_m_strips - 1u) / num_m_strips + 7u) & ~7ull;
  if (m_step > MB_MAX) m_step = MB_MAX;

  tile_step_t cur_step, nxt_step;
  cur_step.i0 = row_begin;
  cur_step.j0 = 0u;
  cur_step.k0 = 0u;
  cur_step.mb = (uint32_t)(row_count < m_step ? row_count : m_step);
  cur_step.nb = (uint32_t)(n < NB_MAX ? n : NB_MAX);
  cur_step.kb = (uint32_t)(k < KB_MAX ? k : KB_MAX);
  cur_step.first_k = 1u;
  cur_step.last_k  = (cur_step.kb >= k) ? 1u : 0u;

  uint32_t cur_buf = 0u;
  int c_dma_pending = 0;

  prefetch_ab(&cur_step, cur_buf, ea_A, ea_B, n, k);

  for (;;) {
    uint32_t nxt_buf = cur_buf ^ 1u;
    int has_nxt = advance_step(&cur_step, &nxt_step, m_end, m_step, n, k);
    if (has_nxt) {
      prefetch_ab(&nxt_step, nxt_buf, ea_A, ea_B, n, k);
    }

    dma_wait_tag(cur_buf == 0u ? TAG_AB0 : TAG_AB1);

    if (__builtin_expect(cur_step.kb < KB_MAX, 0)) {
      unpack_rows_vec(&A_buf[cur_buf][0][0], cur_step.mb, cur_step.kb >> 2, KB_VECS);
    }
    if (__builtin_expect(cur_step.nb < NB_MAX, 0)) {
      unpack_rows_vec(&B_buf[cur_buf][0][0], cur_step.kb, cur_step.nb >> 2, NB_VECS);
    }

    compute_tile(&cur_step, &A_buf[cur_buf][0][0], &B_buf[cur_buf][0][0],
                 &C_buf[0][0], ea_C, n, &c_dma_pending);

    if (!has_nxt) break;
    cur_step = nxt_step;
    cur_buf = nxt_buf;
  }

  if (c_dma_pending) {
    dma_wait_tag(TAG_C);
  }
  return 0;
}
