#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

typedef __vector double v2d;
typedef __vector unsigned char v16u8;

#define BM 48u
#define BN 64u
#define BK 64u

#define TAG_AB0 0u
#define TAG_AB1 1u
#define TAG_C0  2u
#define TAG_C1  3u

static const v16u8 PAT_D0 = {
    0, 1, 2, 3, 4, 5, 6, 7,
    0, 1, 2, 3, 4, 5, 6, 7
};

static const v16u8 PAT_D1 = {
    8, 9, 10, 11, 12, 13, 14, 15,
    8, 9, 10, 11, 12, 13, 14, 15
};

/* Static Local Store buffers: 48 + 64 + 48 + 2.5 = 162.5 KiB */
static v2d A_buf[2][BM * (BK / 2u)] __attribute__((aligned(128)));
static v2d B_buf[2][BK * (BN / 2u)] __attribute__((aligned(128)));
static v2d C_buf[2][BM * (BN / 2u)] __attribute__((aligned(128)));

static uint64_t list_a[2][BM] __attribute__((aligned(128)));
static uint64_t list_b[2][BK] __attribute__((aligned(128)));
static uint64_t list_c[2][BM] __attribute__((aligned(128)));

static inline void dma_wait(uint32_t tag) {
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
}

static inline void dma_rect(int is_put, void *ls_buf, uint64_t ea_start,
                            uint32_t rows, uint32_t row_bytes,
                            uint64_t ea_stride_bytes,
                            uint64_t *list_buf, uint32_t tag) {
    if (rows == 0u || row_bytes == 0u) return;

    if (rows == 1u || (uint64_t)row_bytes == ea_stride_bytes) {
        uint32_t total = rows * row_bytes;
        unsigned char *p = (unsigned char *)ls_buf;
        uint64_t ea = ea_start;
        while (total > 0u) {
            uint32_t chunk = total > 16384u ? 16384u : total;
            if (is_put) mfc_put(p, ea, chunk, tag, 0, 0);
            else        mfc_get(p, ea, chunk, tag, 0, 0);
            p += chunk;
            ea += (uint64_t)chunk;
            total -= chunk;
        }
        return;
    }

    uint32_t r = 0u;
    unsigned char *ls = (unsigned char *)ls_buf;
    uint64_t ea = ea_start;
    while (r < rows) {
        uint64_t ea_hi_base = ea & ~0xFFFFFFFFULL;
        uint32_t start_r = r;
        uint32_t count = 0u;
        while (r < rows) {
            uint64_t ea_end = ea + (uint64_t)(row_bytes - 1u);
            if ((ea & ~0xFFFFFFFFULL) != ea_hi_base ||
                (ea_end & ~0xFFFFFFFFULL) != ea_hi_base) {
                break;
            }
            list_buf[r] = ((uint64_t)row_bytes << 32) | (uint32_t)(ea & 0xFFFFFFFFULL);
            ea += ea_stride_bytes;
            r++;
            count++;
        }
        if (count > 0u) {
            if (is_put) {
                mfc_putl(ls, ea_hi_base, (void *)&list_buf[start_r], count * 8u, tag, 0, 0);
            } else {
                mfc_getl(ls, ea_hi_base, (void *)&list_buf[start_r], count * 8u, tag, 0, 0);
            }
            ls += count * row_bytes;
        } else {
            uint64_t next_4g = (ea & ~0xFFFFFFFFULL) + 0x100000000ULL;
            uint32_t part1 = (uint32_t)(next_4g - ea);
            uint32_t part2 = row_bytes - part1;
            if (is_put) {
                mfc_put(ls, ea, part1, tag, 0, 0);
                mfc_put(ls + part1, next_4g, part2, tag, 0, 0);
            } else {
                mfc_get(ls, ea, part1, tag, 0, 0);
                mfc_get(ls + part1, next_4g, part2, tag, 0, 0);
            }
            ls += row_bytes;
            ea += ea_stride_bytes;
            r++;
        }
    }
}

/* Rank-1 update helpers with B-load software pipelining */
#define RANK1_4x16(PB, S0, S1, S2, S3) do { \
    v2d _b0 = (PB)[0]; \
    v2d _b1 = (PB)[1]; \
    c00 = spu_madd((S0), _b0, c00); c10 = spu_madd((S1), _b0, c10); \
    c20 = spu_madd((S2), _b0, c20); c30 = spu_madd((S3), _b0, c30); \
    v2d _b2 = (PB)[2]; \
    c01 = spu_madd((S0), _b1, c01); c11 = spu_madd((S1), _b1, c11); \
    c21 = spu_madd((S2), _b1, c21); c31 = spu_madd((S3), _b1, c31); \
    v2d _b3 = (PB)[3]; \
    c02 = spu_madd((S0), _b2, c02); c12 = spu_madd((S1), _b2, c12); \
    c22 = spu_madd((S2), _b2, c22); c32 = spu_madd((S3), _b2, c32); \
    v2d _b4 = (PB)[4]; \
    c03 = spu_madd((S0), _b3, c03); c13 = spu_madd((S1), _b3, c13); \
    c23 = spu_madd((S2), _b3, c23); c33 = spu_madd((S3), _b3, c33); \
    v2d _b5 = (PB)[5]; \
    c04 = spu_madd((S0), _b4, c04); c14 = spu_madd((S1), _b4, c14); \
    c24 = spu_madd((S2), _b4, c24); c34 = spu_madd((S3), _b4, c34); \
    v2d _b6 = (PB)[6]; \
    c05 = spu_madd((S0), _b5, c05); c15 = spu_madd((S1), _b5, c15); \
    c25 = spu_madd((S2), _b5, c25); c35 = spu_madd((S3), _b5, c35); \
    v2d _b7 = (PB)[7]; \
    c06 = spu_madd((S0), _b6, c06); c16 = spu_madd((S1), _b6, c16); \
    c26 = spu_madd((S2), _b6, c26); c36 = spu_madd((S3), _b6, c36); \
    c07 = spu_madd((S0), _b7, c07); c17 = spu_madd((S1), _b7, c17); \
    c27 = spu_madd((S2), _b7, c27); c37 = spu_madd((S3), _b7, c37); \
} while (0)

