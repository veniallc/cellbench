#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

/* Each lane sums at most BLOCK_LIM products, then partials are pairwise-reduced. */
enum {
    BLOCK_LIM = 4096,
    PARTS_CAP = 640,
    RAW_BYTES = 16384 + 128
};

typedef __vector double vdf __attribute__((__may_alias__));
typedef __vector unsigned char vuc __attribute__((__may_alias__));

typedef union __attribute__((aligned(16))) {
    vdf v;
    double d[2];
} vd_u;

typedef union __attribute__((aligned(16))) {
    vuc v;
    unsigned char b[16];
} vuc_u;

typedef union __attribute__((aligned(128))) {
    unsigned char b[RAW_BYTES];
    vuc vu[RAW_BYTES / 16];
    vdf vd[RAW_BYTES / 16];
} raw_t;

static raw_t buf_x[2];
static raw_t buf_y[2];
static double parts[PARTS_CAP] __attribute__((aligned(16)));
static unsigned nparts;

static vdf acc0, acc1, acc2, acc3;
static unsigned acc_n;
static double tail;
static unsigned tail_n;

static double out_slot[2] __attribute__((aligned(128)));

static vdf vzero(void) {
    vd_u u;
    u.d[0] = 0.0;
    u.d[1] = 0.0;
    return u.v;
}

static vuc make_pat(unsigned skip) {
    vuc_u u;
    unsigned i;
    for (i = 0; i < 16u; i++)
        u.b[i] = (unsigned char)(i + skip);
    return u.v;
}

static double tree_sum(double *a, unsigned n) {
    while (n > 1u) {
        unsigned m = n >> 1;
        unsigned i;
        for (i = 0; i < m; i++)
            a[i] = a[2u * i] + a[2u * i + 1u];
        if (n & 1u) {
            a[m] = a[n - 1u];
            n = m + 1u;
        } else {
            n = m;
        }
    }
    return n ? a[0] : 0.0;
}

static void ensure(unsigned k) {
    if (nparts + k <= (unsigned)PARTS_CAP)
        return;
    parts[0] = tree_sum(parts, nparts);
    nparts = 1u;
}

static void push_v(vdf v) {
    vd_u u;
    u.v = v;
    parts[nparts++] = u.d[0];
    parts[nparts++] = u.d[1];
}

static void flush_acc(void) {
    if (!acc_n)
        return;
    ensure(8u);
    push_v(acc0);
    push_v(acc1);
    push_v(acc2);
    push_v(acc3);
    acc0 = vzero();
    acc1 = vzero();
    acc2 = vzero();
    acc3 = vzero();
    acc_n = 0;
}

static void push_tail(void) {
    if (!tail_n)
        return;
    ensure(1u);
    parts[nparts++] = tail;
    tail = 0.0;
    tail_n = 0;
}

static double load_double(const unsigned char *p) {
    double d;
    memcpy(&d, p, 8u);
    return d;
}

static inline vdf shuf(const vuc *b, unsigned q, vuc pat) {
    return (vdf)spu_shuffle(b[q], b[q + 1u], pat);
}

