#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

#define NBUF                3u
#define CHUNK_VECS          1024u                 /* 1024 vector doubles = 2048 doubles = 16 KiB */
#define CHUNK_ELEMS         (CHUNK_VECS * 2u)     /* 2048 doubles */
#define CHUNK_BYTES         (CHUNK_VECS * 16u)    /* 16384 bytes (max single MFC DMA) */
#define UNALIGNED_MAX_ELEMS 2046u                 /* 2046 * 8 + 15 <= 16384 bytes */

static __vector double buf_x[NBUF][CHUNK_VECS] __attribute__((aligned(128)));
static __vector double buf_y[NBUF][CHUNK_VECS] __attribute__((aligned(128)));
static double out_slot[2] __attribute__((aligned(128)));

typedef struct {
  double val[32];
  uint32_t mask;
} tree_sum_t;

static inline void tree_add(tree_sum_t *t, double s) {
  uint32_t m = t->mask;
  uint32_t bit = 0u;
  while (m & (1u << bit)) {
    s += t->val[bit];
    m ^= (1u << bit);
    bit++;
  }
  t->val[bit] = s;
  t->mask = m | (1u << bit);
}

static inline double tree_finish(const tree_sum_t *t) {
  uint32_t m = t->mask;
  double acc = 0.0;
  for (uint32_t bit = 0u; m != 0u; bit++) {
    if (m & 1u) {
      acc += t->val[bit];
    }
    m >>= 1u;
  }
  return acc;
}

static inline double dot_chunk_vec(__vector double * restrict bx,
                                   __vector double * restrict by,
                                   uint32_t elems) {
  const __vector double zero = spu_splats(0.0);
  uint32_t padded = (elems + 15u) & ~15u;

  if (__builtin_expect(elems != padded, 0)) {
    uint32_t full_vecs = elems >> 1u;
    uint32_t padded_vecs = padded >> 1u;
    if (elems & 1u) {
      bx[full_vecs] = spu_insert(0.0, bx[full_vecs], 1);
      by[full_vecs] = spu_insert(0.0, by[full_vecs], 1);
      full_vecs++;
    }
    for (uint32_t v = full_vecs; v < padded_vecs; v++) {
      bx[v] = zero;
      by[v] = zero;
    }
  }

  const __vector double * restrict px = bx;
  const __vector double * restrict py = by;
  uint32_t n16 = padded >> 4u;

  __vector double acc0 = zero;
  __vector double acc1 = zero;
  __vector double acc2 = zero;
  __vector double acc3 = zero;

  do {
    __vector double vx0 = px[0], vy0 = py[0];
    __vector double vx1 = px[1], vy1 = py[1];
    __vector double vx2 = px[2], vy2 = py[2];
    __vector double vx3 = px[3], vy3 = py[3];
    acc0 = spu_madd(vx0, vy0, acc0);
    acc1 = spu_madd(vx1, vy1, acc1);
    acc2 = spu_madd(vx2, vy2, acc2);
    acc3 = spu_madd(vx3, vy3, acc3);

    __vector double vx4 = px[4], vy4 = py[4];
    __vector double vx5 = px[5], vy5 = py[5];
    __vector double vx6 = px[6], vy6 = py[6];
    __vector double vx7 = px[7], vy7 = py[7];
    acc0 = spu_madd(vx4, vy4, acc0);
    acc1 = spu_madd(vx5, vy5, acc1);
    acc2 = spu_madd(vx6, vy6, acc2);
    acc3 = spu_madd(vx7, vy7, acc3);

    px += 8;
    py += 8;
  } while (--n16);

  __vector double s01 = spu_add(acc0, acc1);
  __vector double s23 = spu_add(acc2, acc3);
  __vector double s = spu_add(s01, s23);
  return spu_extract(s, 0) + spu_extract(s, 1);
}

