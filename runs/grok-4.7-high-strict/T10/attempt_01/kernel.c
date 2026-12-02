#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>

#define BLOCK     16384u
#define MAX_RUNS  128u
#define TAG       1u

static uint32_t ls[2 * BLOCK] __attribute__((aligned(128)));
static uint32_t bounce[4096] __attribute__((aligned(128)));
static uint32_t g_hist[2048] __attribute__((aligned(128)));
static uint32_t io_tmp[8] __attribute__((aligned(128)));
static uint32_t bslots[32] __attribute__((aligned(128)));

static uint32_t rn_pos[MAX_RUNS];
static uint32_t rn_end[MAX_RUNS];
static uint32_t rn_wpos[MAX_RUNS];
static uint32_t rn_wlen[MAX_RUNS];
static uint32_t *rn_ptr[MAX_RUNS];
static uint64_t rn_ea[MAX_RUNS];

static uint64_t g_base[8];
static uint32_t g_begin[8];
static uint32_t g_count[8];
static uint32_t g_nspe;

static uint32_t *g_pool;
static uint32_t g_out_cap;
static uint32_t g_win;
static uint32_t g_stride;

typedef struct {
  uint32_t val;
  uint32_t run;
} hnode_t;

static hnode_t heap[MAX_RUNS];

static void dma_wait(uint32_t tag) {
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
  __asm__ volatile("" ::: "memory");
}

static void dma_get(void *lsa, uint64_t ea, uint32_t size) {
  if (!size) return;
  mfc_get(lsa, ea, size, TAG, 0, 0);
  dma_wait(TAG);
}

static void dma_put(void *lsa, uint64_t ea, uint32_t size) {
  if (!size) return;
  mfc_put(lsa, ea, size, TAG, 0, 0);
  dma_wait(TAG);
}

static uint32_t load_u32(uint64_t ea) {
  uint64_t base = ea & ~15ull;
  uint32_t skip = (uint32_t)(ea - base);
  uint32_t need = (skip + 4u + 15u) & ~15u;
  dma_get(io_tmp, base, need);
  uint32_t v;
  __builtin_memcpy(&v, (unsigned char *)io_tmp + skip, 4);
  return v;
}

static uint32_t legal_sz(uint64_t ea, uint32_t n) {
  if (n >= 8u && (ea & 7ull) == 0ull) return 8u;
  if (n >= 4u && (ea & 3ull) == 0ull) return 4u;
  if (n >= 2u && (ea & 1ull) == 0ull) return 2u;
  return 1u;
}

static void put_small(const unsigned char *src, uint64_t ea, uint32_t sz) {
  __builtin_memcpy(io_tmp, src, sz);
  dma_put(io_tmp, ea, sz);
}

static void write_bytes(const unsigned char *src, uint64_t ea, uint32_t nbytes) {
  while (nbytes && (ea & 15ull)) {
    uint32_t room = 16u - (uint32_t)(ea & 15ull);
    uint32_t n = nbytes < room ? nbytes : room;
    uint32_t sz = legal_sz(ea, n);
    put_small(src, ea, sz);
    src += sz;
    ea += sz;
    nbytes -= sz;
  }
  while (nbytes >= 16u) {
    uint32_t sz = nbytes & ~15u;
    if (sz > 16384u) sz = 16384u;
    if (((uintptr_t)src & 15u) == 0u) {
      dma_put((void *)src, ea, sz);
    } else {
      __builtin_memcpy(bounce, src, sz);
      dma_put(bounce, ea, sz);
    }
    src += sz;
    ea += sz;
    nbytes -= sz;
  }
  while (nbytes) {
    uint32_t sz = legal_sz(ea, nbytes);
    put_small(src, ea, sz);
    src += sz;
    ea += sz;
    nbytes -= sz;
  }
}

static void write_words(const uint32_t *src, uint64_t ea, uint32_t nwords) {
  if (!nwords) return;
  write_bytes((const unsigned char *)src, ea, nwords << 2);
}

static void read_block(uint32_t *dst, uint64_t ea, uint32_t nwords) {
  uint32_t done = 0;
  while (done < nwords) {
    uint64_t e = ea + ((uint64_t)done << 2);
    uint32_t skip = (uint32_t)(e & 15ull);
    uint32_t room = 16384u - skip;
    uint32_t max_take = room >> 2;
    uint32_t left = nwords - done;
    uint32_t take = left < max_take ? left : max_take;
    uint32_t bytes = take << 2;
    uint32_t need = (skip + bytes + 15u) & ~15u;
    if (need > 16384u) {
      take--;
      continue;
    }
    if (skip == 0u && (((uintptr_t)(dst + done) & 15u) == 0u)) {
      uint32_t fast = take & ~3u;
      if (fast) {
        dma_get(dst + done, e, fast << 2);
        done += fast;
        continue;
      }
    }
    if (!need) need = 16u;
    dma_get(bounce, e & ~15ull, need);
    __builtin_memcpy(dst + done, (unsigned char *)bounce + skip, bytes);
    done += take;
  }
}

