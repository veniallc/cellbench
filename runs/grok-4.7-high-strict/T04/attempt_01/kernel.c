#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include "cb_ctrl.h"

/* 64x64x64 tiles. Eight-row by 16-col register kernel, A/B double buffered. */
#define BM 64u
#define BN 64u
#define BK 64u

typedef vector float v4f;
typedef vector float __attribute__((may_alias)) v4fa;

typedef struct __attribute__((aligned(8))) {
    uint32_t size;
    uint32_t eal;
} list_el_t;

static float Abuf[2][BM * BK] __attribute__((aligned(128)));
static float Bbuf[2][BK * BN] __attribute__((aligned(128)));
static float Cbuf[BM * BN] __attribute__((aligned(128)));
static list_el_t Alist[2][BM] __attribute__((aligned(128)));
static list_el_t Blist[2][BK] __attribute__((aligned(128)));

static inline __attribute__((always_inline)) v4f vload(const float *p)
{
    return *(const v4fa *)p;
}

static inline __attribute__((always_inline)) void vstore(float *p, v4f v)
{
    *(v4fa *)p = v;
}

static void dma_wait(unsigned int tag)
{
    __asm__ __volatile__("" ::: "memory");
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
    __asm__ __volatile__("" ::: "memory");
}

static void issue_bytes(int put, unsigned char *ls, uint64_t ea,
                        uint64_t nbytes, unsigned int tag)
{
    while (nbytes) {
        uint32_t chunk = nbytes > 16384ull ? 16384u : (uint32_t)nbytes;
        if (put)
            mfc_put(ls, ea, chunk, tag, 0, 0);
        else
            mfc_get(ls, ea, chunk, tag, 0, 0);
        ls += chunk;
        ea += chunk;
        nbytes -= chunk;
    }
}

/* Pack `nrows` fragments of `bytes` (16-byte aligned) into a contiguous LS buffer. */
static void issue_strided(int put, void *ls, list_el_t *list, uint32_t list_cap,
                          uint64_t ea, uint32_t bytes, uint64_t stride,
                          uint32_t nrows, unsigned int tag)
{
    unsigned char *dst = (unsigned char *)ls;
    uint32_t i;

    __asm__ __volatile__("" ::: "memory");
    if (nrows == 0 || bytes == 0)
        return;

    if (((ea | stride) & 15ull) == 0 && (bytes & 15u) == 0 &&
        stride == (uint64_t)bytes) {
        issue_bytes(put, dst, ea, (uint64_t)bytes * nrows, tag);
        __asm__ __volatile__("" ::: "memory");
        return;
    }

    if (list && nrows <= list_cap && bytes <= 16384u &&
        (bytes & 15u) == 0 && ((ea | stride) & 15ull) == 0) {
        uint64_t last = ea + (uint64_t)(nrows - 1u) * stride;
        if ((ea >> 32) == (last >> 32)) {
            for (i = 0; i < nrows; i++) {
                uint64_t a = ea + (uint64_t)i * stride;
                list[i].size = bytes;
                list[i].eal = (uint32_t)a;
            }
            __asm__ __volatile__("" ::: "memory");
            if (put)
                mfc_putl(ls, ea & 0xffffffff00000000ull, list, nrows * 8u, tag, 0, 0);
            else
                mfc_getl(ls, ea & 0xffffffff00000000ull, list, nrows * 8u, tag, 0, 0);
            __asm__ __volatile__("" ::: "memory");
            return;
        }
    }

    for (i = 0; i < nrows; i++)
        issue_bytes(put, dst + (uint64_t)i * bytes, ea + (uint64_t)i * stride, bytes, tag);
    __asm__ __volatile__("" ::: "memory");
}

static void zero_floats(float *p, uint32_t n)
{
    v4f z = spu_splats(0.0f);
    uint32_t i = 0;
    for (; i + 4u <= n; i += 4u)
        vstore(p + i, z);
    for (; i < n; i++)
        p[i] = 0.0f;
}

