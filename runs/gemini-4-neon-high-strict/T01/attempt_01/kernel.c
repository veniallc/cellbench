#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include "cb_kernel.h"

typedef __vector float v4f;

#define NBUF         3u
#define CHUNK_VECS   1024u
#define CHUNK_BYTES  (CHUNK_VECS * 16u) /* 16384 bytes = 4096 floats */

/* 3 slots x 3 buffers x 16 KiB = 144 KiB BSS (well within 192 KiB limit).
   Separate input/output buffers decouple GETs and PUTs with zero DMA fences. */
static v4f buf_x[NBUF][CHUNK_VECS] __attribute__((aligned(128)));
static v4f buf_y[NBUF][CHUNK_VECS] __attribute__((aligned(128)));
static v4f buf_o[NBUF][CHUNK_VECS] __attribute__((aligned(128)));

static inline void saxpy_1024(v4f * restrict po,
                              const v4f * restrict px,
                              const v4f * restrict py,
                              v4f va) {
  uint32_t cnt = CHUNK_VECS / 8u;
  do {
    v4f x0 = px[0], y0 = py[0];
    v4f x1 = px[1], y1 = py[1];
    v4f x2 = px[2], y2 = py[2];
    v4f x3 = px[3], y3 = py[3];
    v4f x4 = px[4], y4 = py[4];
    v4f x5 = px[5], y5 = py[5];
    v4f x6 = px[6], y6 = py[6];
    v4f x7 = px[7], y7 = py[7];

    v4f r0 = spu_madd(va, x0, y0);
    v4f r1 = spu_madd(va, x1, y1);
    v4f r2 = spu_madd(va, x2, y2);
    v4f r3 = spu_madd(va, x3, y3);
    v4f r4 = spu_madd(va, x4, y4);
    v4f r5 = spu_madd(va, x5, y5);
    v4f r6 = spu_madd(va, x6, y6);
    v4f r7 = spu_madd(va, x7, y7);

    po[0] = r0;
    po[1] = r1;
    po[2] = r2;
    po[3] = r3;
    po[4] = r4;
    po[5] = r5;
    po[6] = r6;
    po[7] = r7;

    px += 8;
    py += 8;
    po += 8;
  } while (--cnt);
}

static inline void saxpy_nvec(v4f * restrict po,
                              const v4f * restrict px,
                              const v4f * restrict py,
                              v4f va,
                              uint32_t nvec) {
  uint32_t i = 0u;
  for (; i + 8u <= nvec; i += 8u) {
    v4f x0 = px[i + 0u], y0 = py[i + 0u];
    v4f x1 = px[i + 1u], y1 = py[i + 1u];
    v4f x2 = px[i + 2u], y2 = py[i + 2u];
    v4f x3 = px[i + 3u], y3 = py[i + 3u];
    v4f x4 = px[i + 4u], y4 = py[i + 4u];
    v4f x5 = px[i + 5u], y5 = py[i + 5u];
    v4f x6 = px[i + 6u], y6 = py[i + 6u];
    v4f x7 = px[i + 7u], y7 = py[i + 7u];

    po[i + 0u] = spu_madd(va, x0, y0);
    po[i + 1u] = spu_madd(va, x1, y1);
    po[i + 2u] = spu_madd(va, x2, y2);
    po[i + 3u] = spu_madd(va, x3, y3);
    po[i + 4u] = spu_madd(va, x4, y4);
    po[i + 5u] = spu_madd(va, x5, y5);
    po[i + 6u] = spu_madd(va, x6, y6);
    po[i + 7u] = spu_madd(va, x7, y7);
  }
  for (; i < nvec; i++) {
    po[i] = spu_madd(va, px[i], py[i]);
  }
}

