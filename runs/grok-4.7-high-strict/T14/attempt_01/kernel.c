#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>

/* CSR SpMV: y[i] = sum_t val[t] * x[colidx[t]].
   Rows are split on 16-byte boundaries so SPEs never share an output line.
   When x fits in one 32K-float tile it is a single streaming pass. Wider
   problems tile x; a narrow band keeps one sliding window and DMA-fetches
   the rare column that falls outside it. */

enum {
  XN = 32768,
  SLOT = 1024,
  RMAX = 1024,
  MISS_BUDGET = 2048,
  BAND_CUT = 12000,
  MODE_FAST = 0,
  MODE_FILTER = 1,
  MODE_FIX = 2,
  TAG_X = 0,
  TAG_RP = 16,
  TAG_Y = 17,
  TAG_COL = 18,
  TAG_VAL = 20,
  TAG_XL = 22
};

static float xbuf[XN + 8] __attribute__((aligned(128)));
static uint32_t colbuf[2][SLOT + 8] __attribute__((aligned(128)));
static float valbuf[2][SLOT + 8] __attribute__((aligned(128)));
static float ybuf[RMAX + 4] __attribute__((aligned(128)));
static uint32_t rpbuf[RMAX + 16] __attribute__((aligned(128)));
static float edge_tmp[4] __attribute__((aligned(128)));
static float xline[4] __attribute__((aligned(128)));

typedef char cb_ls_budget_ok[(
    sizeof(xbuf) + sizeof(colbuf) + sizeof(valbuf) + sizeof(ybuf) +
    sizeof(rpbuf) + sizeof(edge_tmp) + sizeof(xline)) <= 170000 ? 1 : -1];

static uint64_t g_ea_rp, g_ea_col, g_ea_val, g_ea_x, g_ea_y;
static uint32_t g_n;
static uint32_t g_misses;
static uint32_t xcache_slot;
static int xcache_ok;

static void dma_wait_mask(uint32_t mask) {
  if (mask == 0u) return;
  mfc_write_tag_mask(mask);
  mfc_read_tag_status_all();
  __asm__ __volatile__("" ::: "memory");
}

static void dma_get_bytes(void *dst, uint64_t ea, uint32_t bytes, uint32_t tag0) {
  unsigned char *p = (unsigned char *)dst;
  uint32_t off = 0;
  while (off < bytes) {
    uint32_t wave = 0;
    uint32_t mask = 0;
    while (off < bytes && wave < 8u) {
      uint32_t chunk = bytes - off;
      if (chunk > 16384u) chunk = 16384u;
      mfc_get((volatile void *)(p + off), ea + off, chunk, tag0 + wave, 0, 0);
      mask |= 1u << (tag0 + wave);
      off += chunk;
      wave++;
    }
    dma_wait_mask(mask);
  }
}

static void dma_put_bytes(const void *src, uint64_t ea, uint32_t bytes, uint32_t tag0) {
  unsigned char *p;
  uint32_t off = 0;
  __asm__ __volatile__("" ::: "memory");
  p = (unsigned char *)src;
  while (off < bytes) {
    uint32_t wave = 0;
    uint32_t mask = 0;
    while (off < bytes && wave < 8u) {
      uint32_t chunk = bytes - off;
      if (chunk > 16384u) chunk = 16384u;
      mfc_put((volatile void *)(p + off), ea + off, chunk, tag0 + wave, 0, 0);
      mask |= 1u << (tag0 + wave);
      off += chunk;
      wave++;
    }
    dma_wait_mask(mask);
  }
}

/* Element `index` covered by one 16-byte-aligned DMA. Returns the
   element skip from the start of the local buffer. */
static uint32_t prep(uint64_t base, uint32_t index, uint32_t count,
                    uint64_t *ea_al, uint32_t *bytes) {
  uint64_t ea = base + (uint64_t)index * 4ull;
  uint64_t al = ea & ~15ull;
  uint32_t skip_b = (uint32_t)(ea - al);
  uint32_t raw = skip_b + count * 4u;
  *ea_al = al;
  *bytes = (raw + 15u) & ~15u;
  return skip_b >> 2;
}

static void load_x_range(uint32_t lo, uint32_t xn) {
  uint32_t dma_n;
  uint64_t ea;
  if (xn == 0u) return;
  dma_n = (xn + 3u) & ~3u;
  if (dma_n > (uint32_t)XN + 4u) dma_n = (uint32_t)XN;
  ea = g_ea_x + (uint64_t)lo * 4ull;
  dma_get_bytes(xbuf, ea, dma_n * 4u, TAG_X);
}

