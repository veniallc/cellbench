#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include "cb_kernel.h"

/* 64-tap FIR. 32 outputs per step, 8 independent accumulators so the
   6-cycle fma latency stays full. Taps are applied in groups of four:
   one aligned quadword plus three byte-rotates, which balances the
   odd pipe (shuffle/load) against the even pipe (fma). */

typedef vector float __attribute__((__may_alias__)) v4f;
typedef vector unsigned char __attribute__((__may_alias__)) v16u;

#define TAPS  64
#define CHUNK 4096
#define XRAW  17408

static vector float hvec[TAPS] __attribute__((aligned(128)));
static float hscal[TAPS] __attribute__((aligned(16)));

static unsigned char xmem[2][XRAW] __attribute__((aligned(128)));
static unsigned char rawmem[2][XRAW] __attribute__((aligned(128)));
static float ymem[CHUNK] __attribute__((aligned(128)));
static unsigned char ystage[2][CHUNK * 4] __attribute__((aligned(128)));
static unsigned char edge[2][32] __attribute__((aligned(16)));

static vector unsigned char shpat[16];
static unsigned char shbytes[16][16] __attribute__((aligned(16)));
static unsigned char patterns_ready;

static uint32_t meta_skip[2];
static uint32_t meta_nbytes[2];
static uint32_t meta_direct[2];

static inline void dma_barrier(void)
{
  __asm__ __volatile__("" ::: "memory");
}

static inline void dma_get_blk(void *ls, uint64_t ea, uint32_t size, uint32_t tag)
{
  dma_barrier();
  mfc_get(ls, ea, size, tag, 0, 0);
}

static inline void dma_put_blk(void *ls, uint64_t ea, uint32_t size, uint32_t tag)
{
  dma_barrier();
  mfc_put(ls, ea, size, tag, 0, 0);
}

static inline void dma_wait(uint32_t tag)
{
  mfc_write_tag_mask(1u << tag);
  mfc_read_tag_status_all();
  dma_barrier();
}

static void init_patterns(void)
{
  int off, i;
  if (patterns_ready)
    return;
  for (off = 0; off < 16; off++) {
    for (i = 0; i < 16; i++)
      shbytes[off][i] = (unsigned char)(off + i);
    shpat[off] = *(v16u *)shbytes[off];
  }
  patterns_ready = 1;
}

/* dst 16-byte aligned, src 16-byte aligned, n arbitrary. */
static void copy_aligned(void *dst, const void *src, uint32_t n)
{
  v16u *d = (v16u *)dst;
  const v16u *s = (const v16u *)src;
  uint32_t q = n >> 4;
  uint32_t i = 0;
  for (; i + 7 < q; i += 8) {
    d[i + 0] = s[i + 0];
    d[i + 1] = s[i + 1];
    d[i + 2] = s[i + 2];
    d[i + 3] = s[i + 3];
    d[i + 4] = s[i + 4];
    d[i + 5] = s[i + 5];
    d[i + 6] = s[i + 6];
    d[i + 7] = s[i + 7];
  }
  for (; i < q; i++)
    d[i] = s[i];
  if (n & 15u)
    __builtin_memcpy((unsigned char *)dst + (q << 4),
                     (const unsigned char *)src + (q << 4),
                     n & 15u);
}

/* dst 16-byte aligned. src_base 16-byte aligned; live bytes start at skip
   (1..15) and run for n bytes. Writes ceil(n/16) quadwords (padding past n
   is scratch inside the destination buffer). */
static void copy_shift(unsigned char *dst, const unsigned char *src_base,
                       uint32_t skip, uint32_t n)
{
  const v16u *v = (const v16u *)src_base;
  v16u *d = (v16u *)dst;
  vector unsigned char pat = shpat[skip];
  uint32_t q = (n + 15u) >> 4;
  uint32_t i = 0;
  vector unsigned char cur = v[0];

  for (; i + 3 < q; i += 4) {
    vector unsigned char n0 = v[i + 1];
    vector unsigned char n1 = v[i + 2];
    vector unsigned char n2 = v[i + 3];
    vector unsigned char n3 = v[i + 4];
    d[i + 0] = spu_shuffle(cur, n0, pat);
    d[i + 1] = spu_shuffle(n0, n1, pat);
    d[i + 2] = spu_shuffle(n1, n2, pat);
    d[i + 3] = spu_shuffle(n2, n3, pat);
    cur = n3;
  }
  for (; i < q; i++) {
    vector unsigned char nxt = v[i + 1];
    d[i] = spu_shuffle(cur, nxt, pat);
    cur = nxt;
  }
}