#define RANK1_2x16(PB, S0, S1) do { \
    v2d _b0 = (PB)[0]; v2d _b1 = (PB)[1]; \
    c00 = spu_madd((S0), _b0, c00); c10 = spu_madd((S1), _b0, c10); \
    v2d _b2 = (PB)[2]; \
    c01 = spu_madd((S0), _b1, c01); c11 = spu_madd((S1), _b1, c11); \
    v2d _b3 = (PB)[3]; \
    c02 = spu_madd((S0), _b2, c02); c12 = spu_madd((S1), _b2, c12); \
    v2d _b4 = (PB)[4]; \
    c03 = spu_madd((S0), _b3, c03); c13 = spu_madd((S1), _b3, c13); \
    v2d _b5 = (PB)[5]; \
    c04 = spu_madd((S0), _b4, c04); c14 = spu_madd((S1), _b4, c14); \
    v2d _b6 = (PB)[6]; \
    c05 = spu_madd((S0), _b5, c05); c15 = spu_madd((S1), _b5, c15); \
    v2d _b7 = (PB)[7]; \
    c06 = spu_madd((S0), _b6, c06); c16 = spu_madd((S1), _b6, c16); \
    c07 = spu_madd((S0), _b7, c07); c17 = spu_madd((S1), _b7, c17); \
} while (0)

#define RANK1_1x16(PB, S0) do { \
    v2d _b0 = (PB)[0]; v2d _b1 = (PB)[1]; \
    c00 = spu_madd((S0), _b0, c00); \
    v2d _b2 = (PB)[2]; \
    c01 = spu_madd((S0), _b1, c01); \
    v2d _b3 = (PB)[3]; \
    c02 = spu_madd((S0), _b2, c02); \
    v2d _b4 = (PB)[4]; \
    c03 = spu_madd((S0), _b3, c03); \
    v2d _b5 = (PB)[5]; \
    c04 = spu_madd((S0), _b4, c04); \
    v2d _b6 = (PB)[6]; \
    c05 = spu_madd((S0), _b5, c05); \
    v2d _b7 = (PB)[7]; \
    c06 = spu_madd((S0), _b6, c06); \
    c07 = spu_madd((S0), _b7, c07); \
} while (0)

static __attribute__((noinline)) void ukernel_4x16_64x64(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, int first_k) {
    v2d c00, c01, c02, c03, c04, c05, c06, c07;
    v2d c10, c11, c12, c13, c14, c15, c16, c17;
    v2d c20, c21, c22, c23, c24, c25, c26, c27;
    v2d c30, c31, c32, c33, c34, c35, c36, c37;

    if (first_k) {
        v2d z = spu_splats(0.0);
        c00 = z; c01 = z; c02 = z; c03 = z; c04 = z; c05 = z; c06 = z; c07 = z;
        c10 = z; c11 = z; c12 = z; c13 = z; c14 = z; c15 = z; c16 = z; c17 = z;
        c20 = z; c21 = z; c22 = z; c23 = z; c24 = z; c25 = z; c26 = z; c27 = z;
        c30 = z; c31 = z; c32 = z; c33 = z; c34 = z; c35 = z; c36 = z; c37 = z;
    } else {
        c00 = pc[0];  c01 = pc[1];  c02 = pc[2];  c03 = pc[3];
        c04 = pc[4];  c05 = pc[5];  c06 = pc[6];  c07 = pc[7];
        c10 = pc[32]; c11 = pc[33]; c12 = pc[34]; c13 = pc[35];
        c14 = pc[36]; c15 = pc[37]; c16 = pc[38]; c17 = pc[39];
        c20 = pc[64]; c21 = pc[65]; c22 = pc[66]; c23 = pc[67];
        c24 = pc[68]; c25 = pc[69]; c26 = pc[70]; c27 = pc[71];
        c30 = pc[96]; c31 = pc[97]; c32 = pc[98]; c33 = pc[99];
        c34 = pc[100]; c35 = pc[101]; c36 = pc[102]; c37 = pc[103];
    }

    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;

    for (int t = 0; t < 16; t++) {
        v2d a0 = pa[0];
        v2d a1 = pa[32];
        v2d a2 = pa[64];
        v2d a3 = pa[96];

        v2d s0 = spu_shuffle(a0, a0, p0);
        v2d s1 = spu_shuffle(a1, a1, p0);
        v2d s2 = spu_shuffle(a2, a2, p0);
        v2d s3 = spu_shuffle(a3, a3, p0);
        RANK1_4x16(pb, s0, s1, s2, s3);

        s0 = spu_shuffle(a0, a0, p1);
        s1 = spu_shuffle(a1, a1, p1);
        s2 = spu_shuffle(a2, a2, p1);
        s3 = spu_shuffle(a3, a3, p1);
        RANK1_4x16(pb + 32, s0, s1, s2, s3);

        a0 = pa[1];
        a1 = pa[33];
        a2 = pa[65];
        a3 = pa[97];

        s0 = spu_shuffle(a0, a0, p0);
        s1 = spu_shuffle(a1, a1, p0);
        s2 = spu_shuffle(a2, a2, p0);
        s3 = spu_shuffle(a3, a3, p0);
        RANK1_4x16(pb + 64, s0, s1, s2, s3);

        s0 = spu_shuffle(a0, a0, p1);
        s1 = spu_shuffle(a1, a1, p1);
        s2 = spu_shuffle(a2, a2, p1);
        s3 = spu_shuffle(a3, a3, p1);
        RANK1_4x16(pb + 96, s0, s1, s2, s3);

        pa += 2;
        pb += 128;
    }

    pc[0]  = c00; pc[1]  = c01; pc[2]  = c02; pc[3]  = c03;
    pc[4]  = c04; pc[5]  = c05; pc[6]  = c06; pc[7]  = c07;
    pc[32] = c10; pc[33] = c11; pc[34] = c12; pc[35] = c13;
    pc[36] = c14; pc[37] = c15; pc[38] = c16; pc[39] = c17;
    pc[64] = c20; pc[65] = c21; pc[66] = c22; pc[67] = c23;
    pc[68] = c24; pc[69] = c25; pc[70] = c26; pc[71] = c27;
    pc[96] = c30; pc[97] = c31; pc[98] = c32; pc[99] = c33;
    pc[100] = c34; pc[101] = c35; pc[102] = c36; pc[103] = c37;
}