static float x_at(uint32_t col) {
  uint32_t slot, sub;
  uint64_t ea;
  if (col >= g_n) return 0.f;
  slot = col & ~3u;
  sub = col - slot;
  if (!xcache_ok || slot != xcache_slot) {
    ea = g_ea_x + (uint64_t)slot * 4ull;
    mfc_get((volatile void *)xline, ea, 16u, TAG_XL, 0, 0);
    dma_wait_mask(1u << TAG_XL);
    xcache_slot = slot;
    xcache_ok = 1;
  }
  return xline[sub];
}

static uint32_t *load_rp(uint32_t row0, uint32_t nrows) {
  uint64_t ea;
  uint32_t bytes, skip;
  skip = prep(g_ea_rp, row0, nrows + 1u, &ea, &bytes);
  dma_get_bytes(rpbuf, ea, bytes, TAG_RP);
  return rpbuf + skip;
}

static void zero_y(uint32_t n) {
  uint32_t i = 0;
  for (; i + 3u < n; i += 4u) {
    ybuf[i] = 0.f;
    ybuf[i + 1u] = 0.f;
    ybuf[i + 2u] = 0.f;
    ybuf[i + 3u] = 0.f;
  }
  for (; i < n; i++) ybuf[i] = 0.f;
}

static void load_y_buf(uint32_t row, uint32_t nrows) {
  uint32_t done = 0;
  while (done < nrows) {
    uint32_t left = nrows - done;
    uint64_t ea = g_ea_y + (uint64_t)(row + done) * 4ull;
    uint32_t skip, space, take, i;
    uint64_t ea_al;
    if (((ea & 15ull) == 0ull) && left >= 4u) {
      uint32_t n4 = left & ~3u;
      if (n4 > 4096u) n4 = 4096u;
      dma_get_bytes(ybuf + done, ea, n4 * 4u, TAG_Y);
      done += n4;
      continue;
    }
    skip = (uint32_t)(ea & 15ull) >> 2;
    space = 4u - skip;
    take = left < space ? left : space;
    ea_al = ea & ~15ull;
    mfc_get((volatile void *)edge_tmp, ea_al, 16u, TAG_Y, 0, 0);
    dma_wait_mask(1u << TAG_Y);
    for (i = 0; i < take; i++) ybuf[done + i] = edge_tmp[skip + i];
    done += take;
  }
}

static void store_y(uint32_t row, uint32_t nrows) {
  uint32_t done = 0;
  while (done < nrows) {
    uint32_t left = nrows - done;
    uint64_t ea = g_ea_y + (uint64_t)(row + done) * 4ull;
    uint32_t skip, space, take, i;
    uint64_t ea_al;
    if (((ea & 15ull) == 0ull) && left >= 4u) {
      uint32_t n4 = left & ~3u;
      if (n4 > 4096u) n4 = 4096u;
      dma_put_bytes(ybuf + done, ea, n4 * 4u, TAG_Y);
      done += n4;
      continue;
    }
    skip = (uint32_t)(ea & 15ull) >> 2;
    space = 4u - skip;
    take = left < space ? left : space;
    ea_al = ea & ~15ull;
    mfc_get((volatile void *)edge_tmp, ea_al, 16u, TAG_Y, 0, 0);
    dma_wait_mask(1u << TAG_Y);
    for (i = 0; i < take; i++) edge_tmp[skip + i] = ybuf[done + i];
    __asm__ __volatile__("" ::: "memory");
    mfc_put((volatile void *)edge_tmp, ea_al, 16u, TAG_Y, 0, 0);
    dma_wait_mask(1u << TAG_Y);
    done += take;
  }
}

/* Each SPE owns [spe * base, (spe+1) * base) with base a multiple of 4.
   The last SPE takes the tail through n, so the only ragged output line
   is the final one and no quadword is written by two SPEs. */
static void my_slice(uint32_t n, uint32_t spe, uint32_t nspe,
                     uint32_t *begin, uint32_t *count) {
  uint32_t base, start;
  if (nspe == 0u || spe >= nspe || n == 0u) {
    *begin = 0;
    *count = 0;
    return;
  }
  base = (n / nspe) & ~3u;
  if (spe + 1u == nspe) {
    start = spe * base;
    *begin = start;
    *count = (start < n) ? (n - start) : 0u;
    return;
  }
  start = spe * base;
  if (start >= n || base == 0u) {
    *begin = 0;
    *count = 0;
    return;
  }
  *begin = start;
  *count = base;
  if (start + base > n) *count = n - start;
}