static void issue_span_get(unsigned char *ls, uint64_t ea, uint32_t need, uint32_t tag)
{
  uint32_t off = 0;
  while (need) {
    uint32_t c = need > 16384u ? 16384u : need;
    dma_get_blk(ls + off, ea + off, c, tag);
    off += c;
    need -= c;
  }
}

static void issue_x(int slot, uint64_t ea, uint32_t nbytes)
{
  uint32_t tag = (uint32_t)slot;
  meta_nbytes[slot] = nbytes;
  if ((ea & 15ull) == 0ull) {
    uint32_t need = (nbytes + 15u) & ~15u;
    meta_direct[slot] = 1u;
    meta_skip[slot] = 0u;
    issue_span_get(xmem[slot], ea, need, tag);
  } else {
    uint64_t base = ea & ~15ull;
    uint32_t skip = (uint32_t)(ea - base);
    uint32_t need = (nbytes + skip + 15u) & ~15u;
    meta_direct[slot] = 0u;
    meta_skip[slot] = skip;
    issue_span_get(rawmem[slot], base, need, tag);
  }
}

static float *land_x(int slot)
{
  uint32_t nbytes = meta_nbytes[slot];
  if (!meta_direct[slot])
    copy_shift(xmem[slot], rawmem[slot], meta_skip[slot], nbytes);
  __builtin_memset(xmem[slot] + nbytes, 0, 32);
  return (float *)xmem[slot];
}

static void issue_small(unsigned char *base, uint32_t off, uint64_t ea,
                        uint32_t n, uint32_t tag)
{
  while (n) {
    uint32_t c;
    if (((ea & 1ull) == 0ull) && n >= 2u && ((uint32_t)(ea & 15ull) + 2u) <= 16u) {
      if (((ea & 3ull) == 0ull) && n >= 4u && ((uint32_t)(ea & 15ull) + 4u) <= 16u) {
        if (((ea & 7ull) == 0ull) && n >= 8u && ((uint32_t)(ea & 15ull) + 8u) <= 16u)
          c = 8u;
        else
          c = 4u;
      } else {
        c = 2u;
      }
    } else {
      c = 1u;
    }
    dma_put_blk(base + off, ea, c, tag);
    off += c;
    ea += c;
    n -= c;
  }
}

/* Exact byte store. Head and tail use 1/2/4/8-byte DMA so a slice boundary
   that shares a 16-byte block with the next SPE is never read-modified. */
static void issue_y(int slot, const void *src, uint64_t ea, uint32_t n)
{
  const unsigned char *s = (const unsigned char *)src;
  unsigned char *st = ystage[slot];
  unsigned char *ed = edge[slot];
  uint32_t tag = 2u + (uint32_t)slot;
  uint32_t mis = (uint32_t)(ea & 15ull);

  if (mis) {
    uint32_t head = 16u - mis;
    if (head > n)
      head = n;
    __builtin_memcpy(ed + mis, s, head);
    issue_small(ed, mis, ea, head, tag);
    s += head;
    ea += head;
    n -= head;
  }

  if (n) {
    uint32_t tail = n & 15u;
    uint32_t mid = n - tail;
    if (mid) {
      uint32_t off = 0;
      copy_aligned(st, s, mid);
      while (off < mid) {
        uint32_t c = (mid - off) > 16384u ? 16384u : (mid - off);
        dma_put_blk(st + off, ea + off, c, tag);
        off += c;
      }
      s += mid;
      ea += mid;
    }
    if (tail) {
      __builtin_memcpy(ed + 16, s, tail);
      issue_small(ed + 16, 0, ea, tail, tag);
    }
  }
}

