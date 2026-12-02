#include "cb_kernel.h"
#include "cb_dma.h"
#include <stdint.h>
#include <string.h>

#define BLOCK_KEYS       8192u
#define WORK_KEYS        (2u * BLOCK_KEYS)
#define OUT_KEYS         2048u
#define MAX_RUNS         256u
#define MAX_SPE          6u
#define SAMPLE_CAP       1024u
#define SAMPLE_STRIDE    4096u
#define GLOBAL_BUF_KEYS  2048u
#define IO_BYTES         16000u

typedef union {
  struct {
    uint32_t a[BLOCK_KEYS];
    uint32_t b[BLOCK_KEYS];
  } s;
  uint32_t m[WORK_KEYS];
} work_t;

typedef struct {
  uint32_t *buf;
  uint64_t ea;
  uint32_t left;
  uint32_t pos;
  uint32_t avail;
  uint32_t capacity;
} stream_t;

static work_t work __attribute__((aligned(128)));
static uint32_t histogram[2048] __attribute__((aligned(128)));
static uint32_t samples_all[MAX_SPE * SAMPLE_CAP] __attribute__((aligned(128)));
static stream_t streams[MAX_RUNS] __attribute__((aligned(128)));
static int heap[MAX_RUNS] __attribute__((aligned(128)));

static uint64_t area_a, area_b;
static uint32_t run_begin[MAX_SPE], run_length[MAX_SPE];
static uint32_t sample_step[MAX_SPE], sample_count[MAX_SPE];

static void wait_tag(void) {
  mfc_write_tag_mask(2u);
  mfc_read_tag_status_all();
}

static void span_get_words(void *dst, uint64_t ea, uint32_t words) {
  unsigned char *p = (unsigned char *)dst;
  uint32_t bytes = words * 4u;
  while (bytes) {
    uint32_t n = bytes > IO_BYTES ? IO_BYTES : bytes;
    cb_span_get(p, ea, n);
    p += n;
    ea += n;
    bytes -= n;
  }
}

static void put_padded_words(const void *src, uint64_t ea, uint32_t words) {
  uint32_t padded = (words + 3u) & ~3u;
  cb_xfer(1, (void *)src, ea, padded * 4u);
}

static void slice_words(uint64_t n, uint32_t spe, uint32_t nspe,
                        uint32_t *begin, uint32_t *end) {
  uint64_t b = ((n * spe) / nspe) & ~3ull;
  uint64_t e;
  if (spe + 1u == nspe)
    e = n;
  else
    e = ((n * (spe + 1u)) / nspe) & ~3ull;
  *begin = (uint32_t)b;
  *end = (uint32_t)e;
}

/* The single word per SPE is reused for all phases.  A later phase number
   also satisfies an earlier barrier. */
static void spe_barrier(const cb_ctrl_t *c, uint32_t phase) {
  uint32_t flag[4] __attribute__((aligned(16)));
  uint32_t hdr[4 * MAX_SPE] __attribute__((aligned(16)));
  uint32_t i, nspe = c->spe_count;

  flag[0] = phase;
  flag[1] = flag[2] = flag[3] = 0;
  mfc_put(flag, c->ea_scratch + 16ull * c->spe_index, 16, 1, 0, 0);
  wait_tag();

  for (;;) {
    uint32_t okay = 1;
    mfc_get(hdr, c->ea_scratch, nspe * 16u, 1, 0, 0);
    wait_tag();
    for (i = 0; i < nspe; ++i) {
      if (hdr[4u * i] < phase) {
        okay = 0;
        break;
      }
    }
    if (okay)
      break;
  }
}

static void radix_block(uint32_t count) {
  uint32_t *src = work.s.a;
  uint32_t *dst = work.s.b;
  uint32_t pass;

  for (pass = 0; pass < 3; ++pass) {
    uint32_t bits = pass == 2u ? 10u : 11u;
    uint32_t shift = pass * 11u;
    uint32_t mask = (1u << bits) - 1u;
    uint32_t bins = 1u << bits;
    uint32_t i, sum = 0;

    memset(histogram, 0, bins * sizeof(uint32_t));
    for (i = 0; i < count; ++i)
      ++histogram[(src[i] >> shift) & mask];

    for (i = 0; i < bins; ++i) {
      uint32_t old = histogram[i];
      histogram[i] = sum;
      sum += old;
    }

    for (i = 0; i < count; ++i) {
      uint32_t key = src[i];
      dst[histogram[(key >> shift) & mask]++] = key;
    }

    {
      uint32_t *tmp = src;
      src = dst;
      dst = tmp;
    }
  }

  /* Three swaps leave the sorted block in work.s.b. */
  if (src != work.s.a) {
    /* No copy is needed; the caller obtains the pointer through this store. */
    work.m[0] = work.m[0];
  }
}

