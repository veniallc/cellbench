#include "cb_ctrl.h"
#include "cb_dma.h"
#include <spu_intrinsics.h>
#include <stdint.h>

#define CHUNK 2048u

typedef vector float v4f;
typedef vector unsigned int v4u;
typedef vector signed int v4i;
typedef union { v4f f; v4u u; v4i i; } vec_u;

static float bs[2][CHUNK] __attribute__((aligned(128)));
static float bk[2][CHUNK] __attribute__((aligned(128)));
static float bt[2][CHUNK] __attribute__((aligned(128)));
static float bc[2][CHUNK] __attribute__((aligned(128)));
static float bp[2][CHUNK] __attribute__((aligned(128)));

static inline v4f rcp_nr(v4f x)
{
    v4f y = spu_re(x);
    return y * (spu_splats(2.0f) - x * y);
}

static inline v4f rsqrt_nr(v4f x)
{
    v4f y = spu_rsqrte(x);
    return y * (spu_splats(1.5f) -
                spu_splats(0.5f) * x * y * y);
}

/* exp(r), for r in approximately [-0.347, 0.347]. */
static inline v4f exp_small(v4f r)
{
    v4f p = spu_splats(1.0f / 5040.0f);
    p = p * r + spu_splats(1.0f / 720.0f);
    p = p * r + spu_splats(1.0f / 120.0f);
    p = p * r + spu_splats(1.0f / 24.0f);
    p = p * r + spu_splats(1.0f / 6.0f);
    p = p * r + spu_splats(0.5f);
    p = p * r + spu_splats(1.0f);
    return p * r + spu_splats(1.0f);
}

/* exp(-z), z >= 0.  Tails below exp(-80) are immaterial here. */
static inline v4f exp_negative(v4f z)
{
    const v4f zero = spu_splats(0.0f);
    v4u big = spu_cmpgt(z, spu_splats(80.0f));
    v4f x = spu_sel(z, spu_splats(80.0f), big);
    v4i n = spu_convts(x * spu_splats(1.4426950408889634f) +
                       spu_splats(0.5f), 0);
    v4f nf = spu_convtf(n, 0);
    v4f r = (nf * spu_splats(0.693359375f) - x) +
            nf * spu_splats(-2.12194440e-4f);
    vec_u scale;
    scale.u = (v4u)((spu_splats(127) - n) << 23);
    v4f ans = exp_small(r) * scale.f;
    return spu_sel(ans, zero, big);
}

/* General exp, used for exp(-r*T). */
static inline v4f exp_general(v4f x)
{
    const v4f zero = spu_splats(0.0f);
    v4u low = spu_cmpgt(spu_splats(-80.0f), x);
    v4u high = spu_cmpgt(x, spu_splats(88.0f));
    x = spu_sel(x, spu_splats(-80.0f), low);
    x = spu_sel(x, spu_splats(88.0f), high);
    v4f y = x * spu_splats(1.4426950408889634f);
    v4u pos = spu_cmpgt(y, zero);
    y += spu_sel(spu_splats(-0.5f), spu_splats(0.5f), pos);
    v4i n = spu_convts(y, 0);
    v4f nf = spu_convtf(n, 0);
    v4f r = (x - nf * spu_splats(0.693359375f)) -
            nf * spu_splats(-2.12194440e-4f);
    vec_u scale;
    scale.u = (v4u)((n + spu_splats(127)) << 23);
    v4f ans = exp_small(r) * scale.f;
    return spu_sel(ans, zero, low);
}

