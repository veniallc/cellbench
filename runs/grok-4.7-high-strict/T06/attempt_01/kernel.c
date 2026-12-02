#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

typedef float vf __attribute__((vector_size(16), may_alias, aligned(16)));

static float g_re[8192] __attribute__((aligned(128)));
static float g_im[8192] __attribute__((aligned(128)));
static float g_twr[8192] __attribute__((aligned(128)));
static float g_twi[8192] __attribute__((aligned(128)));
static float g_chunk[4096] __attribute__((aligned(128)));
static uint8_t g_rev8[256];
static int g_stage_off[8];
static int g_nstage;
static int g_has_r2;
static int g_built_n;
static int g_rev_ready;

static const vec_uchar16 sh_de_re = {
    0, 1, 2, 3, 8, 9, 10, 11, 16, 17, 18, 19, 24, 25, 26, 27};
static const vec_uchar16 sh_de_im = {
    4, 5, 6, 7, 12, 13, 14, 15, 20, 21, 22, 23, 28, 29, 30, 31};
static const vec_uchar16 sh_pk_lo = {
    0, 1, 2, 3, 16, 17, 18, 19, 4, 5, 6, 7, 20, 21, 22, 23};
static const vec_uchar16 sh_pk_hi = {
    8, 9, 10, 11, 24, 25, 26, 27, 12, 13, 14, 15, 28, 29, 30, 31};
static const vec_uchar16 sh_tr_lo = {
    0, 1, 2, 3, 16, 17, 18, 19, 4, 5, 6, 7, 20, 21, 22, 23};
static const vec_uchar16 sh_tr_hi = {
    8, 9, 10, 11, 24, 25, 26, 27, 12, 13, 14, 15, 28, 29, 30, 31};
static const vec_uchar16 sh_tr_a = {
    0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23};
static const vec_uchar16 sh_tr_b = {
    8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31};
static const vec_uchar16 sh_dup_e = {
    0, 1, 2, 3, 0, 1, 2, 3, 8, 9, 10, 11, 8, 9, 10, 11};
static const vec_uchar16 sh_dup_o = {
    4, 5, 6, 7, 4, 5, 6, 7, 12, 13, 14, 15, 12, 13, 14, 15};
static const vec_uchar16 sh_sumdiff = {
    0, 1, 2, 3, 16, 17, 18, 19, 8, 9, 10, 11, 24, 25, 26, 27};
static const vec_uchar16 sh_pair_lo = {
    0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23};
static const vec_uchar16 sh_pair_hi = {
    8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31};

static inline vf vload(const float *p) {
    return *(const vf *)p;
}
static inline void vstore(float *p, vf v) {
    *(vf *)p = v;
}
static inline vf vshuf(vf a, vf b, vec_uchar16 m) {
    return (vf)spu_shuffle((vec_float4)a, (vec_float4)b, m);
}

static void dma_wait(void) {
    mfc_write_tag_mask(1u);
    mfc_read_tag_status_all();
    __asm__ __volatile__("" ::: "memory");
}

static void sincos_tiny(double x, double *sn, double *cs) {
    double z = x * x;
    double p;
    p = 1.0 / 355687428096000.0;
    p = -1.0 / 1307674368000.0 + z * p;
    p = 1.0 / 6227020800.0 + z * p;
    p = -1.0 / 39916800.0 + z * p;
    p = 1.0 / 362880.0 + z * p;
    p = -1.0 / 5040.0 + z * p;
    p = 1.0 / 120.0 + z * p;
    p = -1.0 / 6.0 + z * p;
    p = 1.0 + z * p;
    *sn = x * p;

    p = 1.0 / 20922789888000.0;
    p = -1.0 / 87178291200.0 + z * p;
    p = 1.0 / 479001600.0 + z * p;
    p = -1.0 / 3628800.0 + z * p;
    p = 1.0 / 40320.0 + z * p;
    p = -1.0 / 720.0 + z * p;
    p = 1.0 / 24.0 + z * p;
    p = -0.5 + z * p;
    p = 1.0 + z * p;
    *cs = p;
}