static __attribute__((noinline)) void ukernel_2x16_64x64(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, int first_k) {
    v2d c00, c01, c02, c03, c04, c05, c06, c07;
    v2d c10, c11, c12, c13, c14, c15, c16, c17;

    if (first_k) {
        v2d z = spu_splats(0.0);
        c00 = z; c01 = z; c02 = z; c03 = z; c04 = z; c05 = z; c06 = z; c07 = z;
        c10 = z; c11 = z; c12 = z; c13 = z; c14 = z; c15 = z; c16 = z; c17 = z;
    } else {
        c00 = pc[0];  c01 = pc[1];  c02 = pc[2];  c03 = pc[3];
        c04 = pc[4];  c05 = pc[5];  c06 = pc[6];  c07 = pc[7];
        c10 = pc[32]; c11 = pc[33]; c12 = pc[34]; c13 = pc[35];
        c14 = pc[36]; c15 = pc[37]; c16 = pc[38]; c17 = pc[39];
    }

    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;

    for (int t = 0; t < 16; t++) {
        v2d a0 = pa[0];
        v2d a1 = pa[32];

        v2d s0 = spu_shuffle(a0, a0, p0);
        v2d s1 = spu_shuffle(a1, a1, p0);
        RANK1_2x16(pb, s0, s1);

        s0 = spu_shuffle(a0, a0, p1);
        s1 = spu_shuffle(a1, a1, p1);
        RANK1_2x16(pb + 32, s0, s1);

        a0 = pa[1];
        a1 = pa[33];

        s0 = spu_shuffle(a0, a0, p0);
        s1 = spu_shuffle(a1, a1, p0);
        RANK1_2x16(pb + 64, s0, s1);

        s0 = spu_shuffle(a0, a0, p1);
        s1 = spu_shuffle(a1, a1, p1);
        RANK1_2x16(pb + 96, s0, s1);

        pa += 2;
        pb += 128;
    }

    pc[0]  = c00; pc[1]  = c01; pc[2]  = c02; pc[3]  = c03;
    pc[4]  = c04; pc[5]  = c05; pc[6]  = c06; pc[7]  = c07;
    pc[32] = c10; pc[33] = c11; pc[34] = c12; pc[35] = c13;
    pc[36] = c14; pc[37] = c15; pc[38] = c16; pc[39] = c17;
}

static __attribute__((noinline)) void ukernel_1x16_64x64(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, int first_k) {
    v2d c00, c01, c02, c03, c04, c05, c06, c07;

    if (first_k) {
        v2d z = spu_splats(0.0);
        c00 = z; c01 = z; c02 = z; c03 = z; c04 = z; c05 = z; c06 = z; c07 = z;
    } else {
        c00 = pc[0]; c01 = pc[1]; c02 = pc[2]; c03 = pc[3];
        c04 = pc[4]; c05 = pc[5]; c06 = pc[6]; c07 = pc[7];
    }

    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;

    for (int t = 0; t < 16; t++) {
        v2d a0 = pa[0];
        v2d s0 = spu_shuffle(a0, a0, p0);
        RANK1_1x16(pb, s0);

        s0 = spu_shuffle(a0, a0, p1);
        RANK1_1x16(pb + 32, s0);

        a0 = pa[1];
        s0 = spu_shuffle(a0, a0, p0);
        RANK1_1x16(pb + 64, s0);

        s0 = spu_shuffle(a0, a0, p1);
        RANK1_1x16(pb + 96, s0);

        pa += 2;
        pb += 128;
    }

    pc[0] = c00; pc[1] = c01; pc[2] = c02; pc[3] = c03;
    pc[4] = c04; pc[5] = c05; pc[6] = c06; pc[7] = c07;
}