static void accum(const unsigned char *xbase, const unsigned char *ybase,
                  unsigned sx, unsigned sy, unsigned n, int mode) {
    const vuc *xb = (const vuc *)xbase;
    const vuc *yb = (const vuc *)ybase;
    vuc px = make_pat(sx);
    vuc py = make_pat(sy);
    unsigned n8 = n & ~7u;
    unsigned i = 0;

    while (i < n8) {
        unsigned room, avail, steps, q, s;
        if (acc_n >= (unsigned)BLOCK_LIM)
            flush_acc();
        room = (unsigned)BLOCK_LIM - acc_n;
        avail = (n8 - i) >> 3;
        steps = avail < room ? avail : room;
        q = i >> 1;
        if (mode == 0) {
            for (s = 0; s < steps; s++, q += 4u) {
                acc0 = spu_madd((vdf)xb[q + 0u], (vdf)yb[q + 0u], acc0);
                acc1 = spu_madd((vdf)xb[q + 1u], (vdf)yb[q + 1u], acc1);
                acc2 = spu_madd((vdf)xb[q + 2u], (vdf)yb[q + 2u], acc2);
                acc3 = spu_madd((vdf)xb[q + 3u], (vdf)yb[q + 3u], acc3);
            }
        } else if (mode == 1) {
            for (s = 0; s < steps; s++, q += 4u) {
                acc0 = spu_madd((vdf)xb[q + 0u], shuf(yb, q + 0u, py), acc0);
                acc1 = spu_madd((vdf)xb[q + 1u], shuf(yb, q + 1u, py), acc1);
                acc2 = spu_madd((vdf)xb[q + 2u], shuf(yb, q + 2u, py), acc2);
                acc3 = spu_madd((vdf)xb[q + 3u], shuf(yb, q + 3u, py), acc3);
            }
        } else if (mode == 2) {
            for (s = 0; s < steps; s++, q += 4u) {
                acc0 = spu_madd(shuf(xb, q + 0u, px), (vdf)yb[q + 0u], acc0);
                acc1 = spu_madd(shuf(xb, q + 1u, px), (vdf)yb[q + 1u], acc1);
                acc2 = spu_madd(shuf(xb, q + 2u, px), (vdf)yb[q + 2u], acc2);
                acc3 = spu_madd(shuf(xb, q + 3u, px), (vdf)yb[q + 3u], acc3);
            }
        } else {
            for (s = 0; s < steps; s++, q += 4u) {
                acc0 = spu_madd(shuf(xb, q + 0u, px), shuf(yb, q + 0u, py), acc0);
                acc1 = spu_madd(shuf(xb, q + 1u, px), shuf(yb, q + 1u, py), acc1);
                acc2 = spu_madd(shuf(xb, q + 2u, px), shuf(yb, q + 2u, py), acc2);
                acc3 = spu_madd(shuf(xb, q + 3u, px), shuf(yb, q + 3u, py), acc3);
            }
        }
        acc_n += steps;
        i += steps << 3;
    }

    for (; i < n; i++) {
        double dx, dy;
        if (tail_n >= (unsigned)BLOCK_LIM)
            push_tail();
        dx = load_double(xbase + sx + (i << 3));
        dy = load_double(ybase + sy + (i << 3));
        tail += dx * dy;
        tail_n++;
    }
}

static void wait_tag(unsigned tag) {
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
    __asm__ volatile("" ::: "memory");
}

static void issue_raw(unsigned char *raw, uint64_t ea, unsigned n, unsigned tag) {
    unsigned skip = (unsigned)(ea & 15ull);
    unsigned need = (skip + n * 8u + 15u) & ~15u;
    mfc_get(raw, ea & ~15ull, need, tag, 0, 0);
}

static unsigned chunk_cap(unsigned sx, unsigned sy) {
    unsigned mx = (16384u - sx) >> 3;
    unsigned my = (16384u - sy) >> 3;
    unsigned m = mx < my ? mx : my;
    if (m > 2048u)
        m = 2048u;
    m &= ~7u;
    return m;
}

static double dot_slice(uint64_t eax, uint64_t eay, uint64_t count) {
    unsigned sx = (unsigned)(eax & 15ull);
    unsigned sy = (unsigned)(eay & 15ull);
    unsigned cap = chunk_cap(sx, sy);
    unsigned phase = 0;
    unsigned cur;
    int mode;
    uint64_t left = count;

    nparts = 0;
    acc_n = 0;
    tail = 0.0;
    tail_n = 0;
    acc0 = vzero();
    acc1 = vzero();
    acc2 = vzero();
    acc3 = vzero();

    mode = (sx ? 2 : 0) + (sy ? 1 : 0);
    cur = left > cap ? cap : (unsigned)left;

    issue_raw(buf_x[0].b, eax, cur, 0);
    issue_raw(buf_y[0].b, eay, cur, 0);

    while (cur) {
        uint64_t cx = eax;
        uint64_t cy = eay;
        unsigned nxt = 0;
        eax += (uint64_t)cur << 3;
        eay += (uint64_t)cur << 3;
        left -= cur;
        if (left) {
            unsigned np = phase ^ 1u;
            nxt = left > cap ? cap : (unsigned)left;
            issue_raw(buf_x[np].b, eax, nxt, np);
            issue_raw(buf_y[np].b, eay, nxt, np);
        }
        wait_tag(phase);
        accum(buf_x[phase].b, buf_y[phase].b,
              (unsigned)(cx & 15ull), (unsigned)(cy & 15ull),
              cur, mode);
        cur = nxt;
        phase ^= 1u;
    }

    flush_acc();
    push_tail();
    return tree_sum(parts, nparts);
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t begin, count;
    double partial = 0.0;
    uint64_t ea;

    cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
    if (count) {
        partial = dot_slice(c->ea_in[0] + (begin << 3),
                            c->ea_in[1] + (begin << 3),
                            count);
    }

    out_slot[0] = partial;
    out_slot[1] = 0.0;
    ea = c->ea_out[0] + ((uint64_t)c->spe_index << 4);
    __asm__ volatile("" ::: "memory");
    mfc_put(out_slot, ea, 16u, 0, 0, 0);
    mfc_write_tag_mask(1u);
    mfc_read_tag_status_all();
    return 0;
}