static void wexp(int m, int len, float *wr, float *wi) {
    double pi = 3.14159265358979323846264338327950288;
    int k, num;
    double x, sn, cs, t;
    if (m == 0) {
        *wr = 1.0f;
        *wi = 0.0f;
        return;
    }
    k = (4 * m + (len >> 1)) / len;
    num = 4 * m - k * len;
    x = pi * (double)num / (double)(len << 1);
    sincos_tiny(x, &sn, &cs);
    switch (k & 3) {
    case 1:
        t = cs;
        cs = -sn;
        sn = t;
        break;
    case 2:
        sn = -sn;
        cs = -cs;
        break;
    case 3:
        t = -cs;
        cs = sn;
        sn = t;
        break;
    default:
        break;
    }
    *wr = (float)cs;
    *wi = (float)(-sn);
}

static void init_rev8(void) {
    int i;
    if (g_rev_ready)
        return;
    for (i = 0; i < 256; i++) {
        unsigned r = 0, x = (unsigned)i;
        int b;
        for (b = 0; b < 8; b++) {
            r = (r << 1) | (x & 1u);
            x >>= 1;
        }
        g_rev8[i] = (uint8_t)r;
    }
    g_rev_ready = 1;
}

static void build_twiddles(int n) {
    int len = n;
    int off = 0;
    int s = 0;
    if (g_built_n == n)
        return;
    while (len >= 4) {
        int quarter = len >> 2;
        int t, j;
        g_stage_off[s++] = off;
        for (t = 0; t < 3; t++) {
            int mult = t + 1;
            for (j = 0; j < quarter; j++)
                wexp(mult * j, len, &g_twr[off + t * quarter + j],
                     &g_twi[off + t * quarter + j]);
        }
        off += 3 * quarter;
        len >>= 2;
    }
    g_nstage = s;
    g_has_r2 = (len == 2);
    g_built_n = n;
}

static inline void r4_body(vf ar, vf ai, vf br, vf bi, vf cr, vf ci, vf dr, vf di,
                           vf w1r, vf w1i, vf w2r, vf w2i, vf w3r, vf w3i,
                           vf *o0r, vf *o0i, vf *o1r, vf *o1i,
                           vf *o2r, vf *o2i, vf *o3r, vf *o3i) {
    vf t0r = spu_add((vec_float4)ar, (vec_float4)cr);
    vf t0i = spu_add((vec_float4)ai, (vec_float4)ci);
    vf t1r = spu_sub((vec_float4)ar, (vec_float4)cr);
    vf t1i = spu_sub((vec_float4)ai, (vec_float4)ci);
    vf t2r = spu_add((vec_float4)br, (vec_float4)dr);
    vf t2i = spu_add((vec_float4)bi, (vec_float4)di);
    vf t3r = spu_sub((vec_float4)br, (vec_float4)dr);
    vf t3i = spu_sub((vec_float4)bi, (vec_float4)di);
    vf u1r = spu_sub((vec_float4)t0r, (vec_float4)t2r);
    vf u1i = spu_sub((vec_float4)t0i, (vec_float4)t2i);
    vf u2r = spu_add((vec_float4)t1r, (vec_float4)t3i);
    vf u2i = spu_sub((vec_float4)t1i, (vec_float4)t3r);
    vf u3r = spu_sub((vec_float4)t1r, (vec_float4)t3i);
    vf u3i = spu_add((vec_float4)t1i, (vec_float4)t3r);
    *o0r = spu_add((vec_float4)t0r, (vec_float4)t2r);
    *o0i = spu_add((vec_float4)t0i, (vec_float4)t2i);
    *o1r = spu_nmsub((vec_float4)u1i, (vec_float4)w2i, spu_mul((vec_float4)u1r, (vec_float4)w2r));
    *o1i = spu_madd((vec_float4)u1r, (vec_float4)w2i, spu_mul((vec_float4)u1i, (vec_float4)w2r));
    *o2r = spu_nmsub((vec_float4)u2i, (vec_float4)w1i, spu_mul((vec_float4)u2r, (vec_float4)w1r));
    *o2i = spu_madd((vec_float4)u2r, (vec_float4)w1i, spu_mul((vec_float4)u2i, (vec_float4)w1r));
    *o3r = spu_nmsub((vec_float4)u3i, (vec_float4)w3i, spu_mul((vec_float4)u3r, (vec_float4)w3r));
    *o3i = spu_madd((vec_float4)u3r, (vec_float4)w3i, spu_mul((vec_float4)u3i, (vec_float4)w3r));
}