static __attribute__((noinline)) void ukernel_4x16_gen(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, uint32_t bk, uint32_t astride, uint32_t bstride,
    int first_k) {
    const v2d * restrict pa0 = pa;
    const v2d * restrict pa1 = pa + astride;
    const v2d * restrict pa2 = pa + 2u * astride;
    const v2d * restrict pa3 = pa + 3u * astride;

    v2d * restrict pc0 = pc;
    v2d * restrict pc1 = pc + bstride;
    v2d * restrict pc2 = pc + 2u * bstride;
    v2d * restrict pc3 = pc + 3u * bstride;

    v2d c00, c01, c02, c03, c04, c05, c06, c07;
    v2d c10, c11, c12, c13, c14, c15, c16, c17;
    v2d c20, c21, c22, c23, c24, c25, c26, c27;
    v2d c30, c31, c32, c33, c34, c35, c36, c37;

    if (first_k) {
        v2d z = spu_splats(0.0);
        c00 = z; c01 = z; c02 = z; c03 = z; c04 = z; c05 = z; c06 = z; c07 = z;
        c10 = z; c11 = z; c12 = z; c13 = z; c14 = z; c15 = z; c16 = z; c17 = z;
        c20 = z; c21 = z; c22 = z; c23 = z; c24 = z; c25 = z; c26 = z; c27 = z;
        c30 = z; c31 = z; c32 = z; c33 = z; c34 = z; c35 = z; c36 = z; c37 = z;
    } else {
        c00 = pc0[0]; c01 = pc0[1]; c02 = pc0[2]; c03 = pc0[3];
        c04 = pc0[4]; c05 = pc0[5]; c06 = pc0[6]; c07 = pc0[7];
        c10 = pc1[0]; c11 = pc1[1]; c12 = pc1[2]; c13 = pc1[3];
        c14 = pc1[4]; c15 = pc1[5]; c16 = pc1[6]; c17 = pc1[7];
        c20 = pc2[0]; c21 = pc2[1]; c22 = pc2[2]; c23 = pc2[3];
        c24 = pc2[4]; c25 = pc2[5]; c26 = pc2[6]; c27 = pc2[7];
        c30 = pc3[0]; c31 = pc3[1]; c32 = pc3[2]; c33 = pc3[3];
        c34 = pc3[4]; c35 = pc3[5]; c36 = pc3[6]; c37 = pc3[7];
    }

    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;
    uint32_t pairs = bk >> 1;

    for (uint32_t t = 0u; t < pairs; t++) {
        v2d a0 = *pa0++;
        v2d a1 = *pa1++;
        v2d a2 = *pa2++;
        v2d a3 = *pa3++;

        v2d s0 = spu_shuffle(a0, a0, p0);
        v2d s1 = spu_shuffle(a1, a1, p0);
        v2d s2 = spu_shuffle(a2, a2, p0);
        v2d s3 = spu_shuffle(a3, a3, p0);
        RANK1_4x16(pb, s0, s1, s2, s3);
        pb += bstride;

        s0 = spu_shuffle(a0, a0, p1);
        s1 = spu_shuffle(a1, a1, p1);
        s2 = spu_shuffle(a2, a2, p1);
        s3 = spu_shuffle(a3, a3, p1);
        RANK1_4x16(pb, s0, s1, s2, s3);
        pb += bstride;
    }

    pc0[0] = c00; pc0[1] = c01; pc0[2] = c02; pc0[3] = c03;
    pc0[4] = c04; pc0[5] = c05; pc0[6] = c06; pc0[7] = c07;
    pc1[0] = c10; pc1[1] = c11; pc1[2] = c12; pc1[3] = c13;
    pc1[4] = c14; pc1[5] = c15; pc1[6] = c16; pc1[7] = c17;
    pc2[0] = c20; pc2[1] = c21; pc2[2] = c22; pc2[3] = c23;
    pc2[4] = c24; pc2[5] = c25; pc2[6] = c26; pc2[7] = c27;
    pc3[0] = c30; pc3[1] = c31; pc3[2] = c32; pc3[3] = c33;
    pc3[4] = c34; pc3[5] = c35; pc3[6] = c36; pc3[7] = c37;
}