int cb_kernel(const cb_ctrl_t *c) {
  const uint64_t n = c->n;
  const uint32_t spe = c->spe_index;
  const uint32_t nspe = c->spe_count;

  if (n == 0ull || nspe == 0u || spe >= nspe)
    return 0;

  /* Partition in 128-byte cache lines (32 floats) so every SPE's slice starts
     128-byte aligned and no two SPEs ever share a cache line or 16-byte block. */
  const uint64_t total_lines = (n + 31ull) >> 5;
  uint64_t line_begin = 0ull, line_count = 0ull;
  cb_slice(total_lines, spe, nspe, &line_begin, &line_count);
  if (line_count == 0ull)
    return 0;

  const uint64_t elem_begin = line_begin << 5;
  uint64_t elem_end = (line_begin + line_count) << 5;
  if (elem_end > n)
    elem_end = n;
  if (elem_begin >= elem_end)
    return 0;

  const uint64_t count = elem_end - elem_begin;
  const uint64_t base_off = elem_begin << 2;

  const uint64_t ea_x_base = c->ea_in[0] + base_off;
  const uint64_t ea_y_base = c->ea_in[1] + base_off;
  const uint64_t ea_o_base = c->ea_out[0] + base_off;

  const v4f va = spu_splats(c->fparam[0]);

  const uint64_t n_full16 = count & ~3ull;
  const uint32_t n_tail = (uint32_t)(count & 3ull);
  const uint64_t bulk_bytes = n_full16 << 2;

  if (bulk_bytes > 0ull) {
    uint64_t get_off = 0ull;
    uint64_t rem_get = bulk_bytes;
    uint64_t put_off = 0ull;
    uint64_t rem_put = bulk_bytes;

    /* Prefetch initial NBUF chunks (tags 0 .. NBUF-1). */
    for (uint32_t s = 0u; s < NBUF && rem_get > 0ull; s++) {
      uint32_t sz = (rem_get > CHUNK_BYTES) ? CHUNK_BYTES : (uint32_t)rem_get;
      mfc_get(buf_x[s], ea_x_base + get_off, sz, s, 0, 0);
      mfc_get(buf_y[s], ea_y_base + get_off, sz, s, 0, 0);
      get_off += sz;
      rem_get -= sz;
    }

    uint32_t s = 0u;
    while (rem_put > 0ull) {
      uint32_t cur_sz = (rem_put > CHUNK_BYTES) ? CHUNK_BYTES : (uint32_t)rem_put;

      /* Wait for slot s GET (tag s) and prior PUT (tag s + NBUF). */
      mfc_write_tag_mask((1u << s) | (1u << (s + NBUF)));
      (void)mfc_read_tag_status_all();
      __asm__ volatile ("" ::: "memory");

      if (__builtin_expect(cur_sz == CHUNK_BYTES, 1)) {
        saxpy_1024(buf_o[s], buf_x[s], buf_y[s], va);
      } else {
        saxpy_nvec(buf_o[s], buf_x[s], buf_y[s], va, cur_sz >> 4);
      }

      /* Launch PUT of computed chunk and next GET into slot s. */
      __asm__ volatile ("" ::: "memory");
      mfc_put(buf_o[s], ea_o_base + put_off, cur_sz, s + NBUF, 0, 0);
      put_off += cur_sz;
      rem_put -= cur_sz;

      if (rem_get > 0ull) {
        uint32_t next_sz = (rem_get > CHUNK_BYTES) ? CHUNK_BYTES : (uint32_t)rem_get;
        mfc_get(buf_x[s], ea_x_base + get_off, next_sz, s, 0, 0);
        mfc_get(buf_y[s], ea_y_base + get_off, next_sz, s, 0, 0);
        get_off += next_sz;
        rem_get -= next_sz;
      }

      s++;
      if (s == NBUF)
        s = 0u;
    }

    /* Wait for all outstanding PUTs to complete. */
    mfc_write_tag_mask(((1u << NBUF) - 1u) << NBUF);
    (void)mfc_read_tag_status_all();
    __asm__ volatile ("" ::: "memory");
  }

  /* Handle final 1..3 tail floats via 16-byte aligned read-modify-write. */
  if (n_tail > 0u) {
    const uint64_t tail_off = bulk_bytes;
    mfc_get(&buf_x[0][0], ea_x_base + tail_off, 16u, 0u, 0, 0);
    mfc_get(&buf_y[0][0], ea_y_base + tail_off, 16u, 0u, 0, 0);
    mfc_get(&buf_o[0][0], ea_o_base + tail_off, 16u, 0u, 0, 0);
    mfc_write_tag_mask(1u);
    (void)mfc_read_tag_status_all();
    __asm__ volatile ("" ::: "memory");

    v4f res = spu_madd(va, buf_x[0][0], buf_y[0][0]);
    v4f outv = buf_o[0][0];
    if (n_tail >= 1u) outv = spu_insert(spu_extract(res, 0), outv, 0);
    if (n_tail >= 2u) outv = spu_insert(spu_extract(res, 1), outv, 1);
    if (n_tail >= 3u) outv = spu_insert(spu_extract(res, 2), outv, 2);
    buf_o[0][0] = outv;

    __asm__ volatile ("" ::: "memory");
    mfc_put(&buf_o[0][0], ea_o_base + tail_off, 16u, 0u, 0, 0);
    mfc_write_tag_mask(1u);
    (void)mfc_read_tag_status_all();
  }

  return 0;
}
