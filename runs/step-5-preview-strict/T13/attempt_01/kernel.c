/* T13 -- N-body accelerations, Cell Broadband Engine SPE kernel.
 *
 * Each SPE owns the output slice [begin, begin+count) given by
 * cb_slice().  Every particle j is needed for every output particle i,
 * so the whole position array is staged into local store in a
 * transposed (SoA) layout: X/Y/Z/M keep 4 consecutive particles per
 * 128-bit word.
 *
 * Inner loop, 4 particles per SIMD step:
 *     dx = X - x_i,  r2 = dx^2 + dy^2 + dz^2 + eps2,
 *     inv = rsqrt(r2)      (frsqrte estimate + one Newton step),
 *     s   = m_j * inv^3,
 *     acc += s * (dx, dy, dz)
 * The j == i term is skipped implicitly: dx = dy = dz = 0 leaves only
 * eps2 in r2, so its contribution is exactly zero.
 *
 * Accuracy: after one Newton step the estimate is accurate to ~1e-5
 * relative, and the four lane accumulators keep the summation error at
 * the same order -- comfortably inside the 2^-13 relative-to-sum|term_j|
 * budget of the double reference.
 */

#include <spu_intrinsics.h>
#include <spu_mfcio.h>

#include "cb_ctrl.h"
#include "cb_kernel.h"

#define MAXN 8192
#define N4   (MAXN / 4)

/* 16-byte element: whole-vector load plus per-lane scalar access */
typedef union {
    vec_float4 v;
    float f[4];
} v4u __attribute__((aligned(16)));

static v4u XS[N4] __attribute__((aligned(128)));
static v4u YS[N4] __attribute__((aligned(128)));
static v4u ZS[N4] __attribute__((aligned(128)));
static v4u MS[N4] __attribute__((aligned(128)));

static v4u OUT[64] __attribute__((aligned(128)));   /* 1 KiB out batch  */
static unsigned char STAGE[16448] __attribute__((aligned(128)));
static unsigned char TP[256] __attribute__((aligned(128)));   /* tail    */
static unsigned char OA[1088] __attribute__((aligned(128))); /* out rmw */

static inline float hsum4(vec_float4 v)
{
    return spu_extract(v, 0) + spu_extract(v, 1) +
           spu_extract(v, 2) + spu_extract(v, 3);
}

static inline void dt_wait(unsigned int mask)
{
    mfc_write_tag_mask(mask);
    mfc_read_tag_status_all();
}

/* Fetch `bytes` starting at ea into TP; the enclosing 16-byte block is
 * transferred, so a non block-aligned ea is covered as well. */
static void fetch_tail(unsigned long long ea, unsigned int bytes)
{
    unsigned long long base = ea & ~15ull;
    unsigned int skip = (unsigned int)(ea - base);
    unsigned int need = (bytes + skip + 15u) & ~15u;

    mfc_get(TP, base, need, 1, 0, 0);
    dt_wait(2u);
    if (skip)
        __builtin_memmove(TP, (char *)TP + skip, bytes);
}

/* Store `bytes` at ea, read-modify-writing the enclosing 16-byte
 * blocks when ea or bytes are not block aligned. */
static void store_out(unsigned long long ea, const void *src,
                      unsigned int bytes, unsigned int tag)
{
    unsigned long long base = ea & ~15ull;
    unsigned int skip = (unsigned int)(ea - base);
    unsigned int need = (bytes + skip + 15u) & ~15u;

    if (skip == 0u && (bytes & 15u) == 0u) {
        mfc_put(src, ea, bytes, tag, 0, 0);
    } else {
        mfc_get(OA, base, need, 1, 0, 0);
        dt_wait(2u);
        __builtin_memcpy((char *)OA + skip, src, bytes);
        mfc_put(OA, base, need, tag, 0, 0);
    }
    dt_wait(1u << tag);
}