#define ROW8(mask, b0, b1, b2, b3)                                                         \
    do {                                                                                   \
        v4f s;                                                                             \
        s = spu_shuffle(av0, av0, mask);                                                   \
        c00 = spu_madd(s, b0, c00); c01 = spu_madd(s, b1, c01);                           \
        c02 = spu_madd(s, b2, c02); c03 = spu_madd(s, b3, c03);                           \
        s = spu_shuffle(av1, av1, mask);                                                   \
        c10 = spu_madd(s, b0, c10); c11 = spu_madd(s, b1, c11);                           \
        c12 = spu_madd(s, b2, c12); c13 = spu_madd(s, b3, c13);                           \
        s = spu_shuffle(av2, av2, mask);                                                   \
        c20 = spu_madd(s, b0, c20); c21 = spu_madd(s, b1, c21);                           \
        c22 = spu_madd(s, b2, c22); c23 = spu_madd(s, b3, c23);                           \
        s = spu_shuffle(av3, av3, mask);                                                   \
        c30 = spu_madd(s, b0, c30); c31 = spu_madd(s, b1, c31);                           \
        c32 = spu_madd(s, b2, c32); c33 = spu_madd(s, b3, c33);                           \
        s = spu_shuffle(av4, av4, mask);                                                   \
        c40 = spu_madd(s, b0, c40); c41 = spu_madd(s, b1, c41);                           \
        c42 = spu_madd(s, b2, c42); c43 = spu_madd(s, b3, c43);                           \
        s = spu_shuffle(av5, av5, mask);                                                   \
        c50 = spu_madd(s, b0, c50); c51 = spu_madd(s, b1, c51);                           \
        c52 = spu_madd(s, b2, c52); c53 = spu_madd(s, b3, c53);                           \
        s = spu_shuffle(av6, av6, mask);                                                   \
        c60 = spu_madd(s, b0, c60); c61 = spu_madd(s, b1, c61);                           \
        c62 = spu_madd(s, b2, c62); c63 = spu_madd(s, b3, c63);                           \
        s = spu_shuffle(av7, av7, mask);                                                   \
        c70 = spu_madd(s, b0, c70); c71 = spu_madd(s, b1, c71);                           \
        c72 = spu_madd(s, b2, c72); c73 = spu_madd(s, b3, c73);                           \
    } while (0)

#define KSTEP(mask)                                                                        \
    do {                                                                                   \
        v4f b0 = vload(bp);                                                               \
        v4f b1 = vload(bp + 4);                                                           \
        v4f b2 = vload(bp + 8);                                                           \
        v4f b3 = vload(bp + 12);                                                          \
        bp += ldb;                                                                        \
        ROW8(mask, b0, b1, b2, b3);                                                       \
    } while (0)

