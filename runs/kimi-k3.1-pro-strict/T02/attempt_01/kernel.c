#include <stdint.h>
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include "cb_ctrl.h"

typedef vector float v4f;

typedef union {
  float f[4096];
  v4f v[1024];
  unsigned char b[16384];
} dma_buffer_t;

static dma_buffer_t dma_buf[2] __attribute__((aligned(128)));
static float out_slot[4] __attribute__((aligned(16)));

/* Sum one transferred piece.  Vector accumulation is restarted for every
   piece, so a lane accumulates at most 1024 values before its block sum is
   folded into the partial sum. */
static inline float sum_piece(dma_buffer_t *b, unsigned int skip,
                              unsigned int nf)
{
  const float *f = b->f + (skip >> 2);
  unsigned int head = ((16u - (skip & 15u)) & 15u) >> 2;
  unsigned int nv, tail, i;
  float block = 0.0f;
  v4f a0 = spu_splats(0.0f), a1 = a0, a2 = a0, a3 = a0;
  v4f a4 = a0, a5 = a0, a6 = a0, a7 = a0;
  const v4f *p;

  if (head > nf)
    head = nf;
  for (i = 0; i < head; ++i)
    block += f[i];
  f += head;
  nf -= head;

  nv = nf >> 2;
  tail = nf & 3u;
  p = (const v4f *)f;

  while (nv >= 8u) {
    a0 = spu_add(a0, p[0]);
    a1 = spu_add(a1, p[1]);
    a2 = spu_add(a2, p[2]);
    a3 = spu_add(a3, p[3]);
    a4 = spu_add(a4, p[4]);
    a5 = spu_add(a5, p[5]);
    a6 = spu_add(a6, p[6]);
    a7 = spu_add(a7, p[7]);
    p += 8;
    nv -= 8u;
  }
  while (nv) {
    a0 = spu_add(a0, *p++);
    --nv;
  }

  a0 = spu_add(a0, a1);
  a2 = spu_add(a2, a3);
  a4 = spu_add(a4, a5);
  a6 = spu_add(a6, a7);
  a0 = spu_add(a0, a2);
  a4 = spu_add(a4, a6);
  a0 = spu_add(a0, a4);

  block += (spu_extract(a0, 0) + spu_extract(a0, 1)) +
           (spu_extract(a0, 2) + spu_extract(a0, 3));

  f = (const float *)p;
  for (i = 0; i < tail; ++i)
    block += f[i];
  return block;
}

int cb_kernel(const cb_ctrl_t *c)
{
  uint64_t begin, count;
  float partial = 0.0f;

  cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);

  if (count) {
    const uint64_t first = c->ea_in[0] + begin * 4ull;
    const uint64_t last = first + count * 4ull;
    uint64_t cur = first & ~15ull;
    const uint64_t top = (last + 15ull) & ~15ull;
    uint64_t left = top - cur;
    unsigned int buf_index = 0;
    unsigned int take = left > 16384ull ? 16384u : (unsigned int)left;

    mfc_get(&dma_buf[0], cur, take, 0, 0, 0);

    for (;;) {
      const uint64_t this_ea = cur;
      const unsigned int this_size = take;
      unsigned int next_size = 0;
      int have_next;
      uint64_t lo, hi;

      mfc_write_tag_mask(1u << buf_index);
      mfc_read_tag_status_all();

      cur += this_size;
      left -= this_size;
      have_next = (left != 0);
      if (have_next) {
        next_size = left > 16384ull ? 16384u : (unsigned int)left;
        mfc_get(&dma_buf[buf_index ^ 1u], cur, next_size,
                buf_index ^ 1u, 0, 0);
      }

      lo = first > this_ea ? first - this_ea : 0;
      hi = last < this_ea + this_size ? last - this_ea : this_size;
      if (hi > lo) {
        partial += sum_piece(&dma_buf[buf_index], (unsigned int)lo,
                             (unsigned int)((hi - lo) >> 2));
      }

      if (!have_next)
        break;
      buf_index ^= 1u;
      take = next_size;
    }
  }

  out_slot[0] = partial;
  out_slot[1] = 0.0f;
  out_slot[2] = 0.0f;
  out_slot[3] = 0.0f;
  mfc_put(out_slot, c->ea_out[0] + (uint64_t)c->spe_index * 16ull,
          16, 2, 0, 0);
  mfc_write_tag_mask(4);
  mfc_read_tag_status_all();
  return 0;
}