static void load_h(uint64_t ea)
{
  uint64_t base = ea & ~15ull;
  uint32_t skip = (uint32_t)(ea - base);
  uint32_t need = (256u + skip + 15u) & ~15u;
  int t;
  issue_span_get(rawmem[0], base, need, 4u);
  dma_wait(4u);
  __builtin_memcpy(hscal, rawmem[0] + skip, 256u);
  for (t = 0; t < TAPS; t++)
    hvec[t] = spu_splats(hscal[t]);
}

static inline float maddf(float a, float b, float c)
{
  return spu_extract(spu_madd(spu_promote(a, 0), spu_promote(b, 0), spu_promote(c, 0)), 0);
}

#define MADD8(H, S0, S1, S2, S3, S4, S5, S6, S7) \
  do { \
    a0 = spu_madd((S0), (H), a0); \
    a1 = spu_madd((S1), (H), a1); \
    a2 = spu_madd((S2), (H), a2); \
    a3 = spu_madd((S3), (H), a3); \
    a4 = spu_madd((S4), (H), a4); \
    a5 = spu_madd((S5), (H), a5); \
    a6 = spu_madd((S6), (H), a6); \
    a7 = spu_madd((S7), (H), a7); \
  } while (0)

#define SH8(H, P, Q0, Q1, Q2, Q3, Q4, Q5, Q6, Q7, Q8) \
  do { \
    vector float s0__ = spu_shuffle((Q0), (Q1), (P)); \
    vector float s1__ = spu_shuffle((Q1), (Q2), (P)); \
    vector float s2__ = spu_shuffle((Q2), (Q3), (P)); \
    vector float s3__ = spu_shuffle((Q3), (Q4), (P)); \
    vector float s4__ = spu_shuffle((Q4), (Q5), (P)); \
    vector float s5__ = spu_shuffle((Q5), (Q6), (P)); \
    vector float s6__ = spu_shuffle((Q6), (Q7), (P)); \
    vector float s7__ = spu_shuffle((Q7), (Q8), (P)); \
    MADD8((H), s0__, s1__, s2__, s3__, s4__, s5__, s6__, s7__); \
  } while (0)

#define TAP4(K, Q0, Q1, Q2, Q3, Q4, Q5, Q6, Q7, Q8) \
  do { \
    vector float h0__ = hvec[4 * (K) + 0]; \
    vector float h1__ = hvec[4 * (K) + 1]; \
    vector float h2__ = hvec[4 * (K) + 2]; \
    vector float h3__ = hvec[4 * (K) + 3]; \
    MADD8(h0__, Q0, Q1, Q2, Q3, Q4, Q5, Q6, Q7); \
    SH8(h1__, pat1, Q0, Q1, Q2, Q3, Q4, Q5, Q6, Q7, Q8); \
    SH8(h2__, pat2, Q0, Q1, Q2, Q3, Q4, Q5, Q6, Q7, Q8); \
    SH8(h3__, pat3, Q0, Q1, Q2, Q3, Q4, Q5, Q6, Q7, Q8); \
  } while (0)