__attribute__((noinline))
static void kern8x16(const float *A, const float *B, float *C,
                     uint32_t kb, uint32_t lda, uint32_t ldb, uint32_t ldc)
{
    vector unsigned char m0 = (vector unsigned char){0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3};
    vector unsigned char m1 = (vector unsigned char){4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7};
    vector unsigned char m2 = (vector unsigned char){8, 9, 10, 11, 8, 9, 10, 11, 8, 9, 10, 11, 8, 9, 10, 11};
    vector unsigned char m3 = (vector unsigned char){12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15};

    A = (const float *)__builtin_assume_aligned(A, 16);
    B = (const float *)__builtin_assume_aligned(B, 16);
    C = (float *)__builtin_assume_aligned(C, 16);

    const float *a0 = A;
    const float *a1 = A + lda;
    const float *a2 = A + lda * 2u;
    const float *a3 = A + lda * 3u;
    const float *a4 = A + lda * 4u;
    const float *a5 = A + lda * 5u;
    const float *a6 = A + lda * 6u;
    const float *a7 = A + lda * 7u;
    const float *bp = B;

    float *r0 = C;
    float *r1 = C + ldc;
    float *r2 = C + ldc * 2u;
    float *r3 = C + ldc * 3u;
    float *r4 = C + ldc * 4u;
    float *r5 = C + ldc * 5u;
    float *r6 = C + ldc * 6u;
    float *r7 = C + ldc * 7u;

    v4f c00 = vload(r0 + 0), c01 = vload(r0 + 4), c02 = vload(r0 + 8), c03 = vload(r0 + 12);
    v4f c10 = vload(r1 + 0), c11 = vload(r1 + 4), c12 = vload(r1 + 8), c13 = vload(r1 + 12);
    v4f c20 = vload(r2 + 0), c21 = vload(r2 + 4), c22 = vload(r2 + 8), c23 = vload(r2 + 12);
    v4f c30 = vload(r3 + 0), c31 = vload(r3 + 4), c32 = vload(r3 + 8), c33 = vload(r3 + 12);
    v4f c40 = vload(r4 + 0), c41 = vload(r4 + 4), c42 = vload(r4 + 8), c43 = vload(r4 + 12);
    v4f c50 = vload(r5 + 0), c51 = vload(r5 + 4), c52 = vload(r5 + 8), c53 = vload(r5 + 12);
    v4f c60 = vload(r6 + 0), c61 = vload(r6 + 4), c62 = vload(r6 + 8), c63 = vload(r6 + 12);
    v4f c70 = vload(r7 + 0), c71 = vload(r7 + 4), c72 = vload(r7 + 8), c73 = vload(r7 + 12);

    uint32_t t = 0;
    for (; t + 4u <= kb; t += 4u) {
        v4f av0 = vload(a0 + t);
        v4f av1 = vload(a1 + t);
        v4f av2 = vload(a2 + t);
        v4f av3 = vload(a3 + t);
        v4f av4 = vload(a4 + t);
        v4f av5 = vload(a5 + t);
        v4f av6 = vload(a6 + t);
        v4f av7 = vload(a7 + t);
        KSTEP(m0);
        KSTEP(m1);
        KSTEP(m2);
        KSTEP(m3);
    }
    for (; t < kb; t++) {
        v4f b0 = vload(bp);
        v4f b1 = vload(bp + 4);
        v4f b2 = vload(bp + 8);
        v4f b3 = vload(bp + 12);
        v4f s;
        bp += ldb;
        s = spu_splats(a0[t]);
        c00 = spu_madd(s, b0, c00); c01 = spu_madd(s, b1, c01);
        c02 = spu_madd(s, b2, c02); c03 = spu_madd(s, b3, c03);
        s = spu_splats(a1[t]);
        c10 = spu_madd(s, b0, c10); c11 = spu_madd(s, b1, c11);
        c12 = spu_madd(s, b2, c12); c13 = spu_madd(s, b3, c13);
        s = spu_splats(a2[t]);
        c20 = spu_madd(s, b0, c20); c21 = spu_madd(s, b1, c21);
        c22 = spu_madd(s, b2, c22); c23 = spu_madd(s, b3, c23);
        s = spu_splats(a3[t]);
        c30 = spu_madd(s, b0, c30); c31 = spu_madd(s, b1, c31);
        c32 = spu_madd(s, b2, c32); c33 = spu_madd(s, b3, c33);
        s = spu_splats(a4[t]);
        c40 = spu_madd(s, b0, c40); c41 = spu_madd(s, b1, c41);
        c42 = spu_madd(s, b2, c42); c43 = spu_madd(s, b3, c43);
        s = spu_splats(a5[t]);
        c50 = spu_madd(s, b0, c50); c51 = spu_madd(s, b1, c51);
        c52 = spu_madd(s, b2, c52); c53 = spu_madd(s, b3, c53);
        s = spu_splats(a6[t]);
        c60 = spu_madd(s, b0, c60); c61 = spu_madd(s, b1, c61);
        c62 = spu_madd(s, b2, c62); c63 = spu_madd(s, b3, c63);
        s = spu_splats(a7[t]);
        c70 = spu_madd(s, b0, c70); c71 = spu_madd(s, b1, c71);
        c72 = spu_madd(s, b2, c72); c73 = spu_madd(s, b3, c73);
    }

    vstore(r0 + 0, c00); vstore(r0 + 4, c01); vstore(r0 + 8, c02); vstore(r0 + 12, c03);
    vstore(r1 + 0, c10); vstore(r1 + 4, c11); vstore(r1 + 8, c12); vstore(r1 + 12, c13);
    vstore(r2 + 0, c20); vstore(r2 + 4, c21); vstore(r2 + 8, c22); vstore(r2 + 12, c23);
    vstore(r3 + 0, c30); vstore(r3 + 4, c31); vstore(r3 + 8, c32); vstore(r3 + 12, c33);
    vstore(r4 + 0, c40); vstore(r4 + 4, c41); vstore(r4 + 8, c42); vstore(r4 + 12, c43);
    vstore(r5 + 0, c50); vstore(r5 + 4, c51); vstore(r5 + 8, c52); vstore(r5 + 12, c53);
    vstore(r6 + 0, c60); vstore(r6 + 4, c61); vstore(r6 + 8, c62); vstore(r6 + 12, c63);
    vstore(r7 + 0, c70); vstore(r7 + 4, c71); vstore(r7 + 8, c72); vstore(r7 + 12, c73);
}