/* Natural logarithm, with mantissa reduced to [sqrt(1/2),sqrt(2)]. */
static inline v4f log_positive(v4f x)
{
    vec_u u, m;
    u.f = x;
    v4u bits = u.u;
    v4i e = (v4i)((bits >> 23) & spu_splats(255u));
    e -= spu_splats(127);
    m.u = (bits & spu_splats(0x007fffffu)) | spu_splats(0x3f800000u);
    v4u adjust = spu_cmpgt(m.f, spu_splats(1.4142135623730951f));
    m.f = spu_sel(m.f, m.f * spu_splats(0.5f), adjust);
    e += (v4i)(adjust & spu_splats(1u));

    v4f y = (m.f - spu_splats(1.0f)) *
            rcp_nr(m.f + spu_splats(1.0f));
    v4f z = y * y;
    v4f p = spu_splats(1.0f / 9.0f);
    p = p * z + spu_splats(1.0f / 7.0f);
    p = p * z + spu_splats(0.2f);
    p = p * z + spu_splats(1.0f / 3.0f);
    p = p * z + spu_splats(1.0f);
    return spu_convtf(e, 0) * spu_splats(0.6931471805599453f) +
           spu_splats(2.0f) * y * p;
}

/* Abramowitz-Stegun erf approximation, formed directly as a normal CDF. */
static inline v4f normal_cdf(v4f d)
{
    const v4f zero = spu_splats(0.0f);
    const v4f one = spu_splats(1.0f);
    vec_u a;
    a.f = d;
    a.u &= spu_splats(0x7fffffffu);
    v4f x = a.f * spu_splats(0.7071067811865475f);
    v4f t = rcp_nr(one + spu_splats(0.3275911f) * x);
    v4f p = spu_splats(1.061405429f);
    p = p * t + spu_splats(-1.453152027f);
    p = p * t + spu_splats(1.421413741f);
    p = p * t + spu_splats(-0.284496736f);
    p = p * t + spu_splats(0.254829592f);
    v4f q = spu_splats(0.5f) * p * t * exp_negative(spu_splats(0.5f) * d * d);
    v4u neg = spu_cmpgt(zero, d);
    return spu_sel(one - q, q, neg);
}

static void calc_block(const float *s, const float *k, const float *t,
                       float *call, float *put, unsigned int count,
                       float rate, float sigma)
{
    unsigned int j;
    const v4f zero = spu_splats(0.0f);
    const v4f one = spu_splats(1.0f);

    if (!(sigma > 0.0f)) {
        for (j = 0; j < count; j += 4) {
            *(v4f *)(call + j) = zero;
            *(v4f *)(put + j) = zero;
        }
        return;
    }

    const v4f rv = spu_splats(rate);
    const v4f sv = spu_splats(sigma);
    const v4f inv_sigma = spu_splats(1.0f / sigma);
    const v4f drift = spu_splats(rate + 0.5f * sigma * sigma);

    for (j = 0; j < count; j += 4) {
        v4f S = *(const v4f *)(s + j);
        v4f K = *(const v4f *)(k + j);
        v4f T = *(const v4f *)(t + j);
        v4u valid = spu_cmpgt(S, zero) & spu_cmpgt(K, zero) &
                    spu_cmpgt(T, zero);
        v4f Ss = spu_sel(one, S, valid);
        v4f Ks = spu_sel(one, K, valid);
        v4f Ts = spu_sel(one, T, valid);

        v4f lr = log_positive(Ss * rcp_nr(Ks));
        v4f rs = rsqrt_nr(Ts);
        v4f d1 = (lr + drift * Ts) * (rs * inv_sigma);
        v4f d2 = d1 - sv * Ts * rs;
        v4f df = exp_general(-rv * Ts);
        v4f n1 = normal_cdf(d1);
        v4f n2 = normal_cdf(d2);
        v4f kd = K * df;
        v4f C = S * n1 - kd * n2;
        v4f P = kd * (one - n2) - S * (one - n1);
        *(v4f *)(call + j) = spu_sel(zero, C, valid);
        *(v4f *)(put + j) = spu_sel(zero, P, valid);
    }
}

static void generic_range(uint64_t index, uint64_t number,
                          const cb_ctrl_t *c, float rate, float sigma)
{
    while (number) {
        unsigned int take = number > CHUNK ? CHUNK : (unsigned int)number;
        unsigned int padded = (take + 3u) & ~3u;
        unsigned int j;
        cb_span_get(bs[0], c->ea_in[0] + index * 4u, take * 4u);
        cb_span_get(bk[0], c->ea_in[1] + index * 4u, take * 4u);
        cb_span_get(bt[0], c->ea_in[2] + index * 4u, take * 4u);
        for (j = take; j < padded; ++j) {
            bs[0][j] = 1.0f;
            bk[0][j] = 1.0f;
            bt[0][j] = 1.0f;
        }
        calc_block(bs[0], bk[0], bt[0], bc[0], bp[0], padded, rate, sigma);
        cb_span_put(bc[0], c->ea_out[0] + index * 4u, take * 4u);
        cb_span_put(bp[0], c->ea_out[1] + index * 4u, take * 4u);
        index += take;
        number -= take;
    }
}