static void radix_pass(uint32_t *restrict src, uint32_t *restrict dst,
                       uint32_t n, uint32_t shift, uint32_t nb, uint32_t mask) {
  uint32_t i, sum;
  for (i = 0; i < nb; i++) g_hist[i] = 0;
  i = 0;
  {
    uint32_t n4 = n & ~3u;
    for (; i < n4; i += 4u) {
      uint32_t k0 = src[i];
      uint32_t k1 = src[i + 1u];
      uint32_t k2 = src[i + 2u];
      uint32_t k3 = src[i + 3u];
      g_hist[(k0 >> shift) & mask]++;
      g_hist[(k1 >> shift) & mask]++;
      g_hist[(k2 >> shift) & mask]++;
      g_hist[(k3 >> shift) & mask]++;
    }
  }
  for (; i < n; i++) g_hist[(src[i] >> shift) & mask]++;
  sum = 0;
  for (i = 0; i < nb; i++) {
    uint32_t t = g_hist[i];
    g_hist[i] = sum;
    sum += t;
  }
  i = 0;
  {
    uint32_t n4 = n & ~3u;
    for (; i < n4; i += 4u) {
      uint32_t k0 = src[i];
      uint32_t k1 = src[i + 1u];
      uint32_t k2 = src[i + 2u];
      uint32_t k3 = src[i + 3u];
      dst[g_hist[(k0 >> shift) & mask]++] = k0;
      dst[g_hist[(k1 >> shift) & mask]++] = k1;
      dst[g_hist[(k2 >> shift) & mask]++] = k2;
      dst[g_hist[(k3 >> shift) & mask]++] = k3;
    }
  }
  for (; i < n; i++) {
    uint32_t k = src[i];
    dst[g_hist[(k >> shift) & mask]++] = k;
  }
}

/* 11+11+10 LSD radix. Result lands in b. */
static uint32_t *radix3(uint32_t *a, uint32_t *b, uint32_t n) {
  radix_pass(a, b, n, 0u, 2048u, 2047u);
  radix_pass(b, a, n, 11u, 2048u, 2047u);
  radix_pass(a, b, n, 22u, 1024u, 1023u);
  return b;
}

static void barrier_publish(uint64_t ea_flags, uint32_t spe, uint32_t nspe,
                            uint32_t phase, uint32_t which) {
  uint64_t ea_info = ea_flags + 128ull;
  uint32_t s;
  /* Info line first, then the phase flag, so a visible flag means which is stable. */
  io_tmp[0] = which;
  io_tmp[1] = which;
  io_tmp[2] = which;
  io_tmp[3] = which;
  dma_put(io_tmp, ea_info + ((uint64_t)spe << 4), 16u);
  io_tmp[0] = phase;
  io_tmp[1] = phase;
  io_tmp[2] = phase;
  io_tmp[3] = phase;
  dma_put(io_tmp, ea_flags + ((uint64_t)spe << 4), 16u);
  for (;;) {
    uint32_t ok = 1u;
    dma_get(bslots, ea_flags, nspe << 4);
    for (s = 0; s < nspe; s++) {
      if (bslots[s * 4u] < phase) {
        ok = 0u;
        break;
      }
    }
    if (ok) break;
    for (s = 0; s < 64u; s++) __asm__ volatile("" ::: "memory");
  }
  dma_get(bslots, ea_info, nspe << 4);
}

static void sift_down(uint32_t n, uint32_t i) {
  for (;;) {
    uint32_t l = i * 2u + 1u;
    uint32_t r = l + 1u;
    uint32_t m = i;
    if (l < n && (heap[l].val < heap[m].val ||
                  (heap[l].val == heap[m].val && heap[l].run < heap[m].run)))
      m = l;
    if (r < n && (heap[r].val < heap[m].val ||
                  (heap[r].val == heap[m].val && heap[r].run < heap[m].run)))
      m = r;
    if (m == i) break;
    {
      hnode_t t = heap[i];
      heap[i] = heap[m];
      heap[m] = t;
    }
    i = m;
  }
}