static uint32_t chunk_rows(uint32_t row, uint32_t limit) {
  uint32_t n = limit - row;
  if (n > (uint32_t)RMAX) n = (uint32_t)RMAX;
  if (row + n < limit) n &= ~3u;
  if (n == 0u) n = limit - row;
  return n;
}

static int issue_pair(int slot, uint32_t index, uint32_t count,
                      uint32_t *skip_c, uint32_t *skip_v) {
  uint64_t ea_c, ea_v;
  uint32_t bc, bv;
  __asm__ __volatile__("" ::: "memory");
  if (count == 0u) {
    *skip_c = 0u;
    *skip_v = 0u;
    return 0;
  }
  *skip_c = prep(g_ea_col, index, count, &ea_c, &bc);
  *skip_v = prep(g_ea_val, index, count, &ea_v, &bv);
  if (bc > 16384u || bv > 16384u) {
    dma_get_bytes(colbuf[slot], ea_c, bc, (uint32_t)TAG_COL + (uint32_t)slot);
    dma_get_bytes(valbuf[slot], ea_v, bv, (uint32_t)TAG_VAL + (uint32_t)slot);
    return 0;
  }
  mfc_get((volatile void *)colbuf[slot], ea_c, bc,
          (unsigned)(TAG_COL + slot), 0, 0);
  mfc_get((volatile void *)valbuf[slot], ea_v, bv,
          (unsigned)(TAG_VAL + slot), 0, 0);
  return 1;
}

static void wait_slot(int slot) {
  uint32_t mask = (1u << (TAG_COL + slot)) | (1u << (TAG_VAL + slot));
  dma_wait_mask(mask);
}

static int any_out(const uint32_t *c, uint32_t n, uint32_t lo, uint32_t xn) {
  uint32_t k = 0;
  for (; k + 3u < n; k += 4u) {
    uint32_t d0 = c[k] - lo;
    uint32_t d1 = c[k + 1u] - lo;
    uint32_t d2 = c[k + 2u] - lo;
    uint32_t d3 = c[k + 3u] - lo;
    if (__builtin_expect((d0 >= xn) | (d1 >= xn) | (d2 >= xn) | (d3 >= xn), 0))
      return 1;
  }
  for (; k < n; k++) {
    if (__builtin_expect((c[k] - lo) >= xn, 0)) return 1;
  }
  return 0;
}

static float dot_fast(const float *v, const uint32_t *c, uint32_t n, uint32_t lo) {
  float a0 = 0.f, a1 = 0.f, a2 = 0.f, a3 = 0.f, a;
  uint32_t k = 0;
  for (; k + 3u < n; k += 4u) {
    a0 += v[k] * xbuf[c[k] - lo];
    a1 += v[k + 1u] * xbuf[c[k + 1u] - lo];
    a2 += v[k + 2u] * xbuf[c[k + 2u] - lo];
    a3 += v[k + 3u] * xbuf[c[k + 3u] - lo];
  }
  a = (a0 + a1) + (a2 + a3);
  for (; k < n; k++) a += v[k] * xbuf[c[k] - lo];
  return a;
}

/* Branchless: an index outside the resident tile contributes +0. */
static inline float filt_term(float v, uint32_t col, uint32_t lo, uint32_t xn) {
  uint32_t d = col - lo;
  uint32_t m = 0u - (uint32_t)(d < xn);
  union { float f; uint32_t u; } t;
  t.f = v * xbuf[d & m];
  t.u &= m;
  return t.f;
}

static float dot_filt(const float *v, const uint32_t *c, uint32_t n,
                      uint32_t lo, uint32_t xn) {
  float a0 = 0.f, a1 = 0.f, a2 = 0.f, a3 = 0.f, a;
  uint32_t k = 0;
  for (; k + 3u < n; k += 4u) {
    a0 += filt_term(v[k], c[k], lo, xn);
    a1 += filt_term(v[k + 1u], c[k + 1u], lo, xn);
    a2 += filt_term(v[k + 2u], c[k + 2u], lo, xn);
    a3 += filt_term(v[k + 3u], c[k + 3u], lo, xn);
  }
  a = (a0 + a1) + (a2 + a3);
  for (; k < n; k++) a += filt_term(v[k], c[k], lo, xn);
  return a;
}

