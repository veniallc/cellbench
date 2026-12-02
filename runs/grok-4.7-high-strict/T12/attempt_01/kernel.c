#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

/* Input-row tile x column tile. Output bursts are TR floats (512 B);
   input bursts are TC floats (256 B). Both are multiples of 16 B so every
   DMA is legal, and TR*TC*4 == 32 KiB. */
#define TR 128
#define TC 64

typedef struct {
    uint32_t size; /* big-endian: notify/stall in the top bits, size in the low 16 */
    uint32_t eal;
} list_el_t;

static float inbuf[2][TR * TC] __attribute__((aligned(128)));
static float outbuf[2][TR * TC] __attribute__((aligned(128)));
static list_el_t get_lists[2][TR] __attribute__((aligned(128)));
static list_el_t put_lists[2][TC] __attribute__((aligned(128)));

_Static_assert(TR % 4 == 0 && TC % 4 == 0, "tile must be a multiple of 4");
_Static_assert(sizeof(inbuf) + sizeof(outbuf) + sizeof(get_lists) + sizeof(put_lists) <= 160 * 1024,
               "dma buffers too large");

static inline vec_float4 vload(const float *p) {
    const vec_float4 *vp = (const vec_float4 *)__builtin_assume_aligned(p, 16);
    return *vp;
}

static inline void vstore(float *p, vec_float4 v) {
    vec_float4 *vp = (vec_float4 *)__builtin_assume_aligned(p, 16);
    *vp = v;
}

static void transpose_tile(const float *__restrict in, float *__restrict out, int tr, int tc) {
    const vec_uchar16 sh_l = (vec_uchar16){0, 1, 2, 3, 16, 17, 18, 19, 4, 5, 6, 7, 20, 21, 22, 23};
    const vec_uchar16 sh_h = (vec_uchar16){8, 9, 10, 11, 24, 25, 26, 27, 12, 13, 14, 15, 28, 29, 30, 31};
    const vec_uchar16 sh_a = (vec_uchar16){0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23};
    const vec_uchar16 sh_b = (vec_uchar16){8, 9, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31};
    const int step = tr << 2; /* 4 output rows, in floats */

    for (int i = 0; i < tr; i += 4) {
        const float *ra = in + (i + 0) * tc;
        const float *rb = in + (i + 1) * tc;
        const float *rc = in + (i + 2) * tc;
        const float *rd = in + (i + 3) * tc;
        float *p = out + i;
        int j = 0;

        for (; j + 8 <= tc; j += 8) {
            vec_float4 a0 = vload(ra + j);
            vec_float4 b0 = vload(rb + j);
            vec_float4 c0 = vload(rc + j);
            vec_float4 d0 = vload(rd + j);
            vec_float4 a1 = vload(ra + j + 4);
            vec_float4 b1 = vload(rb + j + 4);
            vec_float4 c1 = vload(rc + j + 4);
            vec_float4 d1 = vload(rd + j + 4);

            vec_float4 t0 = spu_shuffle(a0, b0, sh_l);
            vec_float4 t1 = spu_shuffle(a0, b0, sh_h);
            vec_float4 t2 = spu_shuffle(c0, d0, sh_l);
            vec_float4 t3 = spu_shuffle(c0, d0, sh_h);
            vec_float4 u0 = spu_shuffle(a1, b1, sh_l);
            vec_float4 u1 = spu_shuffle(a1, b1, sh_h);
            vec_float4 u2 = spu_shuffle(c1, d1, sh_l);
            vec_float4 u3 = spu_shuffle(c1, d1, sh_h);

            vstore(p, spu_shuffle(t0, t2, sh_a));
            vstore(p + tr, spu_shuffle(t0, t2, sh_b));
            vstore(p + 2 * tr, spu_shuffle(t1, t3, sh_a));
            vstore(p + 3 * tr, spu_shuffle(t1, t3, sh_b));
            p += step;
            vstore(p, spu_shuffle(u0, u2, sh_a));
            vstore(p + tr, spu_shuffle(u0, u2, sh_b));
            vstore(p + 2 * tr, spu_shuffle(u1, u3, sh_a));
            vstore(p + 3 * tr, spu_shuffle(u1, u3, sh_b));
            p += step;
        }
        for (; j < tc; j += 4) {
            vec_float4 a = vload(ra + j);
            vec_float4 b = vload(rb + j);
            vec_float4 c = vload(rc + j);
            vec_float4 d = vload(rd + j);
            vec_float4 t0 = spu_shuffle(a, b, sh_l);
            vec_float4 t1 = spu_shuffle(a, b, sh_h);
            vec_float4 t2 = spu_shuffle(c, d, sh_l);
            vec_float4 t3 = spu_shuffle(c, d, sh_h);
            vstore(p, spu_shuffle(t0, t2, sh_a));
            vstore(p + tr, spu_shuffle(t0, t2, sh_b));
            vstore(p + 2 * tr, spu_shuffle(t1, t3, sh_a));
            vstore(p + 3 * tr, spu_shuffle(t1, t3, sh_b));
            p += step;
        }
    }
}