static void stage_r4_vec(float *re, float *im, int n, int len, int quarter, int off) {
    int i;
    const float *wr1 = g_twr + off;
    const float *wi1 = g_twi + off;
    const float *wr2 = wr1 + quarter;
    const float *wi2 = wi1 + quarter;
    const float *wr3 = wr2 + quarter;
    const float *wi3 = wi2 + quarter;
    for (i = 0; i < n; i += len) {
        int j;
        for (j = 0; j < quarter; j += 4) {
            vf ar = vload(re + i + j);
            vf ai = vload(im + i + j);
            vf br = vload(re + i + j + quarter);
            vf bi = vload(im + i + j + quarter);
            vf cr = vload(re + i + j + 2 * quarter);
            vf ci = vload(im + i + j + 2 * quarter);
            vf dr = vload(re + i + j + 3 * quarter);
            vf di = vload(im + i + j + 3 * quarter);
            vf w1r = vload(wr1 + j);
            vf w1i = vload(wi1 + j);
            vf w2r = vload(wr2 + j);
            vf w2i = vload(wi2 + j);
            vf w3r = vload(wr3 + j);
            vf w3i = vload(wi3 + j);
            vf o0r, o0i, o1r, o1i, o2r, o2i, o3r, o3i;
            r4_body(ar, ai, br, bi, cr, ci, dr, di, w1r, w1i, w2r, w2i, w3r, w3i,
                    &o0r, &o0i, &o1r, &o1i, &o2r, &o2i, &o3r, &o3i);
            vstore(re + i + j, o0r);
            vstore(im + i + j, o0i);
            vstore(re + i + j + quarter, o1r);
            vstore(im + i + j + quarter, o1i);
            vstore(re + i + j + 2 * quarter, o2r);
            vstore(im + i + j + 2 * quarter, o2i);
            vstore(re + i + j + 3 * quarter, o3r);
            vstore(im + i + j + 3 * quarter, o3i);
        }
    }
}

static void transpose4(vf r0, vf r1, vf r2, vf r3, vf *a, vf *b, vf *c, vf *d) {
    vf t0 = vshuf(r0, r1, sh_tr_lo);
    vf t1 = vshuf(r0, r1, sh_tr_hi);
    vf t2 = vshuf(r2, r3, sh_tr_lo);
    vf t3 = vshuf(r2, r3, sh_tr_hi);
    *a = vshuf(t0, t2, sh_tr_a);
    *b = vshuf(t0, t2, sh_tr_b);
    *c = vshuf(t1, t3, sh_tr_a);
    *d = vshuf(t1, t3, sh_tr_b);
}

static void stage_len4(float *re, float *im, int n) {
    int i;
    for (i = 0; i < n; i += 16) {
        vf r0 = vload(re + i);
        vf r1 = vload(re + i + 4);
        vf r2 = vload(re + i + 8);
        vf r3 = vload(re + i + 12);
        vf i0 = vload(im + i);
        vf i1 = vload(im + i + 4);
        vf i2 = vload(im + i + 8);
        vf i3 = vload(im + i + 12);
        vf ar, br, cr, dr, ai, bi, ci, di;
        vf t0r, t0i, t1r, t1i, t2r, t2i, t3r, t3i;
        vf y0r, y1r, y2r, y3r, y0i, y1i, y2i, y3i;
        transpose4(r0, r1, r2, r3, &ar, &br, &cr, &dr);
        transpose4(i0, i1, i2, i3, &ai, &bi, &ci, &di);
        t0r = spu_add((vec_float4)ar, (vec_float4)cr);
        t0i = spu_add((vec_float4)ai, (vec_float4)ci);
        t1r = spu_sub((vec_float4)ar, (vec_float4)cr);
        t1i = spu_sub((vec_float4)ai, (vec_float4)ci);
        t2r = spu_add((vec_float4)br, (vec_float4)dr);
        t2i = spu_add((vec_float4)bi, (vec_float4)di);
        t3r = spu_sub((vec_float4)br, (vec_float4)dr);
        t3i = spu_sub((vec_float4)bi, (vec_float4)di);
        y0r = spu_add((vec_float4)t0r, (vec_float4)t2r);
        y0i = spu_add((vec_float4)t0i, (vec_float4)t2i);
        y1r = spu_sub((vec_float4)t0r, (vec_float4)t2r);
        y1i = spu_sub((vec_float4)t0i, (vec_float4)t2i);
        y2r = spu_add((vec_float4)t1r, (vec_float4)t3i);
        y2i = spu_sub((vec_float4)t1i, (vec_float4)t3r);
        y3r = spu_sub((vec_float4)t1r, (vec_float4)t3i);
        y3i = spu_add((vec_float4)t1i, (vec_float4)t3r);
        transpose4(y0r, y1r, y2r, y3r, &r0, &r1, &r2, &r3);
        transpose4(y0i, y1i, y2i, y3i, &i0, &i1, &i2, &i3);
        vstore(re + i, r0);
        vstore(re + i + 4, r1);
        vstore(re + i + 8, r2);
        vstore(re + i + 12, r3);
        vstore(im + i, i0);
        vstore(im + i + 4, i1);
        vstore(im + i + 8, i2);
        vstore(im + i + 12, i3);
    }
}