static int dot_fix(float *acc, const float *v, const uint32_t *c, uint32_t n,
                   uint32_t lo, uint32_t xn) {
  float a = *acc;
  uint32_t k;
  for (k = 0; k < n; k++) {
    uint32_t col = c[k];
    uint32_t d = col - lo;
    float xv;
    if (__builtin_expect(d < xn, 1)) {
      xv = xbuf[d];
    } else {
      g_misses++;
      if (g_misses > (uint32_t)MISS_BUDGET) return 1;
      xv = x_at(col);
    }
    a += v[k] * xv;
  }
  *acc = a;
  return 0;
}

static void rows4_z8_fast(float *a, const float *v, const uint32_t *c, uint32_t lo) {
  float a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
  uint32_t k;
  for (k = 0; k < 8u; k++) {
    a0 += v[k] * xbuf[c[k] - lo];
    a1 += v[8u + k] * xbuf[c[8u + k] - lo];
    a2 += v[16u + k] * xbuf[c[16u + k] - lo];
    a3 += v[24u + k] * xbuf[c[24u + k] - lo];
  }
  a[0] = a0;
  a[1] = a1;
  a[2] = a2;
  a[3] = a3;
}

static void rows4_z8_filt(float *a, const float *v, const uint32_t *c,
                          uint32_t lo, uint32_t xn) {
  float a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
  uint32_t k;
  for (k = 0; k < 8u; k++) {
    a0 += filt_term(v[k], c[k], lo, xn);
    a1 += filt_term(v[8u + k], c[8u + k], lo, xn);
    a2 += filt_term(v[16u + k], c[16u + k], lo, xn);
    a3 += filt_term(v[24u + k], c[24u + k], lo, xn);
  }
  a[0] = a0;
  a[1] = a1;
  a[2] = a2;
  a[3] = a3;
}

static void rows4_var(float *a, const float *v, const uint32_t *c, uint32_t z,
                      uint32_t lo, int filt, uint32_t xn) {
  uint32_t z2 = z * 2u;
  uint32_t z3 = z2 + z;
  float a0 = a[0], a1 = a[1], a2 = a[2], a3 = a[3];
  uint32_t k;
  for (k = 0; k < z; k++) {
    if (filt) {
      a0 += filt_term(v[k], c[k], lo, xn);
      a1 += filt_term(v[z + k], c[z + k], lo, xn);
      a2 += filt_term(v[z2 + k], c[z2 + k], lo, xn);
      a3 += filt_term(v[z3 + k], c[z3 + k], lo, xn);
    } else {
      a0 += v[k] * xbuf[c[k] - lo];
      a1 += v[z + k] * xbuf[c[z + k] - lo];
      a2 += v[z2 + k] * xbuf[c[z2 + k] - lo];
      a3 += v[z3 + k] * xbuf[c[z3 + k] - lo];
    }
  }
  a[0] = a0;
  a[1] = a1;
  a[2] = a2;
  a[3] = a3;
}

static int is_uniform(const uint32_t *rp, uint32_t nrows, uint32_t *zout) {
  uint32_t z, i;
  z = rp[1] - rp[0];
  for (i = 1; i < nrows; i++) {
    if ((rp[i + 1u] - rp[i]) != z) return 0;
  }
  *zout = z;
  return 1;
}

