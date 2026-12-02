#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>
#include "cb_ctrl.h"

/* One input/output row slot.  Max W is 2048.
   Convolution overreads one extra qword past the last output vector
   (pixels up to stride+3).  Unaligned DMA needs up to 15 bytes of head
   and 15 of tail: (2048*4 + 30) rounded up to 16 is 8224. */
#define ROW_BYTES 8320u
#define IN_SLOTS  4u

typedef vec_float4  v4  __attribute__((__may_alias__));
typedef vec_uchar16 vu8 __attribute__((__may_alias__));

static unsigned char in_buf[IN_SLOTS][ROW_BYTES] __attribute__((aligned(128)));
static unsigned char out_buf[2][ROW_BYTES] __attribute__((aligned(128)));
static unsigned char scratch[ROW_BYTES] __attribute__((aligned(128)));
static unsigned char wraw[128] __attribute__((aligned(128)));
static vec_float4 g_w[9] __attribute__((aligned(16)));
static volatile uint8_t slot_skip[IN_SLOTS];
static volatile uint8_t slot_ready[IN_SLOTS];

static void wait_mask(unsigned int mask) {
    mfc_write_tag_mask(mask);
    mfc_read_tag_status_all();
    __asm__ __volatile__("" ::: "memory");
}

static void realign_down(unsigned char *buf, unsigned skip, unsigned nbytes) {
    vu8 id = (vu8){0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    vu8 sh = spu_add(id, spu_splats((unsigned char)skip));
    vu8 *p = (vu8 *)buf;
    unsigned nvec = nbytes >> 4;
    unsigned rem = nbytes & 15u;
    if (nvec) {
        vu8 a = p[0];
        unsigned i;
        for (i = 0; i < nvec; i++) {
            vu8 b = p[i + 1];
            p[i] = spu_shuffle(a, b, sh);
            a = b;
        }
    }
    if (rem) {
        unsigned char *d = buf + (nvec << 4);
        unsigned char *s = buf + skip + (nvec << 4);
        unsigned i;
        for (i = 0; i < rem; i++)
            d[i] = s[i];
    }
}

static void realign_slot(unsigned slot, unsigned payload) {
    unsigned skip;
    if (slot_ready[slot])
        return;
    skip = slot_skip[slot];
    slot_ready[slot] = 1;
    if (skip)
        realign_down(in_buf[slot], skip, payload);
}

static void issue_in(uint32_t abs, unsigned long long ea_img, uint32_t payload) {
    unsigned slot = (unsigned)(abs & 3u);
    unsigned long long ea = ea_img + (unsigned long long)abs * (unsigned long long)payload;
    unsigned skip = (unsigned)(ea & 15ull);
    unsigned long long base = ea & ~15ull;
    unsigned need = (payload + skip + 15u) & ~15u;
    slot_skip[slot] = (uint8_t)skip;
    slot_ready[slot] = 0;
    mfc_get(in_buf[slot], base, need, slot, 0, 0);
}

/* Put exactly n bytes.  Never touches bytes outside [ea, ea+n).
   Head/tail use 1/2/4/8-byte DMAs; the 16-byte-aligned middle is one
   (staged, if the local pointer is unaligned) transfer. */
static void put_exact(const unsigned char *s, unsigned long long ea,
                      unsigned int n, unsigned int tag) {
    while (n && (ea & 15ull)) {
        unsigned m = ((unsigned)ea | (unsigned)(uintptr_t)s) & 15u;
        unsigned sz = 1u;
        if ((m & 1u) == 0 && n >= 2u) sz = 2u;
        if ((m & 3u) == 0 && n >= 4u) sz = 4u;
        if ((m & 7u) == 0 && n >= 8u) sz = 8u;
        mfc_put((void *)s, ea, sz, tag, 0, 0);
        wait_mask(1u << tag);
        s += sz;
        ea += sz;
        n -= sz;
    }
    if (!n)
        return;
    {
        unsigned int bulk = n & ~15u;
        unsigned int tail = n - bulk;
        if (bulk) {
            unsigned char *p;
            unsigned int left;
            unsigned long long e;
            if (((uintptr_t)s & 15u) == 0u) {
                p = (unsigned char *)s;
            } else {
                memcpy(scratch, s, bulk);
                p = scratch;
            }
            left = bulk;
            e = ea;
            while (left) {
                unsigned int c = left > 16384u ? 16384u : left;
                mfc_put(p, e, c, tag, 0, 0);
                wait_mask(1u << tag);
                p += c;
                e += c;
                left -= c;
            }
            s += bulk;
            ea += bulk;
            n = tail;
        }
    }
    while (n) {
        unsigned m = ((unsigned)ea | (unsigned)(uintptr_t)s) & 15u;
        unsigned sz = 1u;
        if ((m & 1u) == 0 && n >= 2u) sz = 2u;
        if ((m & 3u) == 0 && n >= 4u) sz = 4u;
        if ((m & 7u) == 0 && n >= 8u) sz = 8u;
        mfc_put((void *)s, ea, sz, tag, 0, 0);
        wait_mask(1u << tag);
        s += sz;
        ea += sz;
        n -= sz;
    }
}

#define APPLY(rp, wa, wb, wc) do {                                           \
        vec_float4 i0 = (rp)[0];                                             \
        vec_float4 i1 = (rp)[1];                                             \
        vec_float4 i2 = (rp)[2];                                             \
        vec_float4 i3 = (rp)[3];                                             \
        vec_float4 i4 = (rp)[4];                                             \
        vec_float4 i5 = (rp)[5];                                             \
        vec_float4 i6 = (rp)[6];                                             \
        vec_float4 i7 = (rp)[7];                                             \
        vec_float4 i8 = (rp)[8];                                             \
        acc0 = spu_madd((wa), i0, acc0);                                     \
        acc1 = spu_madd((wa), i1, acc1);                                     \
        acc2 = spu_madd((wa), i2, acc2);                                     \
        acc3 = spu_madd((wa), i3, acc3);                                     \
        acc4 = spu_madd((wa), i4, acc4);                                     \
        acc5 = spu_madd((wa), i5, acc5);                                     \
        acc6 = spu_madd((wa), i6, acc6);                                     \
        acc7 = spu_madd((wa), i7, acc7);                                     \
        vec_float4 s0 = spu_shuffle(i0, i1, sh1);                            \
        vec_float4 s1 = spu_shuffle(i1, i2, sh1);                            \
        vec_float4 s2 = spu_shuffle(i2, i3, sh1);                            \
        vec_float4 s3 = spu_shuffle(i3, i4, sh1);                            \
        vec_float4 s4 = spu_shuffle(i4, i5, sh1);                            \
        vec_float4 s5 = spu_shuffle(i5, i6, sh1);                            \
        vec_float4 s6 = spu_shuffle(i6, i7, sh1);                            \
        vec_float4 s7 = spu_shuffle(i7, i8, sh1);                            \
        acc0 = spu_madd((wb), s0, acc0);                                     \
        acc1 = spu_madd((wb), s1, acc1);                                     \
        acc2 = spu_madd((wb), s2, acc2);                                     \
        acc3 = spu_madd((wb), s3, acc3);                                     \
        acc4 = spu_madd((wb), s4, acc4);                                     \
        acc5 = spu_madd((wb), s5, acc5);                                     \
        acc6 = spu_madd((wb), s6, acc6);                                     \
        acc7 = spu_madd((wb), s7, acc7);                                     \
        vec_float4 t0 = spu_shuffle(i0, i1, sh2);                            \
        vec_float4 t1 = spu_shuffle(i1, i2, sh2);                            \
        vec_float4 t2 = spu_shuffle(i2, i3, sh2);                            \
        vec_float4 t3 = spu_shuffle(i3, i4, sh2);                            \
        vec_float4 t4 = spu_shuffle(i4, i5, sh2);                            \
        vec_float4 t5 = spu_shuffle(i5, i6, sh2);                            \
        vec_float4 t6 = spu_shuffle(i6, i7, sh2);                            \
        vec_float4 t7 = spu_shuffle(i7, i8, sh2);                            \
        acc0 = spu_madd((wc), t0, acc0);                                     \
        acc1 = spu_madd((wc), t1, acc1);                                     \
        acc2 = spu_madd((wc), t2, acc2);                                     \
        acc3 = spu_madd((wc), t3, acc3);                                     \
        acc4 = spu_madd((wc), t4, acc4);                                     \
        acc5 = spu_madd((wc), t5, acc5);                                     \
        acc6 = spu_madd((wc), t6, acc6);                                     \
        acc7 = spu_madd((wc), t7, acc7);                                     \
    } while (0)