#undef KSTEP
#undef ROW8

#define ROW8_1(mask, b)                                                                    \
    do {                                                                                   \
        v4f s;                                                                             \
        s = spu_shuffle(av0, av0, mask); c0 = spu_madd(s, b, c0);                         \
        s = spu_shuffle(av1, av1, mask); c1 = spu_madd(s, b, c1);                         \
        s = spu_shuffle(av2, av2, mask); c2 = spu_madd(s, b, c2);                         \
        s = spu_shuffle(av3, av3, mask); c3 = spu_madd(s, b, c3);                         \
        s = spu_shuffle(av4, av4, mask); c4 = spu_madd(s, b, c4);                         \
        s = spu_shuffle(av5, av5, mask); c5 = spu_madd(s, b, c5);                         \
        s = spu_shuffle(av6, av6, mask); c6 = spu_madd(s, b, c6);                         \
        s = spu_shuffle(av7, av7, mask); c7 = spu_madd(s, b, c7);                         \
    } while (0)

__attribute__((noinline))
static void kern8x4(const float *A, const float *B, float *C,
                    uint32_t kb, uint32_t lda, uint32_t ldb, uint32_t ldc)
{
    vector unsigned char m0 = (vector unsigned char){0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3, 0, 1, 2, 3};
    vector unsigned char m1 = (vector unsigned char){4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7, 4, 5, 6, 7};
    vector unsigned char m2 = (vector unsigned char){8, 9, 10, 11, 8, 9, 10, 11, 8, 9, 10, 11, 8, 9, 10, 11};
    vector unsigned char m3 = (vector unsigned char){12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15};

    A = (const float *)__builtin_assume_aligned(A, 16);
    B = (const float *)__builtin_assume_aligned(B, 16);
    C = (float *)__builtin_assume_aligned(C, 16);

    const float *a0 = A;
    const float *a1 = A + lda;
    const float *a2 = A + lda * 2u;
    const float *a3 = A + lda * 3u;
    const float *a4 = A + lda * 4u;
    const float *a5 = A + lda * 5u;
    const float *a6 = A + lda * 6u;
    const float *a7 = A + lda * 7u;
    const float *bp = B;

    v4f c0 = vload(C + ldc * 0u);
    v4f c1 = vload(C + ldc * 1u);
    v4f c2 = vload(C + ldc * 2u);
    v4f c3 = vload(C + ldc * 3u);
    v4f c4 = vload(C + ldc * 4u);
    v4f c5 = vload(C + ldc * 5u);
    v4f c6 = vload(C + ldc * 6u);
    v4f c7 = vload(C + ldc * 7u);

    uint32_t t = 0;
    for (; t + 4u <= kb; t += 4u) {
        v4f av0 = vload(a0 + t);
        v4f av1 = vload(a1 + t);
        v4f av2 = vload(a2 + t);
        v4f av3 = vload(a3 + t);
        v4f av4 = vload(a4 + t);
        v4f av5 = vload(a5 + t);
        v4f av6 = vload(a6 + t);
        v4f av7 = vload(a7 + t);
        v4f b;
        b = vload(bp); bp += ldb; ROW8_1(m0, b);
        b = vload(bp); bp += ldb; ROW8_1(m1, b);
        b = vload(bp); bp += ldb; ROW8_1(m2, b);
        b = vload(bp); bp += ldb; ROW8_1(m3, b);
    }
    for (; t < kb; t++) {
        v4f b = vload(bp);
        bp += ldb;
        c0 = spu_madd(spu_splats(a0[t]), b, c0);
        c1 = spu_madd(spu_splats(a1[t]), b, c1);
        c2 = spu_madd(spu_splats(a2[t]), b, c2);
        c3 = spu_madd(spu_splats(a3[t]), b, c3);
        c4 = spu_madd(spu_splats(a4[t]), b, c4);
        c5 = spu_madd(spu_splats(a5[t]), b, c5);
        c6 = spu_madd(spu_splats(a6[t]), b, c6);
        c7 = spu_madd(spu_splats(a7[t]), b, c7);
    }

    vstore(C + ldc * 0u, c0);
    vstore(C + ldc * 1u, c1);
    vstore(C + ldc * 2u, c2);
    vstore(C + ldc * 3u, c3);
    vstore(C + ldc * 4u, c4);
    vstore(C + ldc * 5u, c5);
    vstore(C + ldc * 6u, c6);
    vstore(C + ldc * 7u, c7);
}