static void heap_build(uint32_t n) {
  uint32_t i = n >> 1;
  while (i) {
    i--;
    sift_down(n, i);
  }
}

static void setup_windows(uint32_t nruns) {
  uint32_t pool_words = BLOCK * 2u;
  uint32_t out_cap = 4096u;
  uint32_t remain, stride, win;
  if (!nruns) nruns = 1u;
  if (out_cap + nruns * 8u > pool_words) out_cap = 1024u;
  remain = pool_words - out_cap;
  stride = remain / nruns;
  stride &= ~3u;
  if (stride < 8u) stride = 8u;
  win = stride - 4u;
  if (win > 4092u) {
    win = 4092u;
    stride = 4096u;
  }
  if (out_cap + nruns * stride > pool_words) {
    out_cap = pool_words - nruns * stride;
    out_cap &= ~3u;
  }
  g_pool = ls;
  g_out_cap = out_cap;
  g_win = win;
  g_stride = stride;
}

static void refill(uint32_t r) {
  uint32_t left = rn_end[r] - rn_pos[r];
  uint32_t take = left < g_win ? left : g_win;
  uint64_t ea = rn_ea[r] + ((uint64_t)rn_pos[r] << 2);
  uint32_t skip = (uint32_t)(ea & 15ull);
  uint32_t bytes = take << 2;
  uint32_t need = (skip + bytes + 15u) & ~15u;
  uint32_t *base = g_pool + g_out_cap + r * g_stride;
  if (!need) need = 16u;
  dma_get(base, ea & ~15ull, need);
  if (skip) __builtin_memmove(base, (unsigned char *)base + skip, bytes);
  rn_ptr[r] = base;
  rn_wlen[r] = take;
  rn_wpos[r] = 0;
  rn_pos[r] += take;
}

static void kway(uint32_t nruns, uint64_t dest_base, uint32_t out_index) {
  uint32_t hn = 0, oc = 0, r;
  uint32_t *out;
  setup_windows(nruns);
  out = g_pool;
  for (r = 0; r < nruns; r++) {
    if (rn_pos[r] >= rn_end[r]) continue;
    refill(r);
    heap[hn].val = rn_ptr[r][0];
    heap[hn].run = r;
    hn++;
  }
  heap_build(hn);
  while (hn) {
    hnode_t top = heap[0];
    uint32_t wp;
    out[oc++] = top.val;
    if (oc == g_out_cap) {
      write_words(out, dest_base + ((uint64_t)out_index << 2), oc);
      out_index += oc;
      oc = 0;
    }
    r = top.run;
    wp = rn_wpos[r] + 1u;
    if (wp >= rn_wlen[r]) {
      if (rn_pos[r] >= rn_end[r]) {
        hn--;
        if (!hn) break;
        heap[0] = heap[hn];
        sift_down(hn, 0);
        continue;
      }
      refill(r);
      heap[0].val = rn_ptr[r][0];
      heap[0].run = r;
      sift_down(hn, 0);
      continue;
    }
    rn_wpos[r] = wp;
    heap[0].val = rn_ptr[r][wp];
    sift_down(hn, 0);
  }
  if (oc) write_words(out, dest_base + ((uint64_t)out_index << 2), oc);
}

static uint32_t bound_run(uint32_t s, uint32_t V, int upper) {
  uint32_t lo = 0, hi = g_count[s];
  uint64_t base = g_base[s] + ((uint64_t)g_begin[s] << 2);
  while (lo < hi) {
    uint32_t mid = lo + ((hi - lo) >> 1);
    uint32_t val = load_u32(base + ((uint64_t)mid << 2));
    int go = upper ? (val <= V) : (val < V);
    if (go) lo = mid + 1u;
    else hi = mid;
  }
  return g_begin[s] + lo;
}

static uint32_t count_le(uint32_t V) {
  uint32_t c = 0, s;
  for (s = 0; s < g_nspe; s++) c += bound_run(s, V, 1) - g_begin[s];
  return c;
}

static uint32_t value_at_rank(uint32_t rank) {
  uint32_t lo = 0, hi = 0xFFFFFFFFu;
  while (lo < hi) {
    uint32_t mid = lo + (uint32_t)(((uint64_t)hi - (uint64_t)lo) >> 1);
    if (count_le(mid) <= rank) {
      if (mid == 0xFFFFFFFFu) return mid;
      lo = mid + 1u;
    } else {
      hi = mid;
    }
  }
  return lo;
}