static void fir_body(const float *x, float *y, uint32_t n)
{
  const vector unsigned char pat1 = (vector unsigned char){
    4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19};
  const vector unsigned char pat2 = (vector unsigned char){
    8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23};
  const vector unsigned char pat3 = (vector unsigned char){
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27};
  uint32_t nv = n & ~31u;
  uint32_t i = 0;

#pragma GCC unroll 1
  for (; i < nv; i += 32) {
    const v4f *vp = (const v4f *)(x + i);
    vector float a0 = spu_splats(0.0f);
    vector float a1 = spu_splats(0.0f);
    vector float a2 = spu_splats(0.0f);
    vector float a3 = spu_splats(0.0f);
    vector float a4 = spu_splats(0.0f);
    vector float a5 = spu_splats(0.0f);
    vector float a6 = spu_splats(0.0f);
    vector float a7 = spu_splats(0.0f);
    vector float q0 = vp[0];
    vector float q1 = vp[1];
    vector float q2 = vp[2];
    vector float q3 = vp[3];
    vector float q4 = vp[4];
    vector float q5 = vp[5];
    vector float q6 = vp[6];
    vector float q7 = vp[7];
    vector float q8 = vp[8];
    vector float q9, q10, q11, q12, q13, q14, q15;
    vector float q16, q17, q18, q19, q20, q21, q22, q23;
    v4f *yp;

    TAP4(0, q0, q1, q2, q3, q4, q5, q6, q7, q8);
    q9 = vp[9];
    TAP4(1, q1, q2, q3, q4, q5, q6, q7, q8, q9);
    q10 = vp[10];
    TAP4(2, q2, q3, q4, q5, q6, q7, q8, q9, q10);
    q11 = vp[11];
    TAP4(3, q3, q4, q5, q6, q7, q8, q9, q10, q11);
    q12 = vp[12];
    TAP4(4, q4, q5, q6, q7, q8, q9, q10, q11, q12);
    q13 = vp[13];
    TAP4(5, q5, q6, q7, q8, q9, q10, q11, q12, q13);
    q14 = vp[14];
    TAP4(6, q6, q7, q8, q9, q10, q11, q12, q13, q14);
    q15 = vp[15];
    TAP4(7, q7, q8, q9, q10, q11, q12, q13, q14, q15);
    q16 = vp[16];
    TAP4(8, q8, q9, q10, q11, q12, q13, q14, q15, q16);
    q17 = vp[17];
    TAP4(9, q9, q10, q11, q12, q13, q14, q15, q16, q17);
    q18 = vp[18];
    TAP4(10, q10, q11, q12, q13, q14, q15, q16, q17, q18);
    q19 = vp[19];
    TAP4(11, q11, q12, q13, q14, q15, q16, q17, q18, q19);
    q20 = vp[20];
    TAP4(12, q12, q13, q14, q15, q16, q17, q18, q19, q20);
    q21 = vp[21];
    TAP4(13, q13, q14, q15, q16, q17, q18, q19, q20, q21);
    q22 = vp[22];
    TAP4(14, q14, q15, q16, q17, q18, q19, q20, q21, q22);
    q23 = vp[23];
    TAP4(15, q15, q16, q17, q18, q19, q20, q21, q22, q23);

    yp = (v4f *)(y + i);
    yp[0] = a0;
    yp[1] = a1;
    yp[2] = a2;
    yp[3] = a3;
    yp[4] = a4;
    yp[5] = a5;
    yp[6] = a6;
    yp[7] = a7;
  }

  for (; i < n; i++) {
    const float *xp = x + i;
    float acc = 0.0f;
    int t;
    for (t = 0; t < TAPS; t++)
      acc = maddf(hscal[t], xp[t], acc);
    y[i] = acc;
  }
}

int cb_kernel(const cb_ctrl_t *c)
{
  uint64_t begin, count, done;
  uint64_t xbase, ybase;
  int slot;
  int y_active0 = 0, y_active1 = 0;

  cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
  if (count == 0)
    return 0;

  init_patterns();
  load_h(c->ea_in[1]);

  xbase = c->ea_in[0];
  ybase = c->ea_out[0];
  slot = 0;
  done = 0;

  {
    uint32_t len0 = (uint32_t)(count > CHUNK ? CHUNK : count);
    issue_x(0, xbase + begin * 4ull, (len0 + (TAPS - 1)) * 4u);
  }

  while (done < count) {
    uint64_t remain = count - done;
    uint32_t len = remain > CHUNK ? (uint32_t)CHUNK : (uint32_t)remain;
    float *x;

    dma_wait((uint32_t)slot);
    x = land_x(slot);

    if (done + len < count) {
      int s2 = slot ^ 1;
      uint64_t remain2 = count - (done + len);
      uint32_t len2 = remain2 > CHUNK ? (uint32_t)CHUNK : (uint32_t)remain2;
      issue_x(s2, xbase + (begin + done + len) * 4ull, (len2 + (TAPS - 1)) * 4u);
    }

    if (slot == 0) {
      if (y_active0) {
        dma_wait(2u);
        y_active0 = 0;
      }
    } else if (y_active1) {
      dma_wait(3u);
      y_active1 = 0;
    }

    fir_body(x, ymem, len);
    issue_y(slot, ymem, ybase + (begin + done) * 4ull, len * 4u);
    if (slot == 0)
      y_active0 = 1;
    else
      y_active1 = 1;

    done += len;
    slot ^= 1;
  }

  if (y_active0)
    dma_wait(2u);
  if (y_active1)
    dma_wait(3u);
  return 0;
}