static void consume_group(const uint32_t *rp, uint32_t rel, uint32_t nr,
                          uint32_t n0, const uint32_t *cbase, const float *vbase,
                          uint32_t xlo, uint32_t xn, int filt) {
  uint32_t z = 0;
  uint32_t i = 0;
  int uni;
  if (nr == 0u) return;
  uni = is_uniform(rp + rel, nr, &z);
  if (uni) {
    if (z == 0u) return;
    if (z == 8u && !filt) {
      for (; i + 3u < nr; i += 4u) {
        float a[4];
        a[0] = ybuf[rel + i];
        a[1] = ybuf[rel + i + 1u];
        a[2] = ybuf[rel + i + 2u];
        a[3] = ybuf[rel + i + 3u];
        rows4_z8_fast(a, vbase + i * 8u, cbase + i * 8u, xlo);
        ybuf[rel + i] = a[0];
        ybuf[rel + i + 1u] = a[1];
        ybuf[rel + i + 2u] = a[2];
        ybuf[rel + i + 3u] = a[3];
      }
    } else if (z == 8u && filt) {
      for (; i + 3u < nr; i += 4u) {
        float a[4];
        a[0] = ybuf[rel + i];
        a[1] = ybuf[rel + i + 1u];
        a[2] = ybuf[rel + i + 2u];
        a[3] = ybuf[rel + i + 3u];
        rows4_z8_filt(a, vbase + i * 8u, cbase + i * 8u, xlo, xn);
        ybuf[rel + i] = a[0];
        ybuf[rel + i + 1u] = a[1];
        ybuf[rel + i + 2u] = a[2];
        ybuf[rel + i + 3u] = a[3];
      }
    } else {
      for (; i + 3u < nr; i += 4u) {
        float a[4];
        a[0] = ybuf[rel + i];
        a[1] = ybuf[rel + i + 1u];
        a[2] = ybuf[rel + i + 2u];
        a[3] = ybuf[rel + i + 3u];
        rows4_var(a, vbase + i * z, cbase + i * z, z, xlo, filt, xn);
        ybuf[rel + i] = a[0];
        ybuf[rel + i + 1u] = a[1];
        ybuf[rel + i + 2u] = a[2];
        ybuf[rel + i + 3u] = a[3];
      }
    }
    for (; i < nr; i++) {
      const float *vv = vbase + i * z;
      const uint32_t *cc = cbase + i * z;
      if (filt) ybuf[rel + i] += dot_filt(vv, cc, z, xlo, xn);
      else ybuf[rel + i] += dot_fast(vv, cc, z, xlo);
    }
    return;
  }
  for (i = 0; i < nr; i++) {
    uint32_t a = rp[rel + i];
    uint32_t b = rp[rel + i + 1u];
    uint32_t ln;
    const uint32_t *cc;
    const float *vv;
    if (b <= a || a < n0) continue;
    ln = b - a;
    cc = cbase + (a - n0);
    vv = vbase + (a - n0);
    if (filt) ybuf[rel + i] += dot_filt(vv, cc, ln, xlo, xn);
    else ybuf[rel + i] += dot_fast(vv, cc, ln, xlo);
  }
}

static int consume_fix(const uint32_t *rp, uint32_t rel, uint32_t nr,
                       uint32_t n0, const uint32_t *cbase, const float *vbase,
                       uint32_t xlo, uint32_t xn) {
  uint32_t i;
  for (i = 0; i < nr; i++) {
    uint32_t a = rp[rel + i];
    uint32_t b = rp[rel + i + 1u];
    uint32_t ln;
    if (b <= a || a < n0) continue;
    ln = b - a;
    if (dot_fix(&ybuf[rel + i], vbase + (a - n0), cbase + (a - n0), ln, xlo, xn))
      return 1;
  }
  return 0;
}

static int take_group(const uint32_t *rp, uint32_t nrows, uint32_t *r,
                      uint32_t *rel, uint32_t *nr, uint32_t *n0, uint32_t *nnz) {
  uint32_t row, base, cnt;
  row = *r;
  if (row >= nrows) return 0;
  if ((rp[row + 1u] - rp[row]) > (uint32_t)SLOT) return 0;
  base = rp[row];
  cnt = 0;
  while (row + cnt < nrows) {
    uint32_t need = rp[row + cnt + 1u] - base;
    if (need > (uint32_t)SLOT) break;
    cnt++;
  }
  if (cnt == 0u) return 0;
  *rel = row;
  *nr = cnt;
  *n0 = base;
  *nnz = rp[row + cnt] - base;
  *r = row + cnt;
  return 1;
}

static int long_row(const uint32_t *rp, uint32_t rel, uint32_t xlo, uint32_t xn,
                    int mode) {
  uint32_t n0 = rp[rel];
  uint32_t nnz = rp[rel + 1u] - n0;
  float acc = ybuf[rel];
  uint32_t done = 0;
  while (done < nnz) {
    uint32_t chunk = nnz - done;
    uint32_t sc = 0, sv = 0;
    int pend;
    const uint32_t *c;
    const float *v;
    if (chunk > (uint32_t)SLOT) chunk = (uint32_t)SLOT;
    pend = issue_pair(0, n0 + done, chunk, &sc, &sv);
    if (pend) wait_slot(0);
    c = colbuf[0] + sc;
    v = valbuf[0] + sv;
    if (mode == MODE_FIX && any_out(c, chunk, xlo, xn)) {
      if (dot_fix(&acc, v, c, chunk, xlo, xn)) return 1;
    } else if (mode == MODE_FILTER) {
      acc += dot_filt(v, c, chunk, xlo, xn);
    } else {
      acc += dot_fast(v, c, chunk, xlo);
    }
    done += chunk;
  }
  ybuf[rel] = acc;
  return 0;
}