__attribute__((noinline))
static void conv_row(const float *r0, const float *r1, const float *r2,
                     float *dst, uint32_t nvec, const vec_float4 *w) {
    const vec_uchar16 sh1 = (vec_uchar16){
        4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19};
    const vec_uchar16 sh2 = (vec_uchar16){
        8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23};
    const v4 *pa;
    const v4 *pb;
    const v4 *pc;
    v4 *po;
    vec_float4 w0, w1, w2, w3, w4, w5, w6, w7, w8;
    uint32_t k;

    r0 = (const float *)__builtin_assume_aligned(r0, 16);
    r1 = (const float *)__builtin_assume_aligned(r1, 16);
    r2 = (const float *)__builtin_assume_aligned(r2, 16);
    dst = (float *)__builtin_assume_aligned(dst, 16);

    w0 = w[0]; w1 = w[1]; w2 = w[2];
    w3 = w[3]; w4 = w[4]; w5 = w[5];
    w6 = w[6]; w7 = w[7]; w8 = w[8];

    pa = (const v4 *)r0;
    pb = (const v4 *)r1;
    pc = (const v4 *)r2;
    po = (v4 *)dst;

    for (k = 0; k + 8u <= nvec; k += 8u) {
        vec_float4 z = spu_splats(0.0f);
        vec_float4 acc0 = z, acc1 = z, acc2 = z, acc3 = z;
        vec_float4 acc4 = z, acc5 = z, acc6 = z, acc7 = z;
        APPLY(pa + k, w0, w1, w2);
        APPLY(pb + k, w3, w4, w5);
        APPLY(pc + k, w6, w7, w8);
        po[k + 0] = acc0;
        po[k + 1] = acc1;
        po[k + 2] = acc2;
        po[k + 3] = acc3;
        po[k + 4] = acc4;
        po[k + 5] = acc5;
        po[k + 6] = acc6;
        po[k + 7] = acc7;
    }

    for (; k < nvec; k++) {
        vec_float4 acc = spu_splats(0.0f);
        vec_float4 a0 = pa[k], a1 = pa[k + 1];
        vec_float4 b0 = pb[k], b1 = pb[k + 1];
        vec_float4 c0 = pc[k], c1 = pc[k + 1];
        acc = spu_madd(w0, a0, acc);
        acc = spu_madd(w1, spu_shuffle(a0, a1, sh1), acc);
        acc = spu_madd(w2, spu_shuffle(a0, a1, sh2), acc);
        acc = spu_madd(w3, b0, acc);
        acc = spu_madd(w4, spu_shuffle(b0, b1, sh1), acc);
        acc = spu_madd(w5, spu_shuffle(b0, b1, sh2), acc);
        acc = spu_madd(w6, c0, acc);
        acc = spu_madd(w7, spu_shuffle(c0, c1, sh1), acc);
        acc = spu_madd(w8, spu_shuffle(c0, c1, sh2), acc);
        po[k] = acc;
    }
}