static void stage_len8(float *re, float *im, int n, int off) {
    vf w1r = (vf){g_twr[off], g_twr[off + 1], g_twr[off], g_twr[off + 1]};
    vf w1i = (vf){g_twi[off], g_twi[off + 1], g_twi[off], g_twi[off + 1]};
    vf w2r = (vf){g_twr[off + 2], g_twr[off + 3], g_twr[off + 2], g_twr[off + 3]};
    vf w2i = (vf){g_twi[off + 2], g_twi[off + 3], g_twi[off + 2], g_twi[off + 3]};
    vf w3r = (vf){g_twr[off + 4], g_twr[off + 5], g_twr[off + 4], g_twr[off + 5]};
    vf w3i = (vf){g_twi[off + 4], g_twi[off + 5], g_twi[off + 4], g_twi[off + 5]};
    int i;
    for (i = 0; i < n; i += 16) {
        vf a0 = vload(re + i);
        vf a1 = vload(re + i + 4);
        vf b0 = vload(re + i + 8);
        vf b1 = vload(re + i + 12);
        vf c0 = vload(im + i);
        vf c1 = vload(im + i + 4);
        vf d0 = vload(im + i + 8);
        vf d1 = vload(im + i + 12);
        vf ar = vshuf(a0, b0, sh_pair_lo);
        vf br = vshuf(a0, b0, sh_pair_hi);
        vf cr = vshuf(a1, b1, sh_pair_lo);
        vf dr = vshuf(a1, b1, sh_pair_hi);
        vf ai = vshuf(c0, d0, sh_pair_lo);
        vf bi = vshuf(c0, d0, sh_pair_hi);
        vf ci = vshuf(c1, d1, sh_pair_lo);
        vf di = vshuf(c1, d1, sh_pair_hi);
        vf o0r, o0i, o1r, o1i, o2r, o2i, o3r, o3i;
        r4_body(ar, ai, br, bi, cr, ci, dr, di, w1r, w1i, w2r, w2i, w3r, w3i,
                &o0r, &o0i, &o1r, &o1i, &o2r, &o2i, &o3r, &o3i);
        vstore(re + i, vshuf(o0r, o1r, sh_pair_lo));
        vstore(re + i + 4, vshuf(o2r, o3r, sh_pair_lo));
        vstore(re + i + 8, vshuf(o0r, o1r, sh_pair_hi));
        vstore(re + i + 12, vshuf(o2r, o3r, sh_pair_hi));
        vstore(im + i, vshuf(o0i, o1i, sh_pair_lo));
        vstore(im + i + 4, vshuf(o2i, o3i, sh_pair_lo));
        vstore(im + i + 8, vshuf(o0i, o1i, sh_pair_hi));
        vstore(im + i + 12, vshuf(o2i, o3i, sh_pair_hi));
    }
}

static void stage_len2(float *re, float *im, int n) {
    int i;
    for (i = 0; i < n; i += 4) {
        vf vr = vload(re + i);
        vf vi = vload(im + i);
        vf er = vshuf(vr, vr, sh_dup_e);
        vf or_ = vshuf(vr, vr, sh_dup_o);
        vf ei = vshuf(vi, vi, sh_dup_e);
        vf oi = vshuf(vi, vi, sh_dup_o);
        vf sr = spu_add((vec_float4)er, (vec_float4)or_);
        vf dr = spu_sub((vec_float4)er, (vec_float4)or_);
        vf si = spu_add((vec_float4)ei, (vec_float4)oi);
        vf di = spu_sub((vec_float4)ei, (vec_float4)oi);
        vstore(re + i, vshuf(sr, dr, sh_sumdiff));
        vstore(im + i, vshuf(si, di, sh_sumdiff));
    }
}