static __attribute__((noinline)) void ukernel_4x8_gen(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, uint32_t bk, uint32_t astride, uint32_t bstride,
    int first_k) {
    const v2d * restrict pa0 = pa;
    const v2d * restrict pa1 = pa + astride;
    const v2d * restrict pa2 = pa + 2u * astride;
    const v2d * restrict pa3 = pa + 3u * astride;

    v2d * restrict pc0 = pc;
    v2d * restrict pc1 = pc + bstride;
    v2d * restrict pc2 = pc + 2u * bstride;
    v2d * restrict pc3 = pc + 3u * bstride;

    v2d c00, c01, c02, c03, c10, c11, c12, c13;
    v2d c20, c21, c22, c23, c30, c31, c32, c33;

    if (first_k) {
        v2d z = spu_splats(0.0);
        c00 = z; c01 = z; c02 = z; c03 = z;
        c10 = z; c11 = z; c12 = z; c13 = z;
        c20 = z; c21 = z; c22 = z; c23 = z;
        c30 = z; c31 = z; c32 = z; c33 = z;
    } else {
        c00 = pc0[0]; c01 = pc0[1]; c02 = pc0[2]; c03 = pc0[3];
        c10 = pc1[0]; c11 = pc1[1]; c12 = pc1[2]; c13 = pc1[3];
        c20 = pc2[0]; c21 = pc2[1]; c22 = pc2[2]; c23 = pc2[3];
        c30 = pc3[0]; c31 = pc3[1]; c32 = pc3[2]; c33 = pc3[3];
    }

    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;
    uint32_t pairs = bk >> 1;

    for (uint32_t t = 0u; t < pairs; t++) {
        v2d a0 = *pa0++; v2d a1 = *pa1++; v2d a2 = *pa2++; v2d a3 = *pa3++;

        v2d s0 = spu_shuffle(a0, a0, p0); v2d s1 = spu_shuffle(a1, a1, p0);
        v2d s2 = spu_shuffle(a2, a2, p0); v2d s3 = spu_shuffle(a3, a3, p0);
        v2d b0 = pb[0], b1 = pb[1], b2 = pb[2], b3 = pb[3];
        c00 = spu_madd(s0, b0, c00); c10 = spu_madd(s1, b0, c10);
        c20 = spu_madd(s2, b0, c20); c30 = spu_madd(s3, b0, c30);
        c01 = spu_madd(s0, b1, c01); c11 = spu_madd(s1, b1, c11);
        c21 = spu_madd(s2, b1, c21); c31 = spu_madd(s3, b1, c31);
        c02 = spu_madd(s0, b2, c02); c12 = spu_madd(s1, b2, c12);
        c22 = spu_madd(s2, b2, c22); c32 = spu_madd(s3, b2, c32);
        c03 = spu_madd(s0, b3, c03); c13 = spu_madd(s1, b3, c13);
        c23 = spu_madd(s2, b3, c23); c33 = spu_madd(s3, b3, c33);
        pb += bstride;

        s0 = spu_shuffle(a0, a0, p1); s1 = spu_shuffle(a1, a1, p1);
        s2 = spu_shuffle(a2, a2, p1); s3 = spu_shuffle(a3, a3, p1);
        b0 = pb[0]; b1 = pb[1]; b2 = pb[2]; b3 = pb[3];
        c00 = spu_madd(s0, b0, c00); c10 = spu_madd(s1, b0, c10);
        c20 = spu_madd(s2, b0, c20); c30 = spu_madd(s3, b0, c30);
        c01 = spu_madd(s0, b1, c01); c11 = spu_madd(s1, b1, c11);
        c21 = spu_madd(s2, b1, c21); c31 = spu_madd(s3, b1, c31);
        c02 = spu_madd(s0, b2, c02); c12 = spu_madd(s1, b2, c12);
        c22 = spu_madd(s2, b2, c22); c32 = spu_madd(s3, b2, c32);
        c03 = spu_madd(s0, b3, c03); c13 = spu_madd(s1, b3, c13);
        c23 = spu_madd(s2, b3, c23); c33 = spu_madd(s3, b3, c33);
        pb += bstride;
    }

    pc0[0] = c00; pc0[1] = c01; pc0[2] = c02; pc0[3] = c03;
    pc1[0] = c10; pc1[1] = c11; pc1[2] = c12; pc1[3] = c13;
    pc2[0] = c20; pc2[1] = c21; pc2[2] = c22; pc2[3] = c23;
    pc3[0] = c30; pc3[1] = c31; pc3[2] = c32; pc3[3] = c33;
}

static __attribute__((noinline)) void ukernel_4x4_gen(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, uint32_t bk, uint32_t astride, uint32_t bstride,
    int first_k) {
    const v2d * restrict pa0 = pa;
    const v2d * restrict pa1 = pa + astride;
    const v2d * restrict pa2 = pa + 2u * astride;
    const v2d * restrict pa3 = pa + 3u * astride;

    v2d * restrict pc0 = pc;
    v2d * restrict pc1 = pc + bstride;
    v2d * restrict pc2 = pc + 2u * bstride;
    v2d * restrict pc3 = pc + 3u * bstride;

    v2d c00, c01, c10, c11, c20, c21, c30, c31;

    if (first_k) {
        v2d z = spu_splats(0.0);
        c00 = z; c01 = z; c10 = z; c11 = z;
        c20 = z; c21 = z; c30 = z; c31 = z;
    } else {
        c00 = pc0[0]; c01 = pc0[1]; c10 = pc1[0]; c11 = pc1[1];
        c20 = pc2[0]; c21 = pc2[1]; c30 = pc3[0]; c31 = pc3[1];
    }

    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;
    uint32_t pairs = bk >> 1;

    for (uint32_t t = 0u; t < pairs; t++) {
        v2d a0 = *pa0++; v2d a1 = *pa1++; v2d a2 = *pa2++; v2d a3 = *pa3++;

        v2d s0 = spu_shuffle(a0, a0, p0); v2d s1 = spu_shuffle(a1, a1, p0);
        v2d s2 = spu_shuffle(a2, a2, p0); v2d s3 = spu_shuffle(a3, a3, p0);
        v2d b0 = pb[0], b1 = pb[1];
        c00 = spu_madd(s0, b0, c00); c10 = spu_madd(s1, b0, c10);
        c20 = spu_madd(s2, b0, c20); c30 = spu_madd(s3, b0, c30);
        c01 = spu_madd(s0, b1, c01); c11 = spu_madd(s1, b1, c11);
        c21 = spu_madd(s2, b1, c21); c31 = spu_madd(s3, b1, c31);
        pb += bstride;

        s0 = spu_shuffle(a0, a0, p1); s1 = spu_shuffle(a1, a1, p1);
        s2 = spu_shuffle(a2, a2, p1); s3 = spu_shuffle(a3, a3, p1);
        b0 = pb[0]; b1 = pb[1];
        c00 = spu_madd(s0, b0, c00); c10 = spu_madd(s1, b0, c10);
        c20 = spu_madd(s2, b0, c20); c30 = spu_madd(s3, b0, c30);
        c01 = spu_madd(s0, b1, c01); c11 = spu_madd(s1, b1, c11);
        c21 = spu_madd(s2, b1, c21); c31 = spu_madd(s3, b1, c31);
        pb += bstride;
    }

    pc0[0] = c00; pc0[1] = c01; pc1[0] = c10; pc1[1] = c11;
    pc2[0] = c20; pc2[1] = c21; pc3[0] = c30; pc3[1] = c31;
}