/* Radix sort and return the buffer containing the result. */
static uint32_t *sort_block(uint32_t count) {
  uint32_t *src = work.s.a;
  uint32_t *dst = work.s.b;
  uint32_t pass;

  for (pass = 0; pass < 3; ++pass) {
    uint32_t bits = pass == 2u ? 10u : 11u;
    uint32_t shift = pass * 11u;
    uint32_t mask = (1u << bits) - 1u;
    uint32_t bins = 1u << bits;
    uint32_t i, sum = 0;

    memset(histogram, 0, bins * sizeof(uint32_t));
    for (i = 0; i < count; ++i)
      ++histogram[(src[i] >> shift) & mask];
    for (i = 0; i < bins; ++i) {
      uint32_t old = histogram[i];
      histogram[i] = sum;
      sum += old;
    }
    for (i = 0; i < count; ++i) {
      uint32_t key = src[i];
      dst[histogram[(key >> shift) & mask]++] = key;
    }
    {
      uint32_t *tmp = src;
      src = dst;
      dst = tmp;
    }
  }
  return src;
}

static void stream_load(stream_t *s) {
  uint32_t n = s->left;
  if (n > s->capacity)
    n = s->capacity;
  cb_span_get(s->buf, s->ea, n * 4u);
  s->pos = 0;
  s->avail = n;
  s->left -= n;
  s->ea += (uint64_t)n * 4u;
}

static void min_heap_push(int *h, uint32_t *hn, int v) {
  uint32_t i = (*hn)++;
  h[i] = v;
  while (i) {
    uint32_t p = (i - 1u) >> 1;
    int a = h[p], b = h[i];
    if (streams[a].buf[streams[a].pos] <= streams[b].buf[streams[b].pos])
      break;
    h[p] = b;
    h[i] = a;
    i = p;
  }
}

static void min_heap_down(int *h, uint32_t hn) {
  uint32_t i = 0;
  for (;;) {
    uint32_t l = i * 2u + 1u;
    uint32_t r, best;
    if (l >= hn)
      break;
    r = l + 1u;
    best = l;
    if (r < hn) {
      int a = h[l], b = h[r];
      if (streams[b].buf[streams[b].pos] < streams[a].buf[streams[a].pos])
        best = r;
    }
    {
      int a = h[i], b = h[best];
      if (streams[a].buf[streams[a].pos] <= streams[b].buf[streams[b].pos])
        break;
      h[i] = b;
      h[best] = a;
    }
    i = best;
  }
}

static uint32_t choose_sample_step(uint32_t count) {
  uint32_t step = 128;
  while ((count + step - 1u) / step > SAMPLE_CAP)
    step <<= 1;
  return step;
}

/* Merge the BLOCK_KEYS-sized runs of this SPE from A into one run in B.
   While doing so, retain a small, exactly positioned sample table. */
static void local_merge(uint32_t spe, uint32_t begin, uint32_t count) {
  uint32_t nr = (count + BLOCK_KEYS - 1u) / BLOCK_KEYS;
  uint32_t per = (WORK_KEYS - OUT_KEYS) / nr;
  uint32_t i, hn = 0, done = 0, oc = 0, ns = 0;
  uint32_t step = choose_sample_step(count);
  uint32_t *out;

  if (per > 256u)
    per = 256u;
  per &= ~3u;
  out = work.m + nr * per;

  for (i = 0; i < nr; ++i) {
    uint32_t left = count - i * BLOCK_KEYS;
    stream_t *s = &streams[i];
    if (left > BLOCK_KEYS)
      left = BLOCK_KEYS;
    s->buf = work.m + i * per;
    s->ea = area_a + (uint64_t)(begin + i * BLOCK_KEYS) * 4u;
    s->left = left;
    s->capacity = per;
    stream_load(s);
    min_heap_push(heap, &hn, (int)i);
  }

  while (done + oc < count) {
    int v = heap[0];
    stream_t *s = &streams[v];
    uint32_t key = s->buf[s->pos];
    uint32_t index = done + oc;

    out[oc++] = key;
    if ((index & (step - 1u)) == 0 && ns < SAMPLE_CAP)
      samples_all[spe * SAMPLE_CAP + ns++] = key;

    ++s->pos;
    --s->avail;
    if (s->avail == 0) {
      if (s->left)
        stream_load(s);
      else {
        --hn;
        heap[0] = heap[hn];
      }
    }
    if (hn)
      min_heap_down(heap, hn);

    if (oc == OUT_KEYS) {
      put_padded_words(out, area_b + (uint64_t)(begin + done) * 4u, oc);
      done += oc;
      oc = 0;
    }
  }

  if (oc) {
    uint32_t padded = (oc + 3u) & ~3u;
    for (i = oc; i < padded; ++i)
      out[i] = 0xffffffffu;
    put_padded_words(out, area_b + (uint64_t)(begin + done) * 4u, oc);
  }

  sample_step[spe] = step;
  sample_count[spe] = ns;
}

