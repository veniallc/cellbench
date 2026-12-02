#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>

#define NB 128
#define KB 128
#define RB 16

typedef vector double v2d;

static double b_tile[KB][NB] __attribute__((aligned(128)));
static double a_tile[RB][KB] __attribute__((aligned(128)));
static double c_tile[RB][NB] __attribute__((aligned(128)));

static inline void wait_tag(unsigned int tag)
{
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
}

static void load_b(uint64_t ea, unsigned int n, unsigned int jb,
                   unsigned int kb, unsigned int nr, unsigned int nc)
{
    unsigned int r;
    unsigned int pending = 0;
    const unsigned int bytes = nc * 8u;

    for (r = 0; r < nr; ++r) {
        mfc_get(&b_tile[r][0],
                ea + ((uint64_t)(kb + r) * n + jb) * 8u,
                bytes, 0, 0, 0);
        if (++pending == 16u) {
            wait_tag(0);
            pending = 0;
        }
    }
    if (pending)
        wait_tag(0);
}

static void load_ac(uint64_t aea, uint64_t cea,
                    unsigned int k, unsigned int n,
                    unsigned int row, unsigned int jb, unsigned int kb,
                    unsigned int nr, unsigned int nc, unsigned int first)
{
    unsigned int r;
    unsigned int pending = 0;
    const unsigned int abytes = (k - kb < KB ? k - kb : KB) * 8u;
    const unsigned int cbytes = nc * 8u;

    for (r = 0; r < nr; ++r) {
        mfc_get(&a_tile[r][0],
                aea + ((uint64_t)(row + r) * k + kb) * 8u,
                abytes, 1, 0, 0);
        if (++pending == 16u) {
            wait_tag(1);
            pending = 0;
        }
    }
    if (!first) {
        for (r = 0; r < nr; ++r) {
            mfc_get(&c_tile[r][0],
                    cea + ((uint64_t)(row + r) * n + jb) * 8u,
                    cbytes, 1, 0, 0);
            if (++pending == 16u) {
                wait_tag(1);
                pending = 0;
            }
        }
    }
    if (pending)
        wait_tag(1);
}

static void store_c(uint64_t cea, unsigned int n, unsigned int row,
                    unsigned int jb, unsigned int nr, unsigned int nc)
{
    unsigned int r;
    unsigned int pending = 0;
    const unsigned int bytes = nc * 8u;

    for (r = 0; r < nr; ++r) {
        mfc_put(&c_tile[r][0],
                cea + ((uint64_t)(row + r) * n + jb) * 8u,
                bytes, 1, 0, 0);
        if (++pending == 16u) {
            wait_tag(1);
            pending = 0;
        }
    }
    if (pending)
        wait_tag(1);
}

#define ZERO_ROW(R) do {                     \
    c##R##0 = z; c##R##1 = z;                \
    c##R##2 = z; c##R##3 = z;                \
} while (0)

#define LOAD_ROW(R) do {                                           \
    c##R##0 = *(const v2d *)(cp + (R) * NB + 0);                  \
    c##R##1 = *(const v2d *)(cp + (R) * NB + 2);                  \
    c##R##2 = *(const v2d *)(cp + (R) * NB + 4);                  \
    c##R##3 = *(const v2d *)(cp + (R) * NB + 6);                  \
} while (0)

#define FMA_ROW(R) do {                                            \
    a##R = spu_splats(ap[(R) * KB + t]);                          \
    c##R##0 = spu_madd(a##R, b0, c##R##0);                        \
    c##R##1 = spu_madd(a##R, b1, c##R##1);                        \
    c##R##2 = spu_madd(a##R, b2, c##R##2);                        \
    c##R##3 = spu_madd(a##R, b3, c##R##3);                        \
} while (0)

#define STORE_ROW(R) do {                                         \
    *(v2d *)(cp + (R) * NB + 0) = c##R##0;                        \
    *(v2d *)(cp + (R) * NB + 2) = c##R##1;                        \
    *(v2d *)(cp + (R) * NB + 4) = c##R##2;                        \
    *(v2d *)(cp + (R) * NB + 6) = c##R##3;                        \
} while (0)