int cb_kernel(const cb_ctrl_t *c) {
  const uint32_t spe = c->spe_index;
  const uint32_t nspe = c->spe_count;
  if (__builtin_expect(nspe == 0u || spe >= nspe, 0)) {
    return 0;
  }

  /* Partition in 16-double (128-byte cache-line) units so every SPE starts
     on a 128-byte boundary whenever inputs are 128-byte aligned. */
  const uint64_t n = c->n;
  uint64_t line_begin = 0u, line_count = 0u;
  cb_slice(n >> 4u, spe, nspe, &line_begin, &line_count);
  const uint64_t begin = line_begin << 4u;
  uint64_t count = line_count << 4u;
  if (spe == nspe - 1u) {
    count += (n & 15u);
  }

  double partial = 0.0;

  if (__builtin_expect(count > 0u, 1)) {
    uint64_t ea_x = c->ea_in[0] + (begin << 3u);
    uint64_t ea_y = c->ea_in[1] + (begin << 3u);

    tree_sum_t tree = { { 0.0 }, 0u };

    if (__builtin_expect(((ea_x | ea_y) & 15u) == 0u, 1)) {
      /* Fast path: 16-byte (128-byte) aligned triple-buffered DMA pipeline. */
      uint32_t slot_elems[NBUF] = { 0u, 0u, 0u };
      uint64_t rem_issue = count;
      uint64_t nchunks = (count - 1u) / CHUNK_ELEMS + 1u;
      uint32_t init_n = (nchunks < NBUF) ? (uint32_t)nchunks : NBUF;

      for (uint32_t s = 0u; s < init_n; s++) {
        uint32_t elems = (rem_issue > CHUNK_ELEMS) ? CHUNK_ELEMS : (uint32_t)rem_issue;
        uint32_t dma_bytes = (elems * 8u + 15u) & ~15u;
        slot_elems[s] = elems;
        mfc_get(buf_x[s], ea_x, dma_bytes, s, 0, 0);
        mfc_get(buf_y[s], ea_y, dma_bytes, s, 0, 0);
        ea_x += CHUNK_BYTES;
        ea_y += CHUNK_BYTES;
        rem_issue -= elems;
      }

      uint32_t s = 0u;
      for (uint64_t cur = 0u; cur < nchunks; cur++) {
        mfc_write_tag_mask(1u << s);
        mfc_read_tag_status_all();
        __asm__ volatile("" ::: "memory");

        double chunk_sum = dot_chunk_vec(buf_x[s], buf_y[s], slot_elems[s]);
        tree_add(&tree, chunk_sum);

        if (rem_issue > 0u) {
          uint32_t elems = (rem_issue > CHUNK_ELEMS) ? CHUNK_ELEMS : (uint32_t)rem_issue;
          uint32_t dma_bytes = (elems * 8u + 15u) & ~15u;
          slot_elems[s] = elems;
          __asm__ volatile("" ::: "memory");
          mfc_get(buf_x[s], ea_x, dma_bytes, s, 0, 0);
          mfc_get(buf_y[s], ea_y, dma_bytes, s, 0, 0);
          ea_x += CHUNK_BYTES;
          ea_y += CHUNK_BYTES;
          rem_issue -= elems;
        }

        s = (s == NBUF - 1u) ? 0u : (s + 1u);
      }
    } else {
      /* Fallback path: handles arbitrary byte alignment of ea_in[0] / ea_in[1]. */
      uint64_t rem = count;
      while (rem > 0u) {
        uint32_t elems = (rem > UNALIGNED_MAX_ELEMS) ? UNALIGNED_MAX_ELEMS : (uint32_t)rem;
        uint32_t bytes = elems * 8u;
        uint64_t base_x = ea_x & ~15ULL;
        uint64_t base_y = ea_y & ~15ULL;
        uint32_t skip_x = (uint32_t)(ea_x - base_x);
        uint32_t skip_y = (uint32_t)(ea_y - base_y);
        uint32_t need_x = (bytes + skip_x + 15u) & ~15u;
        uint32_t need_y = (bytes + skip_y + 15u) & ~15u;

        mfc_get(buf_x[0], base_x, need_x, 0, 0, 0);
        mfc_get(buf_y[0], base_y, need_y, 0, 0, 0);
        mfc_write_tag_mask(1u);
        mfc_read_tag_status_all();
        __asm__ volatile("" ::: "memory");

        memcpy(buf_x[1], (const unsigned char *)buf_x[0] + skip_x, bytes);
        memcpy(buf_y[1], (const unsigned char *)buf_y[0] + skip_y, bytes);

        double chunk_sum = dot_chunk_vec(buf_x[1], buf_y[1], elems);
        tree_add(&tree, chunk_sum);

        ea_x += bytes;
        ea_y += bytes;
        rem -= elems;
      }
    }

    partial = tree_finish(&tree);
  }

  out_slot[0] = partial;
  out_slot[1] = 0.0;
  __asm__ volatile("" ::: "memory");
  mfc_put(out_slot, c->ea_out[0] + (uint64_t)spe * 16u, 16u, 0, 0, 0);
  mfc_write_tag_mask(1u);
  mfc_read_tag_status_all();

  return 0;
}