/* Locate lower_bound (upper==0) or upper_bound (upper!=1) in one sorted
   run.  Samples reduce the main-memory search to at most one small window. */
static uint32_t run_bound(uint32_t s, uint32_t value, int upper) {
  uint32_t len = run_length[s];
  uint32_t ns = sample_count[s];
  uint32_t step = sample_step[s];
  const uint32_t *sm = samples_all + s * SAMPLE_CAP;
  uint32_t lo, hi, j, start, end, bytes;
  uint32_t *w = work.m;

  if (!len)
    return 0;

  lo = 0;
  hi = ns;
  while (lo < hi) {
    uint32_t mid = (lo + hi) >> 1;
    int go_right = upper ? (sm[mid] <= value) : (sm[mid] < value);
    if (go_right)
      lo = mid + 1u;
    else
      hi = mid;
  }
  j = lo;
  start = j ? (j - 1u) * step : 0u;
  end = start + step;
  if (end > len)
    end = len;
  bytes = (end - start) * 4u;
  if (bytes)
    cb_span_get(w, area_b + (uint64_t)(run_begin[s] + start) * 4u, bytes);

  lo = 0;
  hi = end - start;
  while (lo < hi) {
    uint32_t mid = (lo + hi) >> 1;
    int go_right = upper ? (w[mid] <= value) : (w[mid] < value);
    if (go_right)
      lo = mid + 1u;
    else
      hi = mid;
  }
  return start + lo;
}

/* Find positions in all sorted runs whose concatenated k-way merge starts
   at global rank target.  Equal keys are divided in source-SPE order. */
static void select_positions(uint32_t target, uint32_t nspe, uint32_t *pos) {
  uint32_t s;
  uint64_t less, rem;
  uint32_t lower[MAX_SPE];
  uint32_t lo = 0, hi = 0xffffffffu;

  if (target == 0) {
    for (s = 0; s < nspe; ++s)
      pos[s] = 0;
    return;
  }

  while (lo < hi) {
    uint32_t mid = lo + (uint32_t)(((uint64_t)hi - lo) >> 1);
    uint64_t count = 0;
    for (s = 0; s < nspe; ++s)
      count += run_bound(s, mid, 1);
    if (count > target)
      hi = mid;
    else
      lo = mid + 1u;
  }

  less = 0;
  for (s = 0; s < nspe; ++s) {
    lower[s] = run_bound(s, lo, 0);
    less += lower[s];
  }
  rem = (uint64_t)target - less;

  for (s = 0; s < nspe; ++s) {
    uint32_t up = run_bound(s, lo, 1);
    uint32_t take = up - lower[s];
    if ((uint64_t)take > rem)
      take = (uint32_t)rem;
    pos[s] = lower[s] + take;
    rem -= take;
  }
}

static void global_merge(uint32_t nspe, uint32_t out_begin, uint32_t out_count) {
  uint32_t starts[MAX_SPE], ends[MAX_SPE];
  uint32_t s, hn = 0, done = 0, oc = 0;
  uint32_t *out = work.m + nspe * GLOBAL_BUF_KEYS;

  select_positions(out_begin, nspe, starts);
  select_positions(out_begin + out_count, nspe, ends);

  for (s = 0; s < nspe; ++s) {
    stream_t *st = &streams[s];
    st->buf = work.m + s * GLOBAL_BUF_KEYS;
    st->ea = area_b + (uint64_t)(run_begin[s] + starts[s]) * 4u;
    st->left = ends[s] - starts[s];
    st->capacity = GLOBAL_BUF_KEYS;
    st->avail = 0;
    st->pos = 0;
    if (st->left) {
      stream_load(st);
      min_heap_push(heap, &hn, (int)s);
    }
  }

  while (done + oc < out_count) {
    int v = heap[0];
    stream_t *st = &streams[v];
    out[oc++] = st->buf[st->pos];

    ++st->pos;
    --st->avail;
    if (st->avail == 0) {
      if (st->left)
        stream_load(st);
      else {
        --hn;
        heap[0] = heap[hn];
      }
    }
    if (hn)
      min_heap_down(heap, hn);

    if (oc == OUT_KEYS) {
      put_padded_words(out, area_a + (uint64_t)(out_begin + done) * 4u, oc);
      done += oc;
      oc = 0;
    }
  }

  if (oc) {
    uint32_t padded = (oc + 3u) & ~3u;
    uint32_t i;
    for (i = oc; i < padded; ++i)
      out[i] = 0xffffffffu;
    put_padded_words(out, area_a + (uint64_t)(out_begin + done) * 4u, oc);
  }
}