static void cursors_for_rank(uint32_t rank, uint32_t *idx) {
  uint32_t s, total = 0, V, lt, dup;
  for (s = 0; s < g_nspe; s++) total += g_count[s];
  if (rank == 0u) {
    for (s = 0; s < g_nspe; s++) idx[s] = g_begin[s];
    return;
  }
  if (rank >= total) {
    for (s = 0; s < g_nspe; s++) idx[s] = g_begin[s] + g_count[s];
    return;
  }
  V = value_at_rank(rank);
  lt = V ? count_le(V - 1u) : 0u;
  dup = rank - lt;
  for (s = 0; s < g_nspe; s++) {
    uint32_t lb = bound_run(s, V, 0);
    uint32_t ub = bound_run(s, V, 1);
    uint32_t eq = ub - lb;
    uint32_t skip = dup < eq ? dup : eq;
    dup -= skip;
    idx[s] = lb + skip;
  }
}

/* Sort this SPE's slice. Returns which scratch buffer holds the sorted run
   (0 = buf0, 1 = buf1). When nspe == 1 the sorted keys are written to ea_out
   and the return value is unused. */
static int sort_slice(uint64_t ea_in, uint64_t ea_out, uint64_t ea_buf0,
                      uint64_t ea_buf1, uint32_t begin, uint32_t count,
                      uint32_t nspe) {
  uint32_t nruns, r, off;
  if (!count) return 0;
  nruns = (count + BLOCK - 1u) / BLOCK;
  if (nruns == 1u) {
    uint32_t *sorted;
    uint64_t dest;
    read_block(ls, ea_in + ((uint64_t)begin << 2), count);
    sorted = radix3(ls, ls + BLOCK, count);
    dest = (nspe == 1u) ? ea_out : ea_buf0;
    write_words(sorted, dest + ((uint64_t)begin << 2), count);
    return 0;
  }
  for (r = 0; r < nruns; r++) {
    uint32_t len = BLOCK;
    uint32_t *sorted;
    off = r * BLOCK;
    if (off + len > count) len = count - off;
    read_block(ls, ea_in + ((uint64_t)(begin + off) << 2), len);
    sorted = radix3(ls, ls + BLOCK, len);
    write_words(sorted, ea_buf0 + ((uint64_t)(begin + off) << 2), len);
  }
  for (r = 0; r < nruns; r++) {
    uint32_t len = BLOCK;
    off = r * BLOCK;
    if (off + len > count) len = count - off;
    rn_ea[r] = ea_buf0;
    rn_pos[r] = begin + off;
    rn_end[r] = begin + off + len;
  }
  if (nspe == 1u) {
    kway(nruns, ea_out, begin);
    return 0;
  }
  kway(nruns, ea_buf1, begin);
  return 1;
}

int cb_kernel(const cb_ctrl_t *c) {
  uint32_t spe = c->spe_index;
  uint32_t nspe = c->spe_count;
  uint64_t n64 = c->n;
  uint64_t begin64, count64;
  uint32_t begin, count, which, s;
  uint64_t buf_bytes, ea_buf0, ea_buf1, ea_flags, ea_in, ea_out;
  uint32_t cs[8], ce[8];

  if (!nspe || !n64) return 0;

  cb_slice(n64, spe, nspe, &begin64, &count64);
  begin = (uint32_t)begin64;
  count = (uint32_t)count64;

  buf_bytes = ((n64 + 3ull) & ~3ull) << 2;
  ea_buf0 = c->ea_scratch;
  ea_buf1 = c->ea_scratch + buf_bytes;
  ea_flags = (c->ea_scratch + buf_bytes * 2ull + 15ull) & ~15ull;
  ea_in = c->ea_in[0];
  ea_out = c->ea_out[0];

  which = (uint32_t)sort_slice(ea_in, ea_out, ea_buf0, ea_buf1, begin, count, nspe);
  if (nspe == 1u) return 0;

  barrier_publish(ea_flags, spe, nspe, 1u, which);

  g_nspe = nspe;
  for (s = 0; s < nspe; s++) {
    uint64_t b, cnt;
    cb_slice(n64, s, nspe, &b, &cnt);
    g_begin[s] = (uint32_t)b;
    g_count[s] = (uint32_t)cnt;
    g_base[s] = bslots[s * 4u] ? ea_buf1 : ea_buf0;
  }
  if (!count) return 0;

  cursors_for_rank(begin, cs);
  cursors_for_rank(begin + count, ce);
  for (s = 0; s < nspe; s++) {
    rn_ea[s] = g_base[s];
    rn_pos[s] = cs[s];
    rn_end[s] = ce[s];
  }
  kway(nspe, ea_out, begin);
  return 0;
}