static int stream_db(uint32_t *r, const uint32_t *rp, uint32_t nrows,
                     uint32_t xlo, uint32_t xn, int mode) {
  uint32_t rel, nr, n0, nnz, sc = 0, sv = 0;
  int pend, cur;
  if (!take_group(rp, nrows, r, &rel, &nr, &n0, &nnz)) return 0;
  cur = 0;
  pend = issue_pair(0, n0, nnz, &sc, &sv);
  for (;;) {
    uint32_t nrel = 0, nnr = 0, nn0 = 0, nnnz = 0, nsc = 0, nsv = 0;
    int has_next, nxt, next_pend = 0;
    int dirty = 0;
    has_next = take_group(rp, nrows, r, &nrel, &nnr, &nn0, &nnnz);
    nxt = cur ^ 1;
    if (has_next) next_pend = issue_pair(nxt, nn0, nnnz, &nsc, &nsv);
    if (pend) wait_slot(cur);
    if (mode == MODE_FIX && nnz != 0u)
      dirty = any_out(colbuf[cur] + sc, nnz, xlo, xn);
    if (dirty) {
      if (consume_fix(rp, rel, nr, n0, colbuf[cur] + sc, valbuf[cur] + sv,
                      xlo, xn)) {
        if (has_next && next_pend) wait_slot(nxt);
        return 1;
      }
    } else {
      consume_group(rp, rel, nr, n0, colbuf[cur] + sc, valbuf[cur] + sv,
                    xlo, xn, mode == MODE_FILTER);
    }
    if (!has_next) break;
    cur = nxt;
    rel = nrel;
    nr = nnr;
    n0 = nn0;
    nnz = nnnz;
    sc = nsc;
    sv = nsv;
    pend = next_pend;
  }
  return 0;
}

static int stream_rows(const uint32_t *rp, uint32_t nrows, uint32_t xlo,
                       uint32_t xn, int mode) {
  uint32_t r = 0;
  while (r < nrows) {
    uint32_t mark;
    if ((rp[r + 1u] - rp[r]) > (uint32_t)SLOT) {
      if (long_row(rp, r, xlo, xn, mode)) return 1;
      r++;
      continue;
    }
    mark = r;
    if (stream_db(&r, rp, nrows, xlo, xn, mode)) return 1;
    if (r == mark) {
      if (long_row(rp, r, xlo, xn, mode)) return 1;
      r++;
    }
  }
  return 0;
}

static int process_block(uint32_t row, uint32_t nrows, uint32_t xlo, uint32_t xn,
                         int mode, int load_y) {
  const uint32_t *rp;
  if (nrows == 0u) return 0;
  g_misses = 0;
  rp = load_rp(row, nrows);
  if (load_y) load_y_buf(row, nrows);
  else zero_y(nrows);
  if (stream_rows(rp, nrows, xlo, xn, mode)) return 1;
  store_y(row, nrows);
  return 0;
}

static void run_tiled(uint32_t begin, uint32_t end) {
  uint32_t n = g_n;
  uint32_t tiles, t;
  if (n == 0u || begin >= end) return;
  tiles = n / (uint32_t)XN + ((n % (uint32_t)XN) ? 1u : 0u);
  for (t = 0; t < tiles; t++) {
    uint32_t lo = t * (uint32_t)XN;
    uint32_t xn = (uint32_t)XN;
    uint32_t row;
    int mode;
    if (lo >= n) break;
    if (xn > n - lo) xn = n - lo;
    load_x_range(lo, xn);
    mode = (lo == 0u && xn == n) ? MODE_FAST : MODE_FILTER;
    for (row = begin; row < end;) {
      uint32_t nrows = chunk_rows(row, end);
      process_block(row, nrows, lo, xn, mode, t != 0u);
      row += nrows;
    }
  }
}

/* Half-width of a diagonal band, or 0xFFFFFFFF if the sample is not one.
   A handful of far columns are tolerated; the compute path fetches those. */