#undef APPLY

static void load_weights(unsigned long long wea) {
    unsigned skip = (unsigned)(wea & 15ull);
    unsigned need = (36u + skip + 15u) & ~15u;
    float wf[9];
    int i;
    mfc_get(wraw, wea & ~15ull, need, 6, 0, 0);
    wait_mask(1u << 6);
    memcpy(wf, wraw + skip, 36);
    for (i = 0; i < 9; i++)
        g_w[i] = spu_splats(wf[i]);
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t begin64, count64;
    uint32_t begin, count, H, W, nout_cols, stride, stride_bytes, payload;
    uint32_t total_in, nvec, t, rel, prefetch;
    unsigned long long ea_img, ea_out;
    int out_aligned;

    if (c->m < 2 || c->n < 2)
        return 0;

    cb_slice(c->m - 2, c->spe_index, c->spe_count, &begin64, &count64);
    if (count64 == 0)
        return 0;

    H = (uint32_t)c->m;
    W = (uint32_t)c->n;
    begin = (uint32_t)begin64;
    count = (uint32_t)count64;
    nout_cols = W - 2u;
    stride = (nout_cols + 3u) & ~3u;
    if (stride == 0 || nout_cols == 0)
        return 0;

    /* Designed for the contest range.  A wider image would not fit a row. */
    if (W > 2048u || H > 4096u || begin + count + 2u > H)
        return 0;

    stride_bytes = stride << 2;
    payload = W << 2;
    nvec = stride >> 2;
    total_in = count + 2u;
    ea_img = (unsigned long long)c->ea_in[0];
    ea_out = (unsigned long long)c->ea_out[0];
    out_aligned = ((ea_out & 15ull) == 0ull);

    load_weights((unsigned long long)c->ea_in[1]);

    slot_ready[0] = slot_ready[1] = slot_ready[2] = slot_ready[3] = 0;

    prefetch = total_in < 4u ? total_in : 4u;
    for (rel = 0; rel < prefetch; rel++)
        issue_in(begin + rel, ea_img, payload);

    for (t = 0; t < count; t++) {
        uint32_t abs = begin + t;
        unsigned s0 = (unsigned)(abs & 3u);
        unsigned s1 = (unsigned)((abs + 1u) & 3u);
        unsigned s2 = (unsigned)((abs + 2u) & 3u);
        unsigned os = (unsigned)(t & 1u);
        unsigned long long oea;

        wait_mask((1u << s0) | (1u << s1) | (1u << s2));
        realign_slot(s0, payload);
        realign_slot(s1, payload);
        realign_slot(s2, payload);

        if (out_aligned && t >= 2u)
            wait_mask(1u << (4u + os));

        conv_row((const float *)in_buf[s0],
                 (const float *)in_buf[s1],
                 (const float *)in_buf[s2],
                 (float *)out_buf[os],
                 nvec, g_w);

        oea = ea_out + (unsigned long long)abs * (unsigned long long)stride_bytes;

        /* Next input row reuses this iteration's oldest slot.  Queue it
           before the store so the get is in flight across the next row. */
        if (t + 4u < total_in)
            issue_in(abs + 4u, ea_img, payload);

        if (out_aligned) {
            mfc_put(out_buf[os], oea, stride_bytes, 4u + os, 0, 0);
        } else {
            put_exact(out_buf[os], oea, stride_bytes, 6);
        }
    }

    if (out_aligned) {
        unsigned int mask = 0;
        if (count >= 1u)
            mask |= 1u << (4u + ((count - 1u) & 1u));
        if (count >= 2u)
            mask |= 1u << (4u + ((count - 2u) & 1u));
        if (mask)
            wait_mask(mask);
    }
    return 0;
}
