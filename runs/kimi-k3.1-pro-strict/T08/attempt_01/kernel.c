#include <stdint.h>
#include <string.h>
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include "cb_ctrl.h"

#define TILE 4096u
#define RAW_FLOATS (TILE + 68u)
#define GET_TAG 0
#define SMALL_TAG 3

static float xraw[2][RAW_FLOATS] __attribute__((aligned(128)));
static float xshift[3][RAW_FLOATS] __attribute__((aligned(128)));
static float yout[2][TILE] __attribute__((aligned(128)));
static vector float coeff[16] __attribute__((aligned(128)));
static unsigned char small_buf[16] __attribute__((aligned(16)));

static inline void wait_tag(unsigned int mask)
{
    mfc_write_tag_mask(mask);
    mfc_read_tag_status_all();
}

static void issue_input(unsigned int slot, unsigned long long ea,
                        unsigned int count)
{
    unsigned long long base = ea & ~15ull;
    unsigned int skip = (unsigned int)(ea - base);
    unsigned int bytes = (count + 63u) * 4u;
    unsigned int need = (bytes + skip + 15u) & ~15u;
    unsigned char *p = (unsigned char *)xraw[slot];

    mfc_get(p, base, 16384u, GET_TAG, 0, 0);
    if (need > 16384u)
        mfc_get(p + 16384u, base + 16384u, need - 16384u,
                GET_TAG, 0, 0);
}

static void prepare_input(unsigned int slot, unsigned long long ea,
                          unsigned int count)
{
    float *x0 = xraw[slot];
    unsigned int skip = (unsigned int)(ea & 15u);
    unsigned int samples = count + 63u;

    memmove(x0, (unsigned char *)x0 + skip, samples * 4u);
    memcpy(xshift[0], x0 + 1, (samples - 1u) * 4u);
    memcpy(xshift[1], x0 + 2, (samples - 2u) * 4u);
    memcpy(xshift[2], x0 + 3, (samples - 3u) * 4u);
}

static inline float horizontal_sum(vector float v)
{
    v = spu_add(v, spu_rlqw(v, 4));
    v = spu_add(v, spu_rlqw(v, 8));
    return spu_extract(v, 0);
}

static void compute_tile(const float *x0, float *y, unsigned int count)
{
    unsigned int base = 0;

    while (base + 64u <= count) {
        unsigned int r;
        for (r = 0; r < 4u; ++r) {
            const float *xp = r == 0u ? x0 : xshift[r - 1u];
            const vector float *v =
                (const vector float *)(const void *)(xp + base);
            vector float a[16];
            unsigned int j, k;

#pragma GCC unroll 16
            for (j = 0; j < 16u; ++j)
                a[j] = spu_splats(0.0f);

#pragma GCC unroll 16
            for (k = 0; k < 16u; ++k) {
                vector float h = coeff[k];
#pragma GCC unroll 16
                for (j = 0; j < 16u; ++j)
                    a[j] = spu_madd(v[j + k], h, a[j]);
            }

#pragma GCC unroll 16
            for (j = 0; j < 16u; ++j)
                y[base + r + 4u * j] = horizontal_sum(a[j]);
        }
        base += 64u;
    }

    for (; base < count; ++base) {
        unsigned int r = base & 3u;
        const float *xp = r == 0u ? x0 : xshift[r - 1u];
        const vector float *v =
            (const vector float *)(const void *)(xp + (base - r));
        vector float a = spu_splats(0.0f);
        unsigned int k;
#pragma GCC unroll 16
        for (k = 0; k < 16u; ++k)
            a = spu_madd(v[k], coeff[k], a);
        y[base] = horizontal_sum(a);
    }
}

static void put_small(const void *src, unsigned long long ea,
                      unsigned int bytes)
{
    const unsigned char *s = (const unsigned char *)src;
    while (bytes) {
        unsigned int n;
        if ((ea & 7u) == 0u)
            n = 8u;
        else if ((ea & 3u) == 0u)
            n = 4u;
        else if ((ea & 1u) == 0u)
            n = 2u;
        else
            n = 1u;
        if (n > bytes) {
            if (n == 8u && bytes >= 4u && (ea & 3u) == 0u)
                n = 4u;
            else if (n >= 4u && bytes >= 2u && (ea & 1u) == 0u)
                n = 2u;
            else
                n = 1u;
        }
        memcpy(small_buf, s, n);
        mfc_put(small_buf, ea, n, SMALL_TAG, 0, 0);
        wait_tag(1u << SMALL_TAG);
        s += n;
        ea += n;
        bytes -= n;
    }
}

static void issue_output(const float *src, unsigned long long ea,
                         unsigned int bytes, unsigned int tag)
{
    const unsigned char *s = (const unsigned char *)src;
    unsigned int head = (unsigned int)((16u - (ea & 15u)) & 15u);
    unsigned int full;

    if (head > bytes)
        head = bytes;
    if (head) {
        put_small(s, ea, head);
        s += head;
        ea += head;
        bytes -= head;
    }

    full = bytes & ~15u;
    if (full) {
        mfc_put((void *)s, ea, full, tag, 0, 0);
        s += full;
        ea += full;
        bytes -= full;
    }
    if (bytes)
        put_small(s, ea, bytes);
}

int cb_kernel(const cb_ctrl_t *c)
{
    uint64_t begin64, count64;
    unsigned long long xea = c->ea_in[0];
    unsigned long long yea = c->ea_out[0];
    unsigned int total, off, tile, cur;
    unsigned long long hea, hbase;
    unsigned int hskip, hneed;

    cb_slice(c->n, c->spe_index, c->spe_count, &begin64, &count64);
    total = (unsigned int)count64;
    if (total == 0u)
        return 0;

    hea = c->ea_in[1];
    hbase = hea & ~15ull;
    hskip = (unsigned int)(hea - hbase);
    hneed = (256u + hskip + 15u) & ~15u;
    mfc_get(xraw[0], hbase, hneed, GET_TAG, 0, 0);
    wait_tag(1u << GET_TAG);
    memcpy(coeff, (unsigned char *)xraw[0] + hskip, 256u);

    tile = total < TILE ? total : TILE;
    issue_input(0u, xea + 4ull * begin64, tile);
    wait_tag(1u << GET_TAG);
    prepare_input(0u, xea + 4ull * begin64, tile);

    off = 0u;
    cur = 0u;
    for (;;) {
        unsigned int next_off = off + tile;
        unsigned int next_tile = 0u;
        unsigned int next = cur ^ 1u;
        unsigned int out_tag = 1u + cur;

        if (next_off < total) {
            next_tile = total - next_off;
            if (next_tile > TILE)
                next_tile = TILE;
            issue_input(next, xea + 4ull * (begin64 + next_off), next_tile);
        }

        wait_tag(1u << out_tag);
        compute_tile(xraw[cur], yout[cur], tile);
        issue_output(yout[cur], yea + 4ull * (begin64 + off),
                     tile * 4u, out_tag);

        if (next_tile == 0u)
            break;

        wait_tag(1u << GET_TAG);
        prepare_input(next, xea + 4ull * (begin64 + next_off), next_tile);
        cur = next;
        off = next_off;
        tile = next_tile;
    }

    wait_tag((1u << 1) | (1u << 2));
    return 0;
}
