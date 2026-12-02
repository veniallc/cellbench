#include <stdint.h>
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include "cb_kernel.h"

/*
 * Inclusive prefix sum, mod 2^32.
 * Each SPE sums its slice, publishes the total in ea_scratch, waits for the
 * exclusive prefix of earlier SPEs, then streams the inclusive scan.
 *
 * Output edges that would share a 16-byte DMA block are owned by the lower
 * SPE (it peeks a few bytes into the next slice). Interior blocks are pure
 * aligned puts. Input may start at any byte alignment.
 */

enum {
    TAG_IN0  = 0,
    TAG_IN1  = 1,
    TAG_OUT0 = 2,
    TAG_OUT1 = 3,
    TAG_EDGE = 4,
    TAG_SLOT = 5,
    IN_BYTES = 16416,
    OUT_BYTES = 16384,
    SLOT_STRIDE = 32
};

typedef vec_uint4 __attribute__((__may_alias__)) v4a;
typedef vec_uchar16 __attribute__((__may_alias__)) v16a;

typedef union __attribute__((aligned(128))) {
    vec_uint4 v[IN_BYTES / 16];
    unsigned char b[IN_BYTES];
} in_buf;

typedef union __attribute__((aligned(128))) {
    vec_uint4 v[OUT_BYTES / 16];
    unsigned char b[OUT_BYTES];
} out_buf;

static in_buf inbuf[2];
static out_buf outbuf[2];
static out_buf pack;
static unsigned char edge[64] __attribute__((aligned(128)));
static unsigned char slotb[16] __attribute__((aligned(16)));
static vec_uchar16 sh_mask[16];

static const vec_uchar16 sh1 = {
    0x80, 0x80, 0x80, 0x80, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11
};
static const vec_uchar16 sh2 = {
    0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0, 1, 2, 3, 4, 5, 6, 7
};
static const vec_uchar16 sh_splat3 = {
    12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15
};
static const vec_uchar16 sh_swap8 = {
    8, 9, 10, 11, 12, 13, 14, 15, 0, 1, 2, 3, 4, 5, 6, 7
};
static const vec_uchar16 sh_swap4 = {
    4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11
};

static void init_masks(void) {
    int r, i;
    for (r = 0; r < 16; r++) {
        union { unsigned char c[16]; vec_uchar16 v; } u;
        for (i = 0; i < 16; i++) {
            int src = r + i;
            u.c[i] = (src < 16) ? (unsigned char)src
                                : (unsigned char)(0x10 + (src - 16));
        }
        sh_mask[r] = u.v;
    }
}

static void dma_wait(unsigned tag) {
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
}

