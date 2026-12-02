#include <stdint.h>
#include <string.h>
#include <spu_mfcio.h>
#include "cb_ctrl.h"
#include "cb_dma.h"
#include "cb_kernel.h"

// Local store buffers (sized for max W=2048, stride=2048)
static float input_rows[3][2048] __attribute__((aligned(128)));
static float output_row[2048] __attribute__((aligned(128)));

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t H = c->m;
    uint64_t W = c->n;
    uint64_t img_ea = c->ea_in[0];
    uint64_t weights_ea = c->ea_in[1];
    uint64_t out_ea = c->ea_out[0];
    uint32_t spe_index = c->spe_index;
    uint32_t spe_count = c->spe_count;

    uint64_t out_H = H - 2;
    uint64_t out_W = W - 2;
    uint64_t stride = (out_W + 3) & ~3ULL;

    uint64_t row_begin, row_count;
    cb_slice(out_H, spe_index, spe_count, &row_begin, &row_count);

    if (row_count == 0) return 0;

    // Load 3x3 weights (9 floats)
    float weights[9];
    cb_span_get(weights, weights_ea, 9 * sizeof(float));
    float w0 = weights[0], w1 = weights[1], w2 = weights[2];
    float w3 = weights[3], w4 = weights[4], w5 = weights[5];
    float w6 = weights[6], w7 = weights[7], w8 = weights[8];

    // Load initial 3 rows for the first output row in this slice
    for (int r = 0; r < 3; r++) {
        uint64_t row_ea = img_ea + (row_begin + r) * W * sizeof(float);
        cb_span_get(input_rows[r], row_ea, W * sizeof(float));
    }

    int buf_idx = 0;

    for (uint64_t i = 0; i < row_count; i++) {
        uint64_t global_row = row_begin + i;

        float *r0 = input_rows[buf_idx];
        float *r1 = input_rows[(buf_idx + 1) % 3];
        float *r2 = input_rows[(buf_idx + 2) % 3];

        // Convolution: unrolled by 4 for better ILP and register usage
        uint64_t j = 0;
        for (; j + 3 < out_W; j += 4) {
            // Preload 6 elements from each of the 3 rows
            float r0_0 = r0[j],   r0_1 = r0[j+1], r0_2 = r0[j+2], r0_3 = r0[j+3], r0_4 = r0[j+4], r0_5 = r0[j+5];
            float r1_0 = r1[j],   r1_1 = r1[j+1], r1_2 = r1[j+2], r1_3 = r1[j+3], r1_4 = r1[j+4], r1_5 = r1[j+5];
            float r2_0 = r2[j],   r2_1 = r2[j+1], r2_2 = r2[j+2], r2_3 = r2[j+3], r2_4 = r2[j+4], r2_5 = r2[j+5];

            output_row[j]   = w0*r0_0 + w1*r0_1 + w2*r0_2 + w3*r1_0 + w4*r1_1 + w5*r1_2 + w6*r2_0 + w7*r2_1 + w8*r2_2;
            output_row[j+1] = w0*r0_1 + w1*r0_2 + w2*r0_3 + w3*r1_1 + w4*r1_2 + w5*r1_3 + w6*r2_1 + w7*r2_2 + w8*r2_3;
            output_row[j+2] = w0*r0_2 + w1*r0_3 + w2*r0_4 + w3*r1_2 + w4*r1_3 + w5*r1_4 + w6*r2_2 + w7*r2_3 + w8*r2_4;
            output_row[j+3] = w0*r0_3 + w1*r0_4 + w2*r0_5 + w3*r1_3 + w4*r1_4 + w5*r1_5 + w6*r2_3 + w7*r2_4 + w8*r2_5;
        }
        // Remainder loop
        for (; j < out_W; j++) {
            output_row[j] = w0*r0[j] + w1*r0[j+1] + w2*r0[j+2]
                          + w3*r1[j] + w4*r1[j+1] + w5*r1[j+2]
                          + w6*r2[j] + w7*r2[j+1] + w8*r2[j+2];
        }

        // Zero padding (not strictly required but clean)
        for (j = out_W; j < stride; j++) {
            output_row[j] = 0.0f;
        }

        // Write output row (stride*4 is 16-byte aligned, row start is aligned)
        uint64_t out_row_ea = out_ea + global_row * stride * sizeof(float);
        cb_xfer(1, output_row, out_row_ea, stride * sizeof(float));

        // Load next input row if not at the last row of the image
        if (global_row + 3 < H) {
            uint64_t next_row_ea = img_ea + (global_row + 3) * W * sizeof(float);
            cb_span_get(input_rows[buf_idx], next_row_ea, W * sizeof(float));
            buf_idx = (buf_idx + 1) % 3;
        }
    }

    return 0;
}