static void bitreverse_split(float *re, float *im, int n, int logn) {
    int shift = 16 - logn;
    int i;
    for (i = 0; i < n; i++) {
        unsigned r = ((unsigned)g_rev8[i & 255] << 8) | g_rev8[(i >> 8) & 255];
        r >>= shift;
        if (i < (int)r) {
            float tr = re[i];
            float ti = im[i];
            re[i] = re[r];
            im[i] = im[r];
            re[r] = tr;
            im[r] = ti;
        }
    }
}

static void fft_split(float *re, float *im, int n, int logn) {
    int len = n;
    int s = 0;
    while (len >= 4) {
        int quarter = len >> 2;
        int off = g_stage_off[s++];
        if (quarter >= 4)
            stage_r4_vec(re, im, n, len, quarter, off);
        else if (quarter == 2)
            stage_len8(re, im, n, off);
        else
            stage_len4(re, im, n);
        len >>= 2;
    }
    if (g_has_r2)
        stage_len2(re, im, n);
    bitreverse_split(re, im, n, logn);
}

static void load_split(float *re, float *im, uint64_t ea, int n) {
    int off = 0;
    while (off < n) {
        int cnt = n - off;
        int k;
        unsigned bytes;
        if (cnt > 2048)
            cnt = 2048;
        bytes = (unsigned)cnt << 3;
        mfc_get(g_chunk, ea + ((uint64_t)off << 3), bytes, 0, 0, 0);
        dma_wait();
        for (k = 0; k < cnt; k += 4) {
            vf v0 = vload(g_chunk + (k << 1));
            vf v1 = vload(g_chunk + (k << 1) + 4);
            vstore(re + off + k, vshuf(v0, v1, sh_de_re));
            vstore(im + off + k, vshuf(v0, v1, sh_de_im));
        }
        off += cnt;
    }
}

static void store_split(const float *re, const float *im, uint64_t ea, int n) {
    int off = 0;
    while (off < n) {
        int cnt = n - off;
        int k;
        unsigned bytes;
        if (cnt > 2048)
            cnt = 2048;
        for (k = 0; k < cnt; k += 4) {
            vf rr = vload(re + off + k);
            vf ii = vload(im + off + k);
            vstore(g_chunk + (k << 1), vshuf(rr, ii, sh_pk_lo));
            vstore(g_chunk + (k << 1) + 4, vshuf(rr, ii, sh_pk_hi));
        }
        bytes = (unsigned)cnt << 3;
        mfc_put(g_chunk, ea + ((uint64_t)off << 3), bytes, 0, 0, 0);
        dma_wait();
        off += cnt;
    }
}

int cb_kernel(const cb_ctrl_t *c) {
    uint32_t spe = c->spe_index;
    uint32_t nspe = c->spe_count;
    uint64_t B, base, rem, begin, count, bi;
    int n, logn;
    uint64_t stride, ea_in, ea_out;
    if (nspe == 0)
        return 0;
    B = c->m;
    n = (int)c->n;
    if (n < 4 || n > 8192 || (n & (n - 1)) != 0)
        return 0;
    base = B / nspe;
    rem = B % nspe;
    count = base + (spe < rem ? 1ull : 0ull);
    begin = (uint64_t)spe * base + (spe < rem ? (uint64_t)spe : rem);
    if (count == 0)
        return 0;
    logn = 31 - __builtin_clz((unsigned)n);
    init_rev8();
    build_twiddles(n);
    stride = (uint64_t)n << 3;
    ea_in = c->ea_in[0] + begin * stride;
    ea_out = c->ea_out[0] + begin * stride;
    for (bi = 0; bi < count; bi++) {
        load_split(g_re, g_im, ea_in, n);
        fft_split(g_re, g_im, n, logn);
        store_split(g_re, g_im, ea_out, n);
        ea_in += stride;
        ea_out += stride;
    }
    return 0;
}
