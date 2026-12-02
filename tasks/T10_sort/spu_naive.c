#include "cb_kernel.h"
#include "cb_dma.h"
#include <stdint.h>
static uint32_t tile[1024] __attribute__((aligned(16)));
static uint32_t get_u32(unsigned long long ea) {
  uint32_t v;
  cb_span_get(&v, ea, 4);
  return v;
}
static void put_u32(unsigned long long ea, uint32_t v) {
  cb_span_put(&v, ea, 4);
}
static void owned(const cb_ctrl_t *c, unsigned spe, uint64_t *b, uint64_t *n) {
  uint64_t vb, vc;
  cb_slice(c->n / 4ull, spe, c->spe_count, &vb, &vc);
  *b = vb * 4ull;
  *n = vc * 4ull;
  if (spe + 1u == c->spe_count) *n += c->n & 3ull;
}
static unsigned long long t10_alt_base(const cb_ctrl_t *c) {
  uint64_t elems = (c->n + 3ull) & ~3ull;
  return c->ea_scratch + (elems + 4ull) * 4ull;
}
static unsigned long long t10_flag_base(const cb_ctrl_t *c) {
  return c->ea_scratch + c->scratch_bytes - 256ull;
}
static void radix_slice(const cb_ctrl_t *c, uint64_t begin, uint64_t count) {
  unsigned pass;
  unsigned long long cur = c->ea_in[0] + begin * 4ull;
  unsigned long long tmp = c->ea_scratch + begin * 4ull;
  unsigned long long alt = t10_alt_base(c) + begin * 4ull;
  for (pass = 0; pass < 4; pass++) {
    uint32_t cnt[256], off[256], k;
    uint64_t i;
    unsigned sh = pass * 8;
    unsigned long long dest = (pass & 1) ? alt : tmp;
    for (k = 0; k < 256; k++) cnt[k] = 0;
    for (i = 0; i < count; ) {
      uint64_t take = count - i, t;
      if (take > 1024) take = 1024;
      cb_xfer(0, tile, cur + i * 4ull, (unsigned int)((take * 4ull + 15ull) & ~15ull));
      for (t = 0; t < take; t++) cnt[(tile[t] >> sh) & 255u]++;
      i += take;
    }
    off[0] = 0;
    for (k = 1; k < 256; k++) off[k] = off[k - 1] + cnt[k - 1];
    for (i = 0; i < count; ) {
      uint64_t take = count - i, t;
      if (take > 1024) take = 1024;
      cb_xfer(0, tile, cur + i * 4ull, (unsigned int)((take * 4ull + 15ull) & ~15ull));
      for (t = 0; t < take; t++) {
        uint32_t v = tile[t];
        put_u32(dest + (uint64_t)off[(v >> sh) & 255u]++ * 4ull, v);
      }
      i += take;
    }
    cur = dest;
  }
  {
    uint64_t i;
    for (i = 0; i < count; ) {
      uint64_t take = count - i;
      unsigned int bytes, dma;
      if (take > 1024) take = 1024;
      bytes = (unsigned int)(take * 4ull);
      dma = (bytes + 15u) & ~15u;
      cb_xfer(0, tile, alt + i * 4ull, dma);
      cb_span_put(tile, tmp + i * 4ull, bytes);
      i += take;
    }
  }
}
static void wait_sorted(const cb_ctrl_t *c) {
  uint32_t slot[4] __attribute__((aligned(16)));
  unsigned long long fbase = t10_flag_base(c);
  unsigned s;
  slot[0] = 1; slot[1] = 0; slot[2] = 0; slot[3] = 0;
  cb_xfer(1, slot, fbase + (unsigned long long)c->spe_index * 16ull, 16);
  for (s = 0; s < c->spe_count; s++) {
    do { cb_xfer(0, slot, fbase + (unsigned long long)s * 16ull, 16); } while (slot[0] != 1u);
  }
}
int cb_kernel(const cb_ctrl_t *c) {
  uint64_t begin, count, lens[6], offs[6], idx[6], produced;
  unsigned s, ns = c->spe_count, qn = 0;
  uint32_t quad[4] __attribute__((aligned(16)));
  owned(c, c->spe_index, &begin, &count);
  radix_slice(c, begin, count);
  wait_sorted(c);
  for (s = 0; s < ns; s++) {
    uint64_t b, n;
    owned(c, s, &b, &n);
    lens[s] = n;
    offs[s] = b;
    idx[s] = 0;
  }
  produced = 0;
  while (produced < begin + count) {
    unsigned best = ns;
    uint32_t bestv = 0;
    for (s = 0; s < ns; s++) if (idx[s] < lens[s]) {
      uint32_t v = get_u32(c->ea_scratch + (offs[s] + idx[s]) * 4ull);
      if (best == ns || v < bestv) { best = s; bestv = v; }
    }
    if (best == ns) return 1;
    if (produced >= begin) {
      quad[qn++] = bestv;
      if (qn == 4) {
        cb_xfer(1, quad, c->ea_out[0] + (produced + 1ull - 4ull) * 4ull, 16);
        qn = 0;
      }
    }
    idx[best]++;
    produced++;
  }
  if (qn) {
    unsigned long long ea = c->ea_out[0] + (begin + count - qn) * 4ull;
    uint32_t tmp[4] __attribute__((aligned(16)));
    unsigned k;
    cb_xfer(0, tmp, ea, 16);
    for (k = 0; k < qn; k++) tmp[k] = quad[k];
    cb_xfer(1, tmp, ea, 16);
  }
  return 0;
}