int cb_kernel(const cb_ctrl_t *c)
{
    uint64_t n = c->n;
    uint32_t spe = c->spe_index;
    uint32_t nspe = c->spe_count;
    uint64_t begin, count;
    unsigned long long eain = c->ea_in[0];
    unsigned long long in_base;
    unsigned long long eaout = c->ea_out[0];
    unsigned int skip;
    uint32_t n4, tail, i, j, k, fill;
    const float *s;
    float *tp = (float *)0;

    if (n == 0u) return 0;
    if (n > MAXN) n = MAXN;

    cb_slice(n, spe, nspe, &begin, &count);
    if (count == 0u) return 0;

    n4  = (uint32_t)(n >> 2);
    tail = (uint32_t)(n & 3u);
    in_base = eain & ~15ull;
    skip = (unsigned int)(eain - in_base);

    /* ---- stage the particles into local store (SoA) ---- */
    for (k = 0; k < n4; ) {
        uint32_t cnt = n4 - k;
        if (cnt > 1024u) cnt = 1024u;
        if (skip) {
            uint32_t lim = (16448u - skip) >> 4;
            if (cnt > lim) cnt = lim;
        }
        mfc_get(STAGE, in_base + ((unsigned long long)k << 4),
                (cnt << 4) + skip, 1, 0, 0);
        dt_wait(2u);
        s = (const float *)((char *)STAGE + skip);
        for (j = 0; j < cnt; j++) {
            XS[k + j].f[0] = s[0];  XS[k + j].f[1] = s[4];
            XS[k + j].f[2] = s[8];  XS[k + j].f[3] = s[12];
            YS[k + j].f[0] = s[1];  YS[k + j].f[1] = s[5];
            YS[k + j].f[2] = s[9];  YS[k + j].f[3] = s[13];
            ZS[k + j].f[0] = s[2];  ZS[k + j].f[1] = s[6];
            ZS[k + j].f[2] = s[10]; ZS[k + j].f[3] = s[14];
            MS[k + j].f[0] = s[3];  MS[k + j].f[1] = s[7];
            MS[k + j].f[2] = s[11]; MS[k + j].f[3] = s[15];
            s += 16;
        }
        k += cnt;
    }
    if (tail) {
        fetch_tail(eain + ((unsigned long long)n4 << 4), tail * 16u);
        tp = (float *)TP;
    }

    /* ---- compute the accelerations and stream them out ---- */
    {
        const vec_float4 eps2  = spu_splats(0.01f);
        const vec_float4 chalf = spu_splats(0.5f);
        const vec_float4 c15   = spu_splats(1.5f);
        const vec_float4 zero  = spu_splats(0.0f);
        uint32_t b = (uint32_t)begin;
        uint32_t e = b + (uint32_t)count;
        uint64_t off = begin;

        fill = 0;
        for (i = b; i < e; i++) {
            uint32_t vofs = i >> 2;
            uint32_t lane = i & 3u;
            vec_float4 xi, yi, zi, axs, ays, azs;
            vec_float4 dx, dy, dz, r2, ee, hh, inv, im2, ss;
            float xii, yii, zii, ax, ay, az;
            unsigned int q;

            xii = XS[vofs].f[lane];
            yii = YS[vofs].f[lane];
            zii = ZS[vofs].f[lane];
            xi = spu_splats(xii);
            yi = spu_splats(yii);
            zi = spu_splats(zii);
            axs = zero; ays = zero; azs = zero;

            for (j = 0; j < n4; j++) {
                dx = spu_sub(XS[j].v, xi);
                dy = spu_sub(YS[j].v, yi);
                dz = spu_sub(ZS[j].v, zi);
                r2 = spu_add(spu_add(spu_mul(dx, dx), spu_mul(dy, dy)),
                             spu_add(spu_mul(dz, dz), eps2));
                ee  = spu_rsqrta(r2);                /* ~8 bit estimate   */
                hh  = spu_mul(spu_mul(r2, ee), ee); /* ~1 + 2*delta      */
                inv = spu_mul(ee, spu_sub(c15, spu_mul(hh, chalf)));
                im2 = spu_mul(inv, inv);              /* 1/r2             */
                ss  = spu_mul(spu_mul(MS[j].v, im2), inv);
                axs = spu_add(axs, spu_mul(ss, dx));
                ays = spu_add(ays, spu_mul(ss, dy));
                azs = spu_add(azs, spu_mul(ss, dz));
            }

            ax = hsum4(axs);
            ay = hsum4(ays);
            az = hsum4(azs);

            for (q = 0; q < tail; q++) {              /* n & 3 leftovers  */
                float mx = tp[4 * q + 0] - xii;
                float my = tp[4 * q + 1] - yii;
                float mz = tp[4 * q + 2] - zii;
                float mm = tp[4 * q + 3];
                float rr = mx * mx + my * my + mz * mz + 0.01f;
                float sg = mm / (rr * sqrtf(rr));
                ax += sg * mx; ay += sg * my; az += sg * mz;
            }

            OUT[fill].f[0] = ax;
            OUT[fill].f[1] = ay;
            OUT[fill].f[2] = az;
            OUT[fill].f[3] = 0.0f;
            fill++;

            if (fill == 64u) {
                store_out(eaout + (off << 4), OUT, 64u << 4, 2u);
                off += 64u;
                fill = 0;
            }
        }
        if (fill)
            store_out(eaout + (off << 4), OUT, fill << 4, 2u);
    }
    return 0;
}