static __attribute__((noinline)) void ukernel_4x2_gen(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, uint32_t bk, uint32_t astride, uint32_t bstride,
    int first_k) {
    const v2d * restrict pa0 = pa;
    const v2d * restrict pa1 = pa + astride;
    const v2d * restrict pa2 = pa + 2u * astride;
    const v2d * restrict pa3 = pa + 3u * astride;

    v2d * restrict pc0 = pc;
    v2d * restrict pc1 = pc + bstride;
    v2d * restrict pc2 = pc + 2u * bstride;
    v2d * restrict pc3 = pc + 3u * bstride;

    v2d c00, c10, c20, c30;
    if (first_k) {
        v2d z = spu_splats(0.0);
        c00 = z; c10 = z; c20 = z; c30 = z;
    } else {
        c00 = pc0[0]; c10 = pc1[0]; c20 = pc2[0]; c30 = pc3[0];
    }

    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;
    uint32_t pairs = bk >> 1;

    for (uint32_t t = 0u; t < pairs; t++) {
        v2d a0 = *pa0++; v2d a1 = *pa1++; v2d a2 = *pa2++; v2d a3 = *pa3++;

        v2d b0 = pb[0];
        c00 = spu_madd(spu_shuffle(a0, a0, p0), b0, c00);
        c10 = spu_madd(spu_shuffle(a1, a1, p0), b0, c10);
        c20 = spu_madd(spu_shuffle(a2, a2, p0), b0, c20);
        c30 = spu_madd(spu_shuffle(a3, a3, p0), b0, c30);
        pb += bstride;

        b0 = pb[0];
        c00 = spu_madd(spu_shuffle(a0, a0, p1), b0, c00);
        c10 = spu_madd(spu_shuffle(a1, a1, p1), b0, c10);
        c20 = spu_madd(spu_shuffle(a2, a2, p1), b0, c20);
        c30 = spu_madd(spu_shuffle(a3, a3, p1), b0, c30);
        pb += bstride;
    }

    pc0[0] = c00; pc1[0] = c10; pc2[0] = c20; pc3[0] = c30;
}

static __attribute__((noinline)) void ukernel_1x16_gen(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, uint32_t bk, uint32_t bstride, int first_k) {
    v2d c00, c01, c02, c03, c04, c05, c06, c07;
    if (first_k) {
        v2d z = spu_splats(0.0);
        c00 = z; c01 = z; c02 = z; c03 = z; c04 = z; c05 = z; c06 = z; c07 = z;
    } else {
        c00 = pc[0]; c01 = pc[1]; c02 = pc[2]; c03 = pc[3];
        c04 = pc[4]; c05 = pc[5]; c06 = pc[6]; c07 = pc[7];
    }

    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;
    uint32_t pairs = bk >> 1;

    for (uint32_t t = 0u; t < pairs; t++) {
        v2d a0 = *pa++;
        v2d s0 = spu_shuffle(a0, a0, p0);
        RANK1_1x16(pb, s0);
        pb += bstride;

        s0 = spu_shuffle(a0, a0, p1);
        RANK1_1x16(pb, s0);
        pb += bstride;
    }

    pc[0] = c00; pc[1] = c01; pc[2] = c02; pc[3] = c03;
    pc[4] = c04; pc[5] = c05; pc[6] = c06; pc[7] = c07;
}

static __attribute__((noinline)) void ukernel_1x2_gen(
    const v2d * restrict pa, const v2d * restrict pb,
    v2d * restrict pc, uint32_t bk, uint32_t bstride, int first_k) {
    v2d c00 = first_k ? spu_splats(0.0) : pc[0];
    const v16u8 p0 = PAT_D0;
    const v16u8 p1 = PAT_D1;
    uint32_t pairs = bk >> 1;

    for (uint32_t t = 0u; t < pairs; t++) {
        v2d a0 = *pa++;
        c00 = spu_madd(spu_shuffle(a0, a0, p0), pb[0], c00);
        pb += bstride;
        c00 = spu_madd(spu_shuffle(a0, a0, p1), pb[0], c00);
        pb += bstride;
    }
    pc[0] = c00;
}