/* List DMA. EAs are monotonic; a tile spans far less than 4 GiB, so the
   high half changes at most once. List commands need that half in the EA
   argument and the low half in each element. */
static void dma_list_io(int put, void *ls, const list_el_t *list, int nent,
                        uint64_t ea0, uint64_t stride, unsigned int tag) {
    unsigned char *p = (unsigned char *)ls;
    int i = 0;
    if (nent <= 0) return;

    while (i < nent) {
        uint64_t ea = ea0 + (uint64_t)i * stride;
        uint32_t hi = (uint32_t)(ea >> 32);
        int j = i + 1;
        unsigned int data = list[i].size;
        while (j < nent && (j - i) < 2048) {
            uint64_t eaj = ea0 + (uint64_t)j * stride;
            if ((uint32_t)(eaj >> 32) != hi) break;
            data += list[j].size;
            j++;
        }
        {
            uint64_t ea_hi = ((uint64_t)hi) << 32;
            unsigned int lsz = (unsigned int)(j - i) * 8u;
            if (put)
                mfc_putl(p, ea_hi, (void *)(list + i), lsz, tag, 0, 0);
            else
                mfc_getl(p, ea_hi, (void *)(list + i), lsz, tag, 0, 0);
        }
        p += data;
        i = j;
    }
}

static void wait_tag(unsigned int tag) {
    mfc_write_tag_mask(1u << tag);
    (void)mfc_read_tag_status_all();
    __asm__ volatile("" ::: "memory");
}

static void start_get(int slot, unsigned int tag, uint64_t ea_in, uint64_t n,
                      uint64_t row, uint64_t col, int tr, int tc) {
    list_el_t *list = get_lists[slot];
    uint32_t bytes = (uint32_t)tc << 2;
    uint64_t stride = n << 2;
    uint64_t ea = ea_in + ((row * n + col) << 2);
    for (int r = 0; r < tr; r++) {
        list[r].size = bytes;
        list[r].eal = (uint32_t)ea;
        ea += stride;
    }
    dma_list_io(0, inbuf[slot], list, tr, ea_in + ((row * n + col) << 2), stride, tag);
}

static void start_put(int slot, unsigned int tag, uint64_t ea_out, uint64_t m,
                      uint64_t row, uint64_t col, int tr, int tc) {
    list_el_t *list = put_lists[slot];
    uint32_t bytes = (uint32_t)tr << 2;
    uint64_t stride = m << 2;
    uint64_t ea = ea_out + ((col * m + row) << 2);
    for (int j = 0; j < tc; j++) {
        list[j].size = bytes;
        list[j].eal = (uint32_t)ea;
        ea += stride;
    }
    __asm__ volatile("dsync" ::: "memory");
    dma_list_io(1, outbuf[slot], list, tc, ea_out + ((col * m + row) << 2), stride, tag);
}