static inline uint32_t ld4(const unsigned char *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static inline void st4(unsigned char *p, uint32_t x) {
    p[0] = (unsigned char)(x >> 24);
    p[1] = (unsigned char)(x >> 16);
    p[2] = (unsigned char)(x >> 8);
    p[3] = (unsigned char)x;
}

static inline vec_uint4 splat3(vec_uint4 v) {
    return (vec_uint4)spu_shuffle((vec_uchar16)v, (vec_uchar16)v, sh_splat3);
}

static inline vec_uint4 vscan(vec_uint4 v) {
    vec_uchar16 x = (vec_uchar16)v;
    vec_uint4 t = spu_add(v, (vec_uint4)spu_shuffle(x, x, sh1));
    vec_uchar16 y = (vec_uchar16)t;
    return spu_add(t, (vec_uint4)spu_shuffle(y, y, sh2));
}

static inline uint32_t horiz4(vec_uint4 v) {
    vec_uint4 t = spu_add(v, (vec_uint4)spu_shuffle((vec_uchar16)v, (vec_uchar16)v, sh_swap8));
    t = spu_add(t, (vec_uint4)spu_shuffle((vec_uchar16)t, (vec_uchar16)t, sh_swap4));
    return spu_extract(t, 0);
}

static inline unsigned pay_cap(unsigned skip) {
    return (skip == 0) ? 16384u : 16368u;
}

static inline vec_uint4 load_words(const in_buf *buf, unsigned pos, unsigned r,
                                   vec_uchar16 mask) {
    unsigned q = pos >> 4;
    if (r == 0)
        return buf->v[q];
    return (vec_uint4)spu_shuffle((vec_uchar16)buf->v[q],
                                  (vec_uchar16)buf->v[q + 1], mask);
}

static uint32_t sum_buf(const in_buf *buf, unsigned skip, unsigned nb, uint32_t tail) {
    unsigned r = skip & 15u;
    unsigned nvec_bytes = nb & ~15u;
    unsigned pos = skip;
    unsigned end = skip + nvec_bytes;
    vec_uchar16 mask = sh_mask[r];
    vec_uint4 a0 = spu_splats(0u);
    vec_uint4 a1 = spu_splats(0u);
    vec_uint4 a2 = spu_splats(0u);
    vec_uint4 a3 = spu_splats(0u);

    while (pos + 64 <= end) {
        a0 = spu_add(a0, load_words(buf, pos, r, mask));
        a1 = spu_add(a1, load_words(buf, pos + 16, r, mask));
        a2 = spu_add(a2, load_words(buf, pos + 32, r, mask));
        a3 = spu_add(a3, load_words(buf, pos + 48, r, mask));
        pos += 64;
    }
    while (pos + 16 <= end) {
        a0 = spu_add(a0, load_words(buf, pos, r, mask));
        pos += 16;
    }
    {
        const unsigned char *p = buf->b + skip + nvec_bytes;
        unsigned off = nvec_bytes;
        while (off + 4 <= nb) {
            tail += ld4(p);
            p += 4;
            off += 4;
        }
    }
    return horiz4(spu_add(spu_add(a0, a1), spu_add(a2, a3))) + tail;
}

static uint32_t sum_range(unsigned long long ea, uint64_t nbytes) {
    uint32_t tail = 0;
    unsigned slot = 0;
    unsigned long long cur = ea;
    uint64_t left = nbytes;
    unsigned skip = (unsigned)(cur & 15ull);
    unsigned nb = (left > pay_cap(skip)) ? pay_cap(skip) : (unsigned)left;
    unsigned long long base = cur & ~15ull;
    unsigned need = (nb + skip + 15u) & ~15u;

    if (nbytes == 0)
        return 0;

    mfc_get(inbuf[0].b, base, need, TAG_IN0, 0, 0);

    for (;;) {
        uint64_t left_after = left - nb;
        unsigned long long next = cur + nb;
        unsigned nskip = 0, nnb = 0, nneed = 0;
        unsigned long long nbase = 0;
        unsigned nslot = slot ^ 1u;

        if (left_after) {
            nskip = (unsigned)(next & 15ull);
            nnb = (left_after > pay_cap(nskip)) ? pay_cap(nskip) : (unsigned)left_after;
            nbase = next & ~15ull;
            nneed = (nnb + nskip + 15u) & ~15u;
            mfc_get(inbuf[nslot].b, nbase, nneed, TAG_IN0 + nslot, 0, 0);
        }
        dma_wait(TAG_IN0 + slot);
        tail = sum_buf(&inbuf[slot], skip, nb, tail);
        if (!left_after)
            break;
        slot = nslot;
        cur = next;
        left = left_after;
        skip = nskip;
        nb = nnb;
    }
    return tail;
}

static void publish(unsigned long long scratch, uint32_t spe, uint32_t total) {
    uint32_t *w = (uint32_t *)slotb;
    unsigned long long ea = scratch + (unsigned long long)spe * SLOT_STRIDE;
    w[0] = total;
    w[1] = total ^ 0xA5A5A5A5u;
    w[2] = total;
    w[3] = 1u;
    mfc_put(slotb, ea, 16, TAG_SLOT, 0, 0);
    dma_wait(TAG_SLOT);
}

static uint32_t wait_total(unsigned long long scratch, uint32_t spe) {
    unsigned long long ea = scratch + (unsigned long long)spe * SLOT_STRIDE;
    for (;;) {
        uint32_t *w = (uint32_t *)slotb;
        mfc_get(slotb, ea, 16, TAG_SLOT, 0, 0);
        dma_wait(TAG_SLOT);
        if (w[3] == 1u && w[0] == w[2] && w[1] == (w[0] ^ 0xA5A5A5A5u))
            return w[0];
    }
}

typedef struct {
    unsigned long long ea;
    uint64_t left;
    unsigned char *data;
    unsigned skip;
    unsigned valid;
    unsigned used;
    unsigned next_slot;
    unsigned pref_slot;
    unsigned pref_skip;
    unsigned pref_nb;
    int inflight;
    int cur;
} istate;

static void in_kick(istate *st) {
    unsigned skip, nb, need, slot;
    unsigned long long base;
    if (st->inflight || st->left == 0)
        return;
    skip = (unsigned)(st->ea & 15ull);
    nb = (st->left > pay_cap(skip)) ? pay_cap(skip) : (unsigned)st->left;
    base = st->ea & ~15ull;
    need = (nb + skip + 15u) & ~15u;
    slot = st->next_slot;
    mfc_get(inbuf[slot].b, base, need, TAG_IN0 + slot, 0, 0);
    st->pref_slot = slot;
    st->pref_skip = skip;
    st->pref_nb = nb;
    st->inflight = 1;
    st->ea += nb;
    st->left -= nb;
}

static void in_ensure(istate *st) {
    if (st->used < st->valid)
        return;
    if (!st->inflight)
        in_kick(st);
    if (!st->inflight) {
        st->valid = st->used = 0;
        return;
    }
    dma_wait(TAG_IN0 + st->pref_slot);
    st->cur = (int)st->pref_slot;
    st->data = inbuf[st->cur].b;
    st->skip = st->pref_skip;
    st->valid = st->pref_nb;
    st->used = 0;
    st->inflight = 0;
    st->next_slot = st->pref_slot ^ 1u;
    in_kick(st);
}

static void in_init(istate *st, unsigned long long ea, uint64_t n) {
    st->ea = ea;
    st->left = n;
    st->data = 0;
    st->skip = 0;
    st->valid = 0;
    st->used = 0;
    st->next_slot = 0;
    st->pref_slot = 0;
    st->pref_skip = 0;
    st->pref_nb = 0;
    st->inflight = 0;
    st->cur = 0;
    if (n)
        in_kick(st);
}

static void in_drain(istate *st) {
    if (st->inflight) {
        dma_wait(TAG_IN0 + st->pref_slot);
        st->inflight = 0;
    }
}

static void emit4(vec_uint4 s0, vec_uint4 s1, vec_uint4 s2, vec_uint4 s3,
                  vec_uint4 *bias, v4a *out) {
    vec_uint4 b = *bias;
    vec_uint4 c0 = splat3(s0);
    vec_uint4 c1 = splat3(s1);
    vec_uint4 c2 = splat3(s2);
    vec_uint4 c01 = spu_add(c0, c1);
    vec_uint4 c012 = spu_add(c01, c2);
    vec_uint4 o0 = spu_add(s0, b);
    vec_uint4 o1 = spu_add(s1, spu_add(b, c0));
    vec_uint4 o2 = spu_add(s2, spu_add(b, c01));
    vec_uint4 o3 = spu_add(s3, spu_add(b, c012));
    out[0] = o0;
    out[1] = o1;
    out[2] = o2;
    out[3] = o3;
    *bias = splat3(o3);
}

static void scan_vec(istate *st, unsigned nb, unsigned char *dst, uint32_t *run) {
    in_buf *buf = &inbuf[st->cur];
    v4a *out = (v4a *)dst;
    unsigned nvec = nb >> 4;
    unsigned pos = st->skip + st->used;
    unsigned r = pos & 15u;
    vec_uint4 bias = spu_splats(*run);
    unsigned vi = 0;

    if (r == 0) {
        const v4a *p = (const v4a *)&buf->v[pos >> 4];
        while (nvec >= 4u) {
            vec_uint4 v0 = p[0];
            vec_uint4 v1 = p[1];
            vec_uint4 v2 = p[2];
            vec_uint4 v3 = p[3];
            p += 4;
            emit4(vscan(v0), vscan(v1), vscan(v2), vscan(v3), &bias, out + vi);
            vi += 4;
            nvec -= 4;
        }
        while (nvec) {
            vec_uint4 s0 = vscan(*p++);
            out[vi] = spu_add(s0, bias);
            bias = splat3(out[vi]);
            vi++;
            nvec--;
        }
    } else {
        vec_uchar16 mask = sh_mask[r];
        while (nvec >= 4u) {
            unsigned q = pos >> 4;
            vec_uchar16 q0 = (vec_uchar16)buf->v[q];
            vec_uchar16 q1 = (vec_uchar16)buf->v[q + 1];
            vec_uchar16 q2 = (vec_uchar16)buf->v[q + 2];
            vec_uchar16 q3 = (vec_uchar16)buf->v[q + 3];
            vec_uchar16 q4 = (vec_uchar16)buf->v[q + 4];
            vec_uint4 v0 = (vec_uint4)spu_shuffle(q0, q1, mask);
            vec_uint4 v1 = (vec_uint4)spu_shuffle(q1, q2, mask);
            vec_uint4 v2 = (vec_uint4)spu_shuffle(q2, q3, mask);
            vec_uint4 v3 = (vec_uint4)spu_shuffle(q3, q4, mask);
            emit4(vscan(v0), vscan(v1), vscan(v2), vscan(v3), &bias, out + vi);
            vi += 4;
            pos += 64;
            nvec -= 4;
        }
        while (nvec) {
            unsigned q = pos >> 4;
            vec_uint4 v = (vec_uint4)spu_shuffle((vec_uchar16)buf->v[q],
                                                 (vec_uchar16)buf->v[q + 1], mask);
            vec_uint4 s0 = vscan(v);
            out[vi] = spu_add(s0, bias);
            bias = splat3(out[vi]);
            vi++;
            pos += 16;
            nvec--;
        }
    }
    *run = spu_extract(bias, 0);
    st->used += nb;
}

/* Produce n bytes (multiple of 16) of inclusive scan at dst (16-aligned). */
static void fill_aligned(istate *st, unsigned char *dst, unsigned n, uint32_t *run) {
    unsigned char bridge[16] __attribute__((aligned(16)));
    unsigned bn = 0;
    unsigned filled = 0;
    uint32_t s = *run;

    while (filled < n) {
        unsigned avail, vecn;
        in_ensure(st);
        avail = st->valid - st->used;
        if (bn == 0 && avail >= 16u && (n - filled) >= 16u) {
            vecn = avail < (n - filled) ? avail : (n - filled);
            vecn &= ~15u;
            scan_vec(st, vecn, dst + filled, &s);
            filled += vecn;
            continue;
        }
        {
            uint32_t x = ld4(st->data + st->skip + st->used);
            st->used += 4;
            s += x;
            st4(bridge + bn, s);
            bn += 4;
            if (bn == 16u) {
                __builtin_memcpy(dst + filled, bridge, 16);
                filled += 16;
                bn = 0;
            }
        }
    }
    *run = s;
}

static void pull_scalar(istate *st, unsigned char *dst, unsigned n, uint32_t *run) {
    uint32_t s = *run;
    while (n) {
        uint32_t x;
        in_ensure(st);
        x = ld4(st->data + st->skip + st->used);
        st->used += 4;
        s += x;
        st4(dst, s);
        dst += 4;
        n -= 4;
    }
    *run = s;
}

static void rmw_bytes(unsigned long long ea, const unsigned char *src, unsigned n) {
    unsigned long long base;
    unsigned skip, need, i;
    if (n == 0)
        return;
    base = ea & ~15ull;
    skip = (unsigned)(ea & 15ull);
    need = (skip + n + 15u) & ~15u;
    mfc_get(edge, base, need, TAG_EDGE, 0, 0);
    dma_wait(TAG_EDGE);
    for (i = 0; i < n; i++)
        edge[skip + i] = src[i];
    mfc_put(edge, base, need, TAG_EDGE, 0, 0);
    dma_wait(TAG_EDGE);
}

/*
 * Byte cursor: `have` already-produced bytes sit in hold[]. Further bytes are
 * pulled from the input scanner. have stays 0 when every split is 4-aligned,
 * which is the fast path (direct aligned puts, no assemble copy).
 */
typedef struct {
    istate *in;
    uint32_t *run;
    unsigned char hold[4];
    unsigned have;
} cursor;

static void consume_small(cursor *c, unsigned char *dst, unsigned n) {
    unsigned f = 0;
    while (f < n && c->have) {
        dst[f++] = c->hold[0];
        c->have--;
        if (c->have) {
            c->hold[0] = c->hold[1];
            c->hold[1] = c->hold[2];
            c->hold[2] = c->hold[3];
        }
    }
    if (f == n)
        return;
    dst += f;
    n -= f;
    if (n & 3u) {
        unsigned n4 = n & ~3u;
        unsigned gen, i;
        unsigned char tmp[4] __attribute__((aligned(4)));
        if (n4) {
            pull_scalar(c->in, dst, n4, c->run);
            dst += n4;
            n -= n4;
        }
        gen = (n + 3u) & ~3u;
        pull_scalar(c->in, tmp, gen, c->run);
        for (i = 0; i < n; i++)
            dst[i] = tmp[i];
        c->have = gen - n;
        for (i = 0; i < c->have; i++)
            c->hold[i] = tmp[n + i];
    } else if (n) {
        pull_scalar(c->in, dst, n, c->run);
    }
}

static void write_range(istate *st, uint32_t *run,
                        unsigned long long w_lo, unsigned long long w_hi,
                        cursor *c) {
    unsigned long long amid, aend, dest;
    uint64_t head_n, mid_n, tail_n, left;
    unsigned slot, chunk;
    int busy0 = 0, busy1 = 0;

    amid = (w_lo + 15ull) & ~15ull;
    if (amid > w_hi)
        amid = w_hi;
    aend = w_hi & ~15ull;
    if (aend < amid)
        aend = amid;
    head_n = amid - w_lo;
    mid_n = aend - amid;
    tail_n = w_hi - aend;

    if (head_n) {
        unsigned char tmp[16] __attribute__((aligned(16)));
        consume_small(c, tmp, (unsigned)head_n);
        rmw_bytes(w_lo, tmp, (unsigned)head_n);
    }

    dest = amid;
    left = mid_n;
    slot = 0;
    while (left) {
        chunk = (left > 16384u) ? 16384u : (unsigned)left;
        if (slot == 0) {
            if (busy0)
                dma_wait(TAG_OUT0);
        } else if (busy1) {
            dma_wait(TAG_OUT1);
        }
        if (c->have == 0) {
            fill_aligned(st, outbuf[slot].b, chunk, run);
        } else {
            unsigned h = c->have;
            unsigned i;
            fill_aligned(st, pack.b, chunk, run);
            for (i = 0; i < h; i++)
                outbuf[slot].b[i] = c->hold[i];
            __builtin_memcpy(outbuf[slot].b + h, pack.b, chunk - h);
            for (i = 0; i < h; i++)
                c->hold[i] = pack.b[chunk - h + i];
        }
        mfc_put(outbuf[slot].b, dest, chunk, TAG_OUT0 + slot, 0, 0);
        if (slot == 0)
            busy0 = 1;
        else
            busy1 = 1;
        dest += chunk;
        left -= chunk;
        slot ^= 1u;
    }
    if (busy0)
        dma_wait(TAG_OUT0);
    if (busy1)
        dma_wait(TAG_OUT1);

    if (tail_n) {
        unsigned char tmp[16] __attribute__((aligned(16)));
        consume_small(c, tmp, (unsigned)tail_n);
        rmw_bytes(aend, tmp, (unsigned)tail_n);
    }
}

static void scan_slice(unsigned long long in_ea, unsigned long long S,
                       unsigned long long w_lo, unsigned long long w_hi,
                       uint32_t offset) {
    uint64_t logical = w_hi - S;
    uint64_t in_bytes = (logical + 3ull) & ~3ull;
    uint64_t skip_n = w_lo - S;
    istate st;
    uint32_t run = offset;
    cursor c;

    in_init(&st, in_ea, in_bytes);
    c.in = &st;
    c.run = &run;
    c.have = 0;

    if (skip_n) {
        unsigned gen = (unsigned)((skip_n + 3ull) & ~3ull);
        unsigned char tmp[16] __attribute__((aligned(16)));
        unsigned sn, i;
        if ((uint64_t)gen > in_bytes)
            gen = (unsigned)in_bytes;
        pull_scalar(&st, tmp, gen, &run);
        sn = (unsigned)skip_n;
        if (sn > gen)
            sn = gen;
        c.have = gen - sn;
        for (i = 0; i < c.have; i++)
            c.hold[i] = tmp[sn + i];
    }

    if (w_hi > w_lo)
        write_range(&st, &run, w_lo, w_hi, &c);
    in_drain(&st);
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t begin, count;
    unsigned long long in_ea, S, T, w_lo, w_hi, global_E;
    uint32_t total, offset, i;

    init_masks();
    cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);

    in_ea = c->ea_in[0] + begin * 4ull;
    S = c->ea_out[0] + begin * 4ull;
    T = S + count * 4ull;
    global_E = c->ea_out[0] + c->n * 4ull;

    if (begin == 0)
        w_lo = S;
    else
        w_lo = (S + 15ull) & ~15ull;

    if (begin + count >= c->n || (T & 15ull) == 0ull)
        w_hi = T;
    else {
        w_hi = (T & ~15ull) + 16ull;
        if (w_hi > global_E)
            w_hi = global_E;
    }
    if (w_lo > w_hi)
        w_lo = w_hi;

    total = 0;
    if (count)
        total = sum_range(in_ea, count * 4ull);
    publish(c->ea_scratch, c->spe_index, total);

    offset = 0;
    for (i = 0; i < c->spe_index; i++)
        offset += wait_total(c->ea_scratch, i);

    if (count && w_hi > S)
        scan_slice(in_ea, S, w_lo, w_hi, offset);
    return 0;
}