static void gemm_tile(const v2d * restrict A, const v2d * restrict B,
                      v2d * restrict C,
                      uint32_t bm, uint32_t bn, uint32_t bk, int first_k) {
    if (bn == BN && bk == BK) {
        uint32_t i = 0u;
        for (; i + 4u <= bm; i += 4u) {
            const v2d *pa = A + i * 32u;
            v2d *pc = C + i * 32u;
            ukernel_4x16_64x64(pa, B + 0u,  pc + 0u,  first_k);
            ukernel_4x16_64x64(pa, B + 8u,  pc + 8u,  first_k);
            ukernel_4x16_64x64(pa, B + 16u, pc + 16u, first_k);
            ukernel_4x16_64x64(pa, B + 24u, pc + 24u, first_k);
        }
        if (i + 2u <= bm) {
            const v2d *pa = A + i * 32u;
            v2d *pc = C + i * 32u;
            ukernel_2x16_64x64(pa, B + 0u,  pc + 0u,  first_k);
            ukernel_2x16_64x64(pa, B + 8u,  pc + 8u,  first_k);
            ukernel_2x16_64x64(pa, B + 16u, pc + 16u, first_k);
            ukernel_2x16_64x64(pa, B + 24u, pc + 24u, first_k);
            i += 2u;
        }
        if (i < bm) {
            const v2d *pa = A + i * 32u;
            v2d *pc = C + i * 32u;
            ukernel_1x16_64x64(pa, B + 0u,  pc + 0u,  first_k);
            ukernel_1x16_64x64(pa, B + 8u,  pc + 8u,  first_k);
            ukernel_1x16_64x64(pa, B + 16u, pc + 16u, first_k);
            ukernel_1x16_64x64(pa, B + 24u, pc + 24u, first_k);
        }
        return;
    }

    uint32_t astride = bk >> 1;
    uint32_t bstride = bn >> 1;
    uint32_t i = 0u;
    for (; i + 4u <= bm; i += 4u) {
        const v2d *pa = A + i * astride;
        v2d *pc_row = C + i * bstride;
        uint32_t jv = 0u;
        for (; jv + 8u <= bstride; jv += 8u) {
            ukernel_4x16_gen(pa, B + jv, pc_row + jv, bk, astride, bstride, first_k);
        }
        if (jv + 4u <= bstride) {
            ukernel_4x8_gen(pa, B + jv, pc_row + jv, bk, astride, bstride, first_k);
            jv += 4u;
        }
        if (jv + 2u <= bstride) {
            ukernel_4x4_gen(pa, B + jv, pc_row + jv, bk, astride, bstride, first_k);
            jv += 2u;
        }
        if (jv < bstride) {
            ukernel_4x2_gen(pa, B + jv, pc_row + jv, bk, astride, bstride, first_k);
        }
    }
    for (; i < bm; i++) {
        const v2d *pa = A + i * astride;
        v2d *pc_row = C + i * bstride;
        uint32_t jv = 0u;
        for (; jv + 8u <= bstride; jv += 8u) {
            ukernel_1x16_gen(pa, B + jv, pc_row + jv, bk, bstride, first_k);
        }
        for (; jv < bstride; jv++) {
            ukernel_1x2_gen(pa, B + jv, pc_row + jv, bk, bstride, first_k);
        }
    }
}

/* Fallback helpers for unaligned or odd dimensions (reuses A_buf[0] as staging) */
static void span_get(void *dst, uint64_t ea, uint32_t bytes) {
    unsigned char *stage = (unsigned char *)A_buf[0];
    unsigned char *out = (unsigned char *)dst;
    while (bytes > 0u) {
        uint32_t chunk = bytes > 16368u ? 16368u : bytes;
        uint64_t base = ea & ~15ULL;
        uint32_t skip = (uint32_t)(ea - base);
        uint32_t need = (chunk + skip + 15u) & ~15u;
        mfc_get(stage, base, need, TAG_AB0, 0, 0);
        dma_wait(TAG_AB0);
        memcpy(out, stage + skip, chunk);
        out += chunk;
        ea += (uint64_t)chunk;
        bytes -= chunk;
    }
}

static void span_put(const void *src, uint64_t ea, uint32_t bytes) {
    unsigned char *stage = (unsigned char *)A_buf[0];
    const unsigned char *in = (const unsigned char *)src;
    while (bytes > 0u) {
        uint32_t chunk = bytes > 16368u ? 16368u : bytes;
        uint64_t base = ea & ~15ULL;
        uint32_t skip = (uint32_t)(ea - base);
        uint32_t need = (chunk + skip + 15u) & ~15u;
        if (skip != 0u || (chunk & 15u) != 0u) {
            mfc_get(stage, base, need, TAG_AB0, 0, 0);
            dma_wait(TAG_AB0);
        }
        memcpy(stage + skip, in, chunk);
        mfc_put(stage, base, need, TAG_AB0, 0, 0);
        dma_wait(TAG_AB0);
        in += chunk;
        ea += (uint64_t)chunk;
        bytes -= chunk;
    }
}

static void dgemm_fallback(uint64_t ea_a, uint64_t ea_b, uint64_t ea_c,
                           uint64_t row0, uint64_t m_spe, uint64_t n, uint64_t k) {
    double *a_row = (double *)B_buf[0]; /* capacity 4096 doubles */
    double *b_row = (double *)B_buf[1]; /* capacity 4096 doubles */
    double *c_row = (double *)C_buf[0]; /* capacity 3072 doubles */
    const uint64_t CHUNK = 2048ULL;

    for (uint64_t i = 0ULL; i < m_spe; i++) {
        uint64_t gi = row0 + i;
        for (uint64_t j0 = 0ULL; j0 < n; j0 += CHUNK) {
            uint64_t cn = (n - j0) > CHUNK ? CHUNK : (n - j0);
            memset(c_row, 0, (size_t)(cn * sizeof(double)));
            for (uint64_t t0 = 0ULL; t0 < k; t0 += CHUNK) {
                uint64_t ck = (k - t0) > CHUNK ? CHUNK : (k - t0);
                span_get(a_row, ea_a + (gi * k + t0) * 8ULL, (uint32_t)(ck * 8ULL));
                for (uint64_t t = 0ULL; t < ck; t++) {
                    double av = a_row[t];
                    span_get(b_row, ea_b + ((t0 + t) * n + j0) * 8ULL, (uint32_t)(cn * 8ULL));
                    for (uint64_t j = 0ULL; j < cn; j++) {
                        c_row[j] += av * b_row[j];
                    }
                }
            }
            span_put(c_row, ea_c + (gi * n + j0) * 8ULL, (uint32_t)(cn * 8ULL));
        }
    }
}