static void tile_coords(int t, int nct, int start_c, uint64_t nrows, uint64_t n,
                        uint64_t *row_off, uint64_t *col, int *tr, int *tc) {
    int rt = t / nct;
    int k = t - rt * nct;
    int ct = k + start_c;
    uint64_t r0, c0, rrem, crem;
    if (ct >= nct) ct -= nct;
    r0 = (uint64_t)rt * (uint64_t)TR;
    c0 = (uint64_t)ct * (uint64_t)TC;
    rrem = nrows - r0;
    crem = n - c0;
    *row_off = r0;
    *col = c0;
    *tr = (int)(rrem < (uint64_t)TR ? rrem : (uint64_t)TR);
    *tc = (int)(crem < (uint64_t)TC ? crem : (uint64_t)TC);
}

int cb_kernel(const cb_ctrl_t *c) {
    const unsigned int tag_get[2] = {0u, 1u};
    const unsigned int tag_put[2] = {2u, 3u};
    uint64_t srow[2], scol[2];
    int str_[2], stc[2];
    int outstanding_put[2] = {0, 0};
    uint32_t spe, nspe;
    uint64_t m, n, groups, gbegin, gcount, row_begin, nrows;
    uint64_t ea_in, ea_out;
    int nct, nrt, ntiles, start_c;

    spe = c->spe_index;
    nspe = c->spe_count;
    m = c->m;
    n = c->n;
    if (nspe == 0 || m == 0 || n == 0) return 0;

    /* m and n are multiples of 4. Hand out 4-row groups so each SPE's
       output segments start and end on a 16-byte boundary and never share
       a quadword with another SPE. */
    groups = m >> 2;
    cb_slice(groups, spe, nspe, &gbegin, &gcount);
    row_begin = gbegin << 2;
    nrows = gcount << 2;
    if (nrows == 0) return 0;

    ea_in = c->ea_in[0];
    ea_out = c->ea_out[0];

    nct = (int)((n + (uint64_t)TC - 1u) / (uint64_t)TC);
    nrt = (int)((nrows + (uint64_t)TR - 1u) / (uint64_t)TR);
    ntiles = nrt * nct;
    if (ntiles <= 0 || nct <= 0) return 0;
    start_c = (int)(spe % (uint32_t)nct);

    {
        uint64_t row_off, col;
        int tr, tc;
        tile_coords(0, nct, start_c, nrows, n, &row_off, &col, &tr, &tc);
        srow[0] = row_begin + row_off;
        scol[0] = col;
        str_[0] = tr;
        stc[0] = tc;
        start_get(0, tag_get[0], ea_in, n, srow[0], scol[0], tr, tc);
    }

    for (int t = 0; t < ntiles; t++) {
        int s = t & 1;
        int ns = s ^ 1;

        if (t + 1 < ntiles) {
            uint64_t row_off, col;
            int tr, tc;
            tile_coords(t + 1, nct, start_c, nrows, n, &row_off, &col, &tr, &tc);
            srow[ns] = row_begin + row_off;
            scol[ns] = col;
            str_[ns] = tr;
            stc[ns] = tc;
            start_get(ns, tag_get[ns], ea_in, n, srow[ns], scol[ns], tr, tc);
        }

        wait_tag(tag_get[s]);
        if (outstanding_put[s]) {
            wait_tag(tag_put[s]);
            outstanding_put[s] = 0;
        }

        transpose_tile(inbuf[s], outbuf[s], str_[s], stc[s]);
        start_put(s, tag_put[s], ea_out, m, srow[s], scol[s], str_[s], stc[s]);
        outstanding_put[s] = 1;
    }

    if (outstanding_put[0]) wait_tag(tag_put[0]);
    if (outstanding_put[1]) wait_tag(tag_put[1]);
    return 0;
}