static uint32_t detect_w(uint32_t begin, uint32_t count) {
  uint32_t offs[3];
  uint32_t ns = 0;
  uint32_t max_in = 0;
  uint32_t outliers = 0;
  uint32_t total = 0;
  uint32_t s;
  offs[ns++] = 0;
  if (count > 96u) offs[ns++] = count / 2u;
  if (count > 192u) offs[ns++] = count - 48u;
  for (s = 0; s < ns; s++) {
    uint32_t rs = begin + offs[s];
    uint32_t rn = 48u;
    const uint32_t *rp;
    uint32_t n0, n1, nnz, skip, lim, r;
    uint64_t ea;
    uint32_t bytes;
    const uint32_t *c;
    if (rs >= begin + count) continue;
    if (rs + rn > begin + count) rn = begin + count - rs;
    if (rn == 0u) continue;
    rp = load_rp(rs, rn);
    n0 = rp[0];
    n1 = rp[rn];
    if (n1 < n0) return 0xFFFFFFFFu;
    nnz = n1 - n0;
    if (nnz == 0u) continue;
    if (nnz > (uint32_t)SLOT) nnz = (uint32_t)SLOT;
    skip = prep(g_ea_col, n0, nnz, &ea, &bytes);
    dma_get_bytes(colbuf[0], ea, bytes, TAG_COL);
    c = colbuf[0] + skip;
    lim = n0 + nnz;
    for (r = 0; r < rn; r++) {
      uint32_t a = rp[r];
      uint32_t b = rp[r + 1u];
      uint32_t row = rs + r;
      uint32_t k;
      if (b < a || a < n0) continue;
      if (a >= lim) break;
      if (b > lim) b = lim;
      for (k = a; k < b; k++) {
        uint32_t col = c[k - n0];
        uint32_t dev = (col > row) ? (col - row) : (row - col);
        total++;
        if (dev > (uint32_t)BAND_CUT) {
          outliers++;
          if (outliers > 48u) return 0xFFFFFFFFu;
        } else if (dev > max_in) {
          max_in = dev;
        }
      }
    }
  }
  if (total == 0u) return 0xFFFFFFFFu;
  if (outliers > 48u) return 0xFFFFFFFFu;
  return max_in;
}

static void run_band(uint32_t begin, uint32_t end, uint32_t B) {
  uint32_t row = begin;
  while (row < end) {
    uint32_t lo_raw = (row > B) ? (row - B) : 0u;
    uint32_t lo = lo_raw & ~3u;
    uint32_t xn = (uint32_t)XN;
    uint32_t row_hi;
    int mode;
    if ((uint64_t)lo + xn > (uint64_t)g_n) xn = g_n - lo;
    if (xn == 0u) {
      run_tiled(row, end);
      return;
    }
    if ((uint64_t)lo + xn >= (uint64_t)g_n) {
      row_hi = end;
    } else if (xn <= B) {
      run_tiled(row, end);
      return;
    } else {
      row_hi = lo + xn - B;
      if (row_hi > end) row_hi = end;
    }
    if (row_hi < end) {
      uint32_t aligned = row_hi & ~3u;
      if (aligned > row) row_hi = aligned;
    }
    if (row_hi <= row) {
      run_tiled(row, end);
      return;
    }
    load_x_range(lo, xn);
    mode = (lo == 0u && xn == g_n) ? MODE_FAST : MODE_FIX;
    while (row < row_hi) {
      uint32_t nrows = chunk_rows(row, row_hi);
      if (process_block(row, nrows, lo, xn, mode, 0)) {
        run_tiled(row, end);
        return;
      }
      row += nrows;
    }
  }
}

int cb_kernel(const cb_ctrl_t *c) {
  uint32_t n = (uint32_t)c->n;
  uint32_t begin, count, end, B;
  g_ea_rp = c->ea_in[0];
  g_ea_col = c->ea_in[1];
  g_ea_val = c->ea_in[2];
  g_ea_x = c->ea_in[3];
  g_ea_y = c->ea_out[0];
  g_n = n;
  xcache_ok = 0;
  my_slice(n, c->spe_index, c->spe_count, &begin, &count);
  if (count == 0u || n == 0u) return 0;
  end = begin + count;
  if (n <= (uint32_t)XN) {
    run_tiled(begin, end);
    return 0;
  }
  B = detect_w(begin, count);
  if (B != 0xFFFFFFFFu) run_band(begin, end, B);
  else run_tiled(begin, end);
  return 0;
}
