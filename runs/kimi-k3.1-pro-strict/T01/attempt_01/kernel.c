#include <stdint.h>
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include "cb_ctrl.h"

#define CHUNK_BYTES 16384u
#define CHUNK_VECS  (CHUNK_BYTES / 16u)

/* Two stages; each stage has independent input and output storage. */
static vector float xbuf[2][CHUNK_VECS] __attribute__((aligned(128)));
static vector float ybuf[2][CHUNK_VECS] __attribute__((aligned(128)));
static vector float obuf[2][CHUNK_VECS] __attribute__((aligned(128)));

static inline void wait_tag(unsigned int tag)
{
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
}

static inline void fetch_pair(unsigned int b, uint64_t xe, uint64_t ye,
                              unsigned int bytes)
{
  mfc_get(xbuf[b], xe, bytes, b, 0, 0);
  mfc_get(ybuf[b], ye, bytes, b, 0, 0);
}

int cb_kernel(const cb_ctrl_t *c)
{
  const uint32_t nspe = c->spe_count;
  const uint32_t spe = c->spe_index;
  const uint64_t n = c->n;
  uint64_t blocks, per, extra, first_block, my_blocks;
  uint64_t start, total, off;
  uint64_t xe, ye, oe;
  unsigned int cur;
  unsigned int first_bytes;
  const vector float av = spu_splats(c->fparam[0]);

  if (n == 0 || nspe == 0 || spe >= nspe)
    return 0;

  /* Partition whole 16-byte blocks.  Thus no output block is shared by
     two SPEs, including when an element-wise slice would be unaligned. */
  blocks = (n + 3u) >> 2;
  per = blocks / nspe;
  extra = blocks % nspe;
  first_block = (uint64_t)spe * per + (spe < extra ? spe : extra);
  my_blocks = per + (spe < extra ? 1u : 0u);
  if (my_blocks == 0)
    return 0;

  start = first_block * 16u;
  total = my_blocks * 16u;
  xe = c->ea_in[0] + start;
  ye = c->ea_in[1] + start;
  oe = c->ea_out[0] + start;

  first_bytes = total > CHUNK_BYTES ? CHUNK_BYTES : (unsigned int)total;
  fetch_pair(0, xe, ye, first_bytes);

  off = 0;
  cur = 0;
  while (off < total) {
    const unsigned int bytes =
        (total - off > CHUNK_BYTES) ? CHUNK_BYTES : (unsigned int)(total - off);
    const uint64_t next_off = off + bytes;
    const unsigned int next = cur ^ 1u;
    const unsigned int is_tail = (next_off == total) && ((n & 3u) != 0);
    const unsigned int nv = bytes >> 4;
    const unsigned int full = nv - (is_tail ? 1u : 0u);
    vector float * restrict x = xbuf[cur];
    vector float * restrict y = ybuf[cur];
    vector float * restrict o = obuf[cur];
    unsigned int j = 0;

    if (next_off < total) {
      const unsigned int nb =
          (total - next_off > CHUNK_BYTES) ? CHUNK_BYTES
                                           : (unsigned int)(total - next_off);
      fetch_pair(next, xe + next_off, ye + next_off, nb);
    }

    /* This also guarantees that the previous put which used this output
       buffer has completed before the buffer is reused. */
    wait_tag(cur);

    if (is_tail) {
      /* Only the global final block can be partial.  Preserve its padding
         with a read/modify/write; it is not shared with another SPE. */
      mfc_get((unsigned char *)o + bytes - 16u,
              oe + off + bytes - 16u, 16u, cur, 0, 0);
    }

    for (; j + 8u <= full; j += 8u) {
      o[j + 0u] = spu_madd(av, x[j + 0u], y[j + 0u]);
      o[j + 1u] = spu_madd(av, x[j + 1u], y[j + 1u]);
      o[j + 2u] = spu_madd(av, x[j + 2u], y[j + 2u]);
      o[j + 3u] = spu_madd(av, x[j + 3u], y[j + 3u]);
      o[j + 4u] = spu_madd(av, x[j + 4u], y[j + 4u]);
      o[j + 5u] = spu_madd(av, x[j + 5u], y[j + 5u]);
      o[j + 6u] = spu_madd(av, x[j + 6u], y[j + 6u]);
      o[j + 7u] = spu_madd(av, x[j + 7u], y[j + 7u]);
    }
    for (; j < full; ++j)
      o[j] = spu_madd(av, x[j], y[j]);

    if (is_tail) {
      const unsigned int rem = (unsigned int)(n & 3u);
      const float * restrict xs = (const float *)(x + full);
      const float * restrict ys = (const float *)(y + full);
      float * restrict os = (float *)(o + full);
      wait_tag(cur);
      for (j = 0; j < rem; ++j)
        os[j] = c->fparam[0] * xs[j] + ys[j];
    }

    mfc_put(o, oe + off, bytes, cur, 0, 0);
    off = next_off;
    cur = next;
  }

  mfc_write_tag_mask(3u);
  mfc_read_tag_status_all();
  return 0;
}