static inline void wait_tag(unsigned int tag)
{
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
}

static inline void issue_get(unsigned int b, uint64_t index, unsigned int count,
                             const cb_ctrl_t *c)
{
    unsigned int bytes = count * 4u;
    unsigned int tag = b;
    mfc_get(bs[b], c->ea_in[0] + index * 4u, bytes, tag, 0, 0);
    mfc_get(bk[b], c->ea_in[1] + index * 4u, bytes, tag, 0, 0);
    mfc_get(bt[b], c->ea_in[2] + index * 4u, bytes, tag, 0, 0);
}

static inline void issue_put(unsigned int b, uint64_t index, unsigned int count,
                             const cb_ctrl_t *c)
{
    unsigned int bytes = count * 4u;
    unsigned int tag = b + 2u;
    mfc_put(bc[b], c->ea_out[0] + index * 4u, bytes, tag, 0, 0);
    mfc_put(bp[b], c->ea_out[1] + index * 4u, bytes, tag, 0, 0);
}

static void aligned_bulk(uint64_t index, unsigned int number,
                         const cb_ctrl_t *c, float rate, float sigma)
{
    unsigned int chunks = (number + CHUNK - 1u) / CHUNK;
    unsigned int ci;
    unsigned int first = number < CHUNK ? number : CHUNK;
    issue_get(0, index, first, c);

    for (ci = 0; ci < chunks; ++ci) {
        unsigned int cur = ci & 1u;
        unsigned int left = number - ci * CHUNK;
        unsigned int take = left < CHUNK ? left : CHUNK;
        wait_tag(cur);
        if (ci + 1u < chunks) {
            unsigned int next = cur ^ 1u;
            unsigned int nleft = number - (ci + 1u) * CHUNK;
            unsigned int ntake = nleft < CHUNK ? nleft : CHUNK;
            if (ci)
                wait_tag(next + 2u);
            issue_get(next, index + (uint64_t)(ci + 1u) * CHUNK, ntake, c);
        }
        calc_block(bs[cur], bk[cur], bt[cur], bc[cur], bp[cur], take,
                   rate, sigma);
        issue_put(cur, index + (uint64_t)ci * CHUNK, take, c);
    }
    mfc_write_tag_mask((1u << 2) | (1u << 3));
    mfc_read_tag_status_all();
}

int cb_kernel(const cb_ctrl_t *c)
{
    uint64_t n = c->n;
    uint32_t spe = c->spe_index;
    uint32_t nspe = c->spe_count;
    float rate = c->fparam[0];
    float sigma = c->fparam[1];
    uint64_t groups, base, rem, gb, gc, index, count;

    if (!nspe || spe >= nspe || !n)
        return 0;

    /* Internal slice boundaries are 16-byte boundaries in every array. */
    groups = n >> 2;
    base = groups / nspe;
    rem = groups % nspe;
    gb = (uint64_t)spe * base + (spe < rem ? spe : rem);
    gc = base + (spe < rem ? 1u : 0u);
    index = gb * 4u;
    count = gc * 4u;
    if (spe + 1u == nspe)
        count += n & 3u;
    if (!count)
        return 0;

    if (((c->ea_in[0] | c->ea_in[1] | c->ea_in[2] |
          c->ea_out[0] | c->ea_out[1]) & 15u) == 0) {
        unsigned int bulk = (unsigned int)(count & ~3u);
        if (bulk)
            aligned_bulk(index, bulk, c, rate, sigma);
        if (count & 3u)
            generic_range(index + bulk, count & 3u, c, rate, sigma);
    } else {
        generic_range(index, count, c, rate, sigma);
    }
    return 0;
}
