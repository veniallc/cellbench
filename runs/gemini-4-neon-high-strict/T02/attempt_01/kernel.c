#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

#define NBUF        4u
#define CHUNK_BYTES 16384u
#define CHUNK_VECS  1024u

static vector float dma_buf[NBUF][CHUNK_VECS] __attribute__((aligned(128)));
static vector float out_slot __attribute__((aligned(16)));

static const vector unsigned int lead_mask[4] = {
  { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu },
  { 0x00000000u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu },
  { 0x00000000u, 0x00000000u, 0xFFFFFFFFu, 0xFFFFFFFFu },
  { 0x00000000u, 0x00000000u, 0x00000000u, 0xFFFFFFFFu }
};

static const vector unsigned int tail_mask[4] = {
  { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu },
  { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u },
  { 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0x00000000u },
  { 0xFFFFFFFFu, 0x00000000u, 0x00000000u, 0x00000000u }
};

static inline vector double reduce8_to_double(
    vector float s0, vector float s1, vector float s2, vector float s3,
    vector float s4, vector float s5, vector float s6, vector float s7) {
  s0 = spu_add(s0, s1);
  s2 = spu_add(s2, s3);
  s4 = spu_add(s4, s5);
  s6 = spu_add(s6, s7);
  s0 = spu_add(s0, s2);
  s4 = spu_add(s4, s6);
  s0 = spu_add(s0, s4);
  vector double d0 = spu_extend(s0);
  vector double d1 = spu_extend(spu_rlqwbyte(s0, 4));
  return spu_add(d0, d1);
}

static inline vector double sum_16k(const vector float *p) {
  vector float s0 = spu_splats(0.0f);
  vector float s1 = spu_splats(0.0f);
  vector float s2 = spu_splats(0.0f);
  vector float s3 = spu_splats(0.0f);
  vector float s4 = spu_splats(0.0f);
  vector float s5 = spu_splats(0.0f);
  vector float s6 = spu_splats(0.0f);
  vector float s7 = spu_splats(0.0f);
  const vector float *end = p + CHUNK_VECS;

  do {
    vector float a0 = p[0],  a1 = p[1],  a2 = p[2],  a3 = p[3];
    vector float a4 = p[4],  a5 = p[5],  a6 = p[6],  a7 = p[7];
    s0 = spu_add(s0, a0);
    s1 = spu_add(s1, a1);
    s2 = spu_add(s2, a2);
    s3 = spu_add(s3, a3);
    s4 = spu_add(s4, a4);
    s5 = spu_add(s5, a5);
    s6 = spu_add(s6, a6);
    s7 = spu_add(s7, a7);

    vector float b0 = p[8],  b1 = p[9],  b2 = p[10], b3 = p[11];
    vector float b4 = p[12], b5 = p[13], b6 = p[14], b7 = p[15];
    s0 = spu_add(s0, b0);
    s1 = spu_add(s1, b1);
    s2 = spu_add(s2, b2);
    s3 = spu_add(s3, b3);
    s4 = spu_add(s4, b4);
    s5 = spu_add(s5, b5);
    s6 = spu_add(s6, b6);
    s7 = spu_add(s7, b7);
    p += 16;
  } while (p != end);

  return reduce8_to_double(s0, s1, s2, s3, s4, s5, s6, s7);
}

static inline vector double sum_vecs(const vector float *p, uint32_t nvecs) {
  vector float s0 = spu_splats(0.0f);
  vector float s1 = spu_splats(0.0f);
  vector float s2 = spu_splats(0.0f);
  vector float s3 = spu_splats(0.0f);
  vector float s4 = spu_splats(0.0f);
  vector float s5 = spu_splats(0.0f);
  vector float s6 = spu_splats(0.0f);
  vector float s7 = spu_splats(0.0f);

  while (nvecs >= 8u) {
    s0 = spu_add(s0, p[0]);
    s1 = spu_add(s1, p[1]);
    s2 = spu_add(s2, p[2]);
    s3 = spu_add(s3, p[3]);
    s4 = spu_add(s4, p[4]);
    s5 = spu_add(s5, p[5]);
    s6 = spu_add(s6, p[6]);
    s7 = spu_add(s7, p[7]);
    p += 8;
    nvecs -= 8u;
  }
  while (nvecs > 0u) {
    s0 = spu_add(s0, *p++);
    nvecs--;
  }

  return reduce8_to_double(s0, s1, s2, s3, s4, s5, s6, s7);
}