/* Copy A to the possibly unaligned output.  Only whole, aligned 16-byte
   output blocks are divided among SPEs, so read/modify/write edge blocks
   cannot race with another SPE. */
static void copy_output(const cb_ctrl_t *c, uint32_t n) {
  uint64_t ea = c->ea_out[0];
  uint64_t total = (uint64_t)n * 4u;
  uint64_t head = (16u - (ea & 15u)) & 15u;
  uint64_t tail_start, interior, blocks, bb, bc;
  uint32_t spe = c->spe_index, nspe = c->spe_count;

  if (head > total)
    head = total;
  tail_start = head + ((total - head) & ~15ull);
  interior = tail_start - head;
  blocks = interior / 16u;
  cb_slice(blocks, spe, nspe, &bb, &bc);

  if (spe == 0) {
    if (head) {
      cb_span_get(work.m, area_a, (unsigned int)head);
      cb_span_put(work.m, ea, (unsigned int)head);
    }
    if (total > tail_start) {
      unsigned int tail = (unsigned int)(total - tail_start);
      cb_span_get(work.m, area_a + tail_start, tail);
      cb_span_put(work.m, ea + tail_start, tail);
    }
  }

  {
    uint64_t off = head + bb * 16u;
    uint64_t left = bc * 16u;
    while (left) {
      unsigned int bytes = left > IO_BYTES ? IO_BYTES : (unsigned int)left;
      cb_span_get(work.m, area_a + off, bytes);
      cb_xfer(1, work.m, ea + off, bytes);
      off += bytes;
      left -= bytes;
    }
  }
}

int cb_kernel(const cb_ctrl_t *c) {
  uint32_t n = (uint32_t)c->n;
  uint32_t spe = c->spe_index, nspe = c->spe_count;
  uint32_t begin, end, count, off, i;
  uint32_t npad = (n + 3u) & ~3u;
  uint32_t out_begin, out_end;

  area_a = c->ea_scratch + 256u;
  area_b = area_a + (uint64_t)npad * 4u;
  slice_words(n, spe, nspe, &begin, &end);
  count = end - begin;

  for (i = 0; i < nspe; ++i) {
    uint32_t b, e;
    slice_words(n, i, nspe, &b, &e);
    run_begin[i] = b;
    run_length[i] = e - b;
    sample_step[i] = choose_sample_step(e - b);
    sample_count[i] = e > b ? (e - b + sample_step[i] - 1u) / sample_step[i] : 0u;
  }

  /* Form sorted, fixed-size runs in scratch A. */
  for (off = 0; off < count; off += BLOCK_KEYS) {
    uint32_t len = count - off;
    uint32_t padded;
    uint32_t *sorted;
    if (len > BLOCK_KEYS)
      len = BLOCK_KEYS;
    span_get_words(work.s.a, c->ea_in[0] + (uint64_t)(begin + off) * 4u, len);
    sorted = sort_block(len);
    padded = (len + 3u) & ~3u;
    for (i = len; i < padded; ++i)
      sorted[i] = 0xffffffffu;
    put_padded_words(sorted, area_a + (uint64_t)(begin + off) * 4u, len);
  }

  local_merge(spe, begin, count);

  /* A's initial runs are dead now.  Reuse its beginning for sample metadata. */
  spe_barrier(c, 1);
  {
    uint32_t ns = sample_count[spe];
    uint32_t padded = (ns + 3u) & ~3u;
    for (i = ns; i < padded; ++i)
      samples_all[spe * SAMPLE_CAP + i] = 0;
    if (padded)
      cb_xfer(1, samples_all + spe * SAMPLE_CAP,
              area_a + spe * SAMPLE_STRIDE, padded * 4u);
  }
  spe_barrier(c, 2);

  cb_xfer(0, samples_all, area_a, nspe * SAMPLE_STRIDE);
  /* Nobody may overwrite the metadata in A until every SPE has fetched it. */
  spe_barrier(c, 3);

  slice_words(n, spe, nspe, &out_begin, &out_end);
  global_merge(nspe, out_begin, out_end - out_begin);

  spe_barrier(c, 4);
  copy_output(c, n);
  return 0;
}