#undef ROW8_1

/* Leftover rows (fewer than 8). Columns are a multiple of 4. */
__attribute__((noinline))
static void gemm_edge(const float *A, const float *B, float *C,
                      uint32_t bm, uint32_t bn, uint32_t kb,
                      uint32_t lda, uint32_t ldb, uint32_t ldc)
{
    uint32_t i, j, t;
    for (i = 0; i < bm; i++) {
        const float *ar = A + i * lda;
        float *cr = C + i * ldc;
        j = 0;
        for (; j + 32u <= bn; j += 32u) {
            v4f u0 = vload(cr + j + 0);
            v4f u1 = vload(cr + j + 4);
            v4f u2 = vload(cr + j + 8);
            v4f u3 = vload(cr + j + 12);
            v4f u4 = vload(cr + j + 16);
            v4f u5 = vload(cr + j + 20);
            v4f u6 = vload(cr + j + 24);
            v4f u7 = vload(cr + j + 28);
            const float *bp = B + j;
            for (t = 0; t < kb; t++) {
                v4f s = spu_splats(ar[t]);
                v4f b0 = vload(bp + 0);
                v4f b1 = vload(bp + 4);
                v4f b2 = vload(bp + 8);
                v4f b3 = vload(bp + 12);
                v4f b4 = vload(bp + 16);
                v4f b5 = vload(bp + 20);
                v4f b6 = vload(bp + 24);
                v4f b7 = vload(bp + 28);
                bp += ldb;
                u0 = spu_madd(s, b0, u0);
                u1 = spu_madd(s, b1, u1);
                u2 = spu_madd(s, b2, u2);
                u3 = spu_madd(s, b3, u3);
                u4 = spu_madd(s, b4, u4);
                u5 = spu_madd(s, b5, u5);
                u6 = spu_madd(s, b6, u6);
                u7 = spu_madd(s, b7, u7);
            }
            vstore(cr + j + 0, u0);
            vstore(cr + j + 4, u1);
            vstore(cr + j + 8, u2);
            vstore(cr + j + 12, u3);
            vstore(cr + j + 16, u4);
            vstore(cr + j + 20, u5);
            vstore(cr + j + 24, u6);
            vstore(cr + j + 28, u7);
        }
        for (; j + 16u <= bn; j += 16u) {
            v4f u0 = vload(cr + j + 0);
            v4f u1 = vload(cr + j + 4);
            v4f u2 = vload(cr + j + 8);
            v4f u3 = vload(cr + j + 12);
            const float *bp = B + j;
            for (t = 0; t < kb; t++) {
                v4f s = spu_splats(ar[t]);
                v4f b0 = vload(bp + 0);
                v4f b1 = vload(bp + 4);
                v4f b2 = vload(bp + 8);
                v4f b3 = vload(bp + 12);
                bp += ldb;
                u0 = spu_madd(s, b0, u0);
                u1 = spu_madd(s, b1, u1);
                u2 = spu_madd(s, b2, u2);
                u3 = spu_madd(s, b3, u3);
            }
            vstore(cr + j + 0, u0);
            vstore(cr + j + 4, u1);
            vstore(cr + j + 8, u2);
            vstore(cr + j + 12, u3);
        }
        for (; j + 4u <= bn; j += 4u) {
            v4f acc = vload(cr + j);
            const float *bp = B + j;
            for (t = 0; t < kb; t++) {
                acc = spu_madd(spu_splats(ar[t]), vload(bp), acc);
                bp += ldb;
            }
            vstore(cr + j, acc);
        }
    }
}