static inline void store_partial(const cb_ctrl_t *c, float partial) {
  out_slot = spu_insert(partial, spu_splats(0.0f), 0);
  __asm__ volatile("" ::: "memory");
  mfc_put(&out_slot, c->ea_out[0] + (uint64_t)c->spe_index * 16ULL, 16u, 0u, 0u, 0u);
  mfc_write_tag_mask(1u);
  mfc_read_tag_status_all();
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t n = c->n;
  uint32_t spe = c->spe_index;
  uint32_t nspe = c->spe_count;

  if (n == 0 || nspe == 0 || spe >= nspe) {
    store_partial(c, 0.0f);
    return 0;
  }

  uint64_t ea_start = c->ea_in[0];
  uint64_t ea_end   = ea_start + (n << 2);

  /* Align inter-SPE boundaries to 128-byte cache lines while clamping DMA
     extents to the enclosing 16-byte blocks of [ea_start, ea_end). */
  uint64_t line_start = ea_start >> 7;
  uint64_t line_end   = (ea_end + 127ULL) >> 7;
  uint64_t num_lines  = line_end - line_start;

  uint64_t my_off = 0, my_lines = 0;
  cb_slice(num_lines, spe, nspe, &my_off, &my_lines);

  if (my_lines == 0) {
    store_partial(c, 0.0f);
    return 0;
  }

  uint64_t my_ea_lo = (line_start + my_off) << 7;
  uint64_t my_ea_hi = (line_start + my_off + my_lines) << 7;

  uint64_t live_lo = my_ea_lo < ea_start ? ea_start : my_ea_lo;
  uint64_t live_hi = my_ea_hi > ea_end   ? ea_end   : my_ea_hi;

  uint64_t dma_start = live_lo & ~15ULL;
  uint64_t dma_end   = (live_hi + 15ULL) & ~15ULL;

  uint32_t lead_floats = (uint32_t)((live_lo - dma_start) >> 2);
  uint32_t tail_floats = (uint32_t)((dma_end - live_hi) >> 2);

  uint64_t cur_ea = dma_start;
  uint64_t rem    = dma_end - dma_start;

  uint32_t slot_bytes[NBUF];
  uint32_t in_flight = 0u;
  uint32_t head = 0u;
  uint32_t tail = 0u;
  uint32_t cap  = CHUNK_BYTES - (uint32_t)(dma_start & 127u);

  /* Prime the 4-buffer DMA pipeline. */
  while (rem > 0 && in_flight < NBUF) {
    uint32_t cb = (rem < cap) ? (uint32_t)rem : cap;
    mfc_get(dma_buf[head], cur_ea, cb, head, 0u, 0u);
    slot_bytes[head] = cb;
    cur_ea += cb;
    rem -= cb;
    cap = CHUNK_BYTES;
    head = (head + 1u) & (NBUF - 1u);
    in_flight++;
  }

  vector double vtotal = spu_splats(0.0);
  const vector float vzero = spu_splats(0.0f);

  /* First chunk: may have leading pad and may also be the final chunk. */
  {
    mfc_write_tag_mask(1u << tail);
    mfc_read_tag_status_all();
    __asm__ volatile("" ::: "memory");

    uint32_t cb = slot_bytes[tail];
    uint32_t nvecs = cb >> 4;
    if (lead_floats) {
      dma_buf[tail][0] = spu_sel(vzero, dma_buf[tail][0], lead_mask[lead_floats]);
    }
    if (rem == 0 && in_flight == 1u && tail_floats) {
      dma_buf[tail][nvecs - 1u] = spu_sel(vzero, dma_buf[tail][nvecs - 1u], tail_mask[tail_floats]);
    }

    if (cb == CHUNK_BYTES) {
      vtotal = spu_add(vtotal, sum_16k(dma_buf[tail]));
    } else {
      vtotal = spu_add(vtotal, sum_vecs(dma_buf[tail], nvecs));
    }

    if (rem > 0) {
      __asm__ volatile("" ::: "memory");
      uint32_t ncb = (rem < CHUNK_BYTES) ? (uint32_t)rem : CHUNK_BYTES;
      mfc_get(dma_buf[tail], cur_ea, ncb, tail, 0u, 0u);
      slot_bytes[tail] = ncb;
      cur_ea += ncb;
      rem -= ncb;
    } else {
      in_flight--;
    }
    tail = (tail + 1u) & (NBUF - 1u);
  }

  /* Steady-state full 16 KiB streaming loop. */
  while (rem > 0) {
    mfc_write_tag_mask(1u << tail);
    mfc_read_tag_status_all();
    __asm__ volatile("" ::: "memory");

    vtotal = spu_add(vtotal, sum_16k(dma_buf[tail]));

    __asm__ volatile("" ::: "memory");
    uint32_t ncb = (rem < CHUNK_BYTES) ? (uint32_t)rem : CHUNK_BYTES;
    mfc_get(dma_buf[tail], cur_ea, ncb, tail, 0u, 0u);
    slot_bytes[tail] = ncb;
    cur_ea += ncb;
    rem -= ncb;
    tail = (tail + 1u) & (NBUF - 1u);
  }

  /* Drain remaining in-flight buffers (all except the last are full 16 KiB). */
  while (in_flight > 1u) {
    mfc_write_tag_mask(1u << tail);
    mfc_read_tag_status_all();
    __asm__ volatile("" ::: "memory");

    vtotal = spu_add(vtotal, sum_16k(dma_buf[tail]));

    tail = (tail + 1u) & (NBUF - 1u);
    in_flight--;
  }

  if (in_flight == 1u) {
    mfc_write_tag_mask(1u << tail);
    mfc_read_tag_status_all();
    __asm__ volatile("" ::: "memory");

    uint32_t cb = slot_bytes[tail];
    uint32_t nvecs = cb >> 4;
    if (tail_floats) {
      dma_buf[tail][nvecs - 1u] = spu_sel(vzero, dma_buf[tail][nvecs - 1u], tail_mask[tail_floats]);
    }
    if (cb == CHUNK_BYTES) {
      vtotal = spu_add(vtotal, sum_16k(dma_buf[tail]));
    } else {
      vtotal = spu_add(vtotal, sum_vecs(dma_buf[tail], nvecs));
    }
  }

  double total = spu_extract(vtotal, 0) + spu_extract(vtotal, 1);
  store_partial(c, (float)total);
  return 0;
}
