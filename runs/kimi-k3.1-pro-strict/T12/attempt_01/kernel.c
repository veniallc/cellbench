#include <stdint.h>
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include "cb_ctrl.h"

/* Three tiles permit an input prefetch and an output writeback to overlap
   with the register transposition, while remaining well below the LS limit. */
enum { TILE = 120 };

static float tile_in0[TILE * TILE] __attribute__((aligned(128)));
static float tile_in1[TILE * TILE] __attribute__((aligned(128)));
static float tile_out[TILE * TILE] __attribute__((aligned(128)));

static void get_tile(float *dst, uint64_t ea, uint32_t source_stride,
                     uint32_t rows, uint32_t cols)
{
    uint32_t r;
    const uint32_t bytes = cols * (uint32_t)sizeof(float);
    for (r = 0; r < rows; ++r) {
        mfc_get(dst + r * cols, ea, bytes, 0, 0, 0);
        ea += (uint64_t)source_stride * sizeof(float);
    }
}

static void put_tile(const float *src, uint64_t ea, uint32_t result_stride,
                     uint32_t rows, uint32_t cols)
{
    uint32_t col;
    const uint32_t bytes = rows * (uint32_t)sizeof(float);
    for (col = 0; col < cols; ++col) {
        mfc_put(src + col * rows, ea, bytes, 1, 0, 0);
        ea += (uint64_t)result_stride * sizeof(float);
    }
}

static void transpose_tile(const float * restrict src,
                           float * restrict dst,
                           uint32_t rows, uint32_t cols)
{
    const vector unsigned char interleave01 = (vector unsigned char){
         0, 1, 2, 3, 16,17,18,19,  4, 5, 6, 7, 20,21,22,23
    };
    const vector unsigned char interleave23 = (vector unsigned char){
         8, 9,10,11, 24,25,26,27, 12,13,14,15, 28,29,30,31
    };
    const vector unsigned char combine01 = (vector unsigned char){
         0, 1, 2, 3, 16,17,18,19,  8, 9,10,11, 24,25,26,27
    };
    const vector unsigned char combine23 = (vector unsigned char){
         4, 5, 6, 7, 20,21,22,23, 12,13,14,15, 28,29,30,31
    };

    const uint32_t src_vstride = cols >> 2;
    const uint32_t dst_vstride = rows >> 2;
    const vector float *s = (const vector float *)src;
    uint32_t r;

    for (r = 0; r < rows; r += 4) {
        const vector float *s0 = s;
        const vector float *s1 = s0 + src_vstride;
        const vector float *s2 = s1 + src_vstride;
        const vector float *s3 = s2 + src_vstride;
        uint32_t cv;

        for (cv = 0; cv < src_vstride; ++cv) {
            const vector float a = s0[cv];
            const vector float b = s1[cv];
            const vector float c = s2[cv];
            const vector float d = s3[cv];

            const vector float ab01 = spu_shuffle(a, b, interleave01);
            const vector float ab23 = spu_shuffle(a, b, interleave23);
            const vector float cd01 = spu_shuffle(c, d, interleave01);
            const vector float cd23 = spu_shuffle(c, d, interleave23);

            vector float *out = (vector float *)(dst + (cv * 4) * rows + r);
            out[0] = spu_shuffle(ab01, cd01, combine01);
            out[dst_vstride] = spu_shuffle(ab01, cd01, combine23);
            out[2 * dst_vstride] = spu_shuffle(ab23, cd23, combine01);
            out[3 * dst_vstride] = spu_shuffle(ab23, cd23, combine23);
        }
        s += 4 * src_vstride;
    }
}

int cb_kernel(const cb_ctrl_t *control)
{
    const uint32_t m = (uint32_t)control->m;
    const uint32_t n = (uint32_t)control->n;
    const uint32_t spe = control->spe_index;
    const uint32_t nspe = control->spe_count;
    const uint64_t ea_in = control->ea_in[0];
    const uint64_t ea_out = control->ea_out[0];
    uint32_t first_row, row_count, row_end;
    uint32_t r0, c0, rows, cols;
    float *current;
    int parity;

    if (nspe == 0 || m == 0 || n == 0)
        return 0;

    {
        const uint32_t base = m / nspe;
        const uint32_t rem = m % nspe;
        row_count = base + (spe < rem ? 1u : 0u);
        first_row = spe * base + (spe < rem ? spe : rem);
    }
    if (row_count == 0)
        return 0;

    row_end = first_row + row_count;
    r0 = first_row;
    c0 = 0;
    rows = row_count < TILE ? row_count : (uint32_t)TILE;
    cols = n < TILE ? n : (uint32_t)TILE;

    current = tile_in0;
    parity = 0;
    get_tile(current, ea_in + ((uint64_t)r0 * n + c0) * sizeof(float),
             n, rows, cols);

    for (;;) {
        uint32_t next_r = r0, next_c = c0;
        uint32_t next_rows = rows, next_cols = cols;
        int have_next = 1;

        if (c0 + cols < n) {
            next_c = c0 + cols;
            next_cols = n - next_c < TILE ? n - next_c : (uint32_t)TILE;
        } else if (r0 + rows < row_end) {
            next_r = r0 + rows;
            next_c = 0;
            next_rows = row_end - next_r < TILE ? row_end - next_r
                                                : (uint32_t)TILE;
            next_cols = n < TILE ? n : (uint32_t)TILE;
        } else {
            have_next = 0;
        }

        /* The current input and the previous output must both be complete
           before their LS buffers are reused. */
        mfc_write_tag_mask(3);
        mfc_read_tag_status_all();

        if (have_next) {
            float *next = parity ? tile_in0 : tile_in1;
            get_tile(next,
                     ea_in + ((uint64_t)next_r * n + next_c) * sizeof(float),
                     n, next_rows, next_cols);
        }

        transpose_tile(current, tile_out, rows, cols);
        put_tile(tile_out,
                 ea_out + ((uint64_t)c0 * m + r0) * sizeof(float),
                 m, rows, cols);

        if (!have_next)
            break;

        r0 = next_r;
        c0 = next_c;
        rows = next_rows;
        cols = next_cols;
        current = parity ? tile_in0 : tile_in1;
        parity ^= 1;
    }

    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();
    return 0;
}