static void compute_tile(const float *A, const float *B, float *C,
                         uint32_t bm, uint32_t bn, uint32_t bk)
{
    uint32_t i = 0;
    for (; i + 8u <= bm; i += 8u) {
        uint32_t j = 0;
        const float *Ai = A + i * bk;
        float *Ci = C + i * bn;
        for (; j + 16u <= bn; j += 16u)
            kern8x16(Ai, B + j, Ci + j, bk, bk, bn, bn);
        for (; j + 4u <= bn; j += 4u)
            kern8x4(Ai, B + j, Ci + j, bk, bk, bn, bn);
    }
    if (i < bm)
        gemm_edge(A + i * bk, B, C + i * bn, bm - i, bn, bk, bk, bn, bn);
}

static void issue_ab(uint32_t slot, uint64_t eaA, uint64_t eaB,
                     uint32_t bm, uint32_t bn, uint32_t bk,
                     uint64_t strideA, uint64_t strideB)
{
    unsigned int tag = slot;
    issue_strided(0, Abuf[slot], Alist[slot], BM, eaA, bk * 4u, strideA, bm, tag);
    issue_strided(0, Bbuf[slot], Blist[slot], BK, eaB, bn * 4u, strideB, bk, tag);
}

int cb_kernel(const cb_ctrl_t *c)
{
    uint64_t rb, rows;
    uint64_t m, n, k;
    uint64_t eaA, eaB, eaC;
    uint64_t strideA, strideB, strideC;
    uint64_t r;

    m = c->m;
    n = c->n;
    k = c->k;
    eaA = c->ea_in[0];
    eaB = c->ea_in[1];
    eaC = c->ea_out[0];

    if (c->spe_count == 0 || c->spe_index >= c->spe_count)
        return 0;

    cb_slice(m, c->spe_index, c->spe_count, &rb, &rows);
    if (rows == 0 || n == 0)
        return 0;

    strideA = k * 4ull;
    strideB = n * 4ull;
    strideC = n * 4ull;

    if (k == 0) {
        uint64_t left = rows * n * 4ull;
        uint64_t ea = eaC + rb * n * 4ull;
        zero_floats(Cbuf, (uint32_t)(sizeof(Cbuf) / sizeof(Cbuf[0])));
        while (left) {
            uint32_t chunk = left > 16384ull ? 16384u : (uint32_t)left;
            __asm__ __volatile__("" ::: "memory");
            mfc_put(Cbuf, ea, chunk, 2, 0, 0);
            dma_wait(2);
            ea += chunk;
            left -= chunk;
        }
        return 0;
    }

    for (r = 0; r < rows; r += BM) {
        uint32_t bm = (uint32_t)(rows - r);
        uint64_t c0;
        if (bm > BM)
            bm = BM;
        for (c0 = 0; c0 < n; c0 += BN) {
            uint32_t bn = (uint32_t)(n - c0);
            uint32_t bks[2];
            uint32_t slot, nblk, blk;
            uint32_t bk0;
            uint64_t eaA0, eaB0, eaC0;

            if (bn > BN)
                bn = BN;

            eaA0 = eaA + ((rb + r) * k) * 4ull;
            eaB0 = eaB + c0 * 4ull;
            eaC0 = eaC + ((rb + r) * n + c0) * 4ull;

            zero_floats(Cbuf, bm * bn);

            bk0 = (uint32_t)k;
            if (bk0 > BK)
                bk0 = BK;
            bks[0] = bk0;
            issue_ab(0, eaA0, eaB0, bm, bn, bk0, strideA, strideB);
            slot = 0;
            nblk = (uint32_t)((k + BK - 1ull) / BK);

            for (blk = 0; blk < nblk; blk++) {
                uint32_t cur = slot;
                if (blk + 1u < nblk) {
                    uint32_t kk2 = (blk + 1u) * BK;
                    uint32_t bk2 = (uint32_t)(k - kk2);
                    uint32_t nxt = cur ^ 1u;
                    if (bk2 > BK)
                        bk2 = BK;
                    bks[nxt] = bk2;
                    issue_ab(nxt,
                             eaA0 + (uint64_t)kk2 * 4ull,
                             eaB0 + (uint64_t)kk2 * strideB,
                             bm, bn, bk2, strideA, strideB);
                }
                dma_wait(cur);
                compute_tile(Abuf[cur], Bbuf[cur], Cbuf, bm, bn, bks[cur]);
                slot = cur ^ 1u;
            }

            issue_strided(1, Cbuf, Alist[0], BM, eaC0, bn * 4u, strideC, bm, 2);
            dma_wait(2);
        }
    }
    return 0;
}