static inline int next_tile(uint64_t bi, uint64_t bj, uint64_t bk,
                            uint64_t m_spe, uint64_t n, uint64_t k,
                            uint64_t *nbi, uint64_t *nbj, uint64_t *nbk) {
    if (bk + (uint64_t)BK < k) {
        *nbi = bi;
        *nbj = bj;
        *nbk = bk + (uint64_t)BK;
        return 1;
    }
    if (bj + (uint64_t)BN < n) {
        *nbi = bi;
        *nbj = bj + (uint64_t)BN;
        *nbk = 0ULL;
        return 1;
    }
    if (bi + (uint64_t)BM < m_spe) {
        *nbi = bi + (uint64_t)BM;
        *nbj = 0ULL;
        *nbk = 0ULL;
        return 1;
    }
    return 0;
}

static inline void issue_ab_get(uint32_t slot, uint64_t ea_a, uint64_t ea_b,
                                uint64_t row0, uint64_t m_spe, uint64_t n, uint64_t k,
                                uint64_t bi, uint64_t bj, uint64_t bk) {
    uint32_t bm = (uint32_t)((m_spe - bi) > (uint64_t)BM ? (uint64_t)BM : (m_spe - bi));
    uint32_t bn = (uint32_t)((n - bj) > (uint64_t)BN ? (uint64_t)BN : (n - bj));
    uint32_t bk_cur = (uint32_t)((k - bk) > (uint64_t)BK ? (uint64_t)BK : (k - bk));
    uint32_t tag = TAG_AB0 + slot;

    dma_rect(0, A_buf[slot], ea_a + ((row0 + bi) * k + bk) * 8ULL,
             bm, bk_cur * 8u, k * 8ULL, list_a[slot], tag);
    dma_rect(0, B_buf[slot], ea_b + (bk * n + bj) * 8ULL,
             bk_cur, bn * 8u, n * 8ULL, list_b[slot], tag);
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t m = c->m;
    uint64_t n = c->n;
    uint64_t k = c->k;
    uint64_t ea_a = c->ea_in[0];
    uint64_t ea_b = c->ea_in[1];
    uint64_t ea_c = c->ea_out[0];

    uint64_t row0 = 0ULL, m_spe = 0ULL;
    cb_slice(m, c->spe_index, c->spe_count, &row0, &m_spe);
    if (m_spe == 0ULL || n == 0ULL) return 0;

    if (k == 0ULL || ((n | k) & 1ULL) != 0ULL ||
        ((ea_a | ea_b | ea_c) & 15ULL) != 0ULL) {
        dgemm_fallback(ea_a, ea_b, ea_c, row0, m_spe, n, k);
        return 0;
    }

    uint64_t bi = 0ULL, bj = 0ULL, bk = 0ULL;
    uint32_t ab_slot = 0u;
    uint32_t c_slot = 0u;
    int c_in_flight[2] = { 0, 0 };

    /* Prime the double-buffered A/B DMA pipeline */
    issue_ab_get(ab_slot, ea_a, ea_b, row0, m_spe, n, k, bi, bj, bk);

    for (;;) {
        uint64_t nbi = 0ULL, nbj = 0ULL, nbk = 0ULL;
        int has_next = next_tile(bi, bj, bk, m_spe, n, k, &nbi, &nbj, &nbk);

        if (has_next) {
            issue_ab_get(ab_slot ^ 1u, ea_a, ea_b, row0, m_spe, n, k, nbi, nbj, nbk);
        }

        int first_k = (bk == 0ULL);
        if (first_k && c_in_flight[c_slot]) {
            dma_wait(TAG_C0 + c_slot);
            c_in_flight[c_slot] = 0;
        }

        dma_wait(TAG_AB0 + ab_slot);

        uint32_t bm = (uint32_t)((m_spe - bi) > (uint64_t)BM ? (uint64_t)BM : (m_spe - bi));
        uint32_t bn = (uint32_t)((n - bj) > (uint64_t)BN ? (uint64_t)BN : (n - bj));
        uint32_t bk_cur = (uint32_t)((k - bk) > (uint64_t)BK ? (uint64_t)BK : (k - bk));

        gemm_tile(A_buf[ab_slot], B_buf[ab_slot], C_buf[c_slot], bm, bn, bk_cur, first_k);

        if (bk + (uint64_t)BK >= k) {
            dma_rect(1, C_buf[c_slot], ea_c + ((row0 + bi) * n + bj) * 8ULL,
                     bm, bn * 8u, n * 8ULL, list_c[c_slot], TAG_C0 + c_slot);
            c_in_flight[c_slot] = 1;
            c_slot ^= 1u;
        }

        if (!has_next) break;
        ab_slot ^= 1u;
        bi = nbi;
        bj = nbj;
        bk = nbk;
    }

    if (c_in_flight[0]) dma_wait(TAG_C0);
    if (c_in_flight[1]) dma_wait(TAG_C1);

    return 0;
}