__attribute__((noinline))
static void compute8(const double *restrict A, const double *restrict B,
                     double *restrict C, unsigned int kl,
                     unsigned int nc, unsigned int first)
{
    unsigned int j;
    const v2d z = (v2d){0.0, 0.0};

    for (j = 0; j < nc; j += 8u) {
        const double *ap = A;
        const double *bp = B + j;
        double *cp = C + j;
        unsigned int t;
        v2d b0, b1, b2, b3;
        v2d a0, a1, a2, a3, a4, a5, a6, a7;
        v2d c00, c01, c02, c03, c10, c11, c12, c13;
        v2d c20, c21, c22, c23, c30, c31, c32, c33;
        v2d c40, c41, c42, c43, c50, c51, c52, c53;
        v2d c60, c61, c62, c63, c70, c71, c72, c73;

        if (first) {
            ZERO_ROW(0); ZERO_ROW(1); ZERO_ROW(2); ZERO_ROW(3);
            ZERO_ROW(4); ZERO_ROW(5); ZERO_ROW(6); ZERO_ROW(7);
        } else {
            LOAD_ROW(0); LOAD_ROW(1); LOAD_ROW(2); LOAD_ROW(3);
            LOAD_ROW(4); LOAD_ROW(5); LOAD_ROW(6); LOAD_ROW(7);
        }

#pragma GCC unroll 4
        for (t = 0; t < kl; ++t) {
            b0 = *(const v2d *)(bp + t * NB + 0);
            b1 = *(const v2d *)(bp + t * NB + 2);
            b2 = *(const v2d *)(bp + t * NB + 4);
            b3 = *(const v2d *)(bp + t * NB + 6);
            FMA_ROW(0); FMA_ROW(1); FMA_ROW(2); FMA_ROW(3);
            FMA_ROW(4); FMA_ROW(5); FMA_ROW(6); FMA_ROW(7);
        }

        STORE_ROW(0); STORE_ROW(1); STORE_ROW(2); STORE_ROW(3);
        STORE_ROW(4); STORE_ROW(5); STORE_ROW(6); STORE_ROW(7);
    }
}

int cb_kernel(const cb_ctrl_t *c)
{
    const unsigned int m = (unsigned int)c->m;
    const unsigned int n = (unsigned int)c->n;
    const unsigned int k = (unsigned int)c->k;
    const uint64_t aea = c->ea_in[0];
    const uint64_t bea = c->ea_in[1];
    const uint64_t cea = c->ea_out[0];
    uint64_t ub, uc;
    unsigned int row0, row1, jb;

    cb_slice((uint64_t)(m >> 2), c->spe_index, c->spe_count, &ub, &uc);
    row0 = (unsigned int)ub * 4u;
    row1 = row0 + (unsigned int)uc * 4u;

    for (jb = 0; jb < n; jb += NB) {
        const unsigned int nc = n - jb < NB ? n - jb : NB;
        unsigned int kb;

        for (kb = 0; kb < k; kb += KB) {
            const unsigned int kl = k - kb < KB ? k - kb : KB;
            unsigned int row;

            load_b(bea, n, jb, kb, kl, nc);

            for (row = row0; row < row1; row += RB) {
                const unsigned int nr = row1 - row < RB ? row1 - row : RB;
                const unsigned int first = (kb == 0);

                load_ac(aea, cea, k, n, row, jb, kb, nr, nc, first);
                compute8(&a_tile[0][0], &b_tile[0][0], &c_tile[0][0],
                         kl, nc, first);
                if (nr > 8u)
                    compute8(&a_tile[8][0], &b_tile[0][0], &c_tile[8][0],
                             kl, nc, first);
                store_c(cea, n, row, jb, nr, nc);
            }
        }
    }

    return 0;
}
