#include "cb_ctrl.h"
#include "cb_kernel.h"
#include "cb_dma.h"
#include <spu_intrinsics.h>

#define TAPS 64
#define BLOCK_SIZE 256
#define VEC_TAPS (TAPS / 4)

static float h[TAPS] __attribute__((aligned(16)));
static vec_float4 h_vec[VEC_TAPS] __attribute__((aligned(16)));
static float x_buf[BLOCK_SIZE + TAPS - 1] __attribute__((aligned(16)));
static float y_buf[BLOCK_SIZE] __attribute__((aligned(16)));

static const vec_uchar16 shuffle_pat[3] = {
    { 4,5,6,7, 8,9,10,11, 12,13,14,15, 16,17,18,19 },
    { 8,9,10,11, 12,13,14,15, 16,17,18,19, 20,21,22,23 },
    { 12,13,14,15, 16,17,18,19, 20,21,22,23, 24,25,26,27 }
};

static inline void fir_scalar(float *y, const float *x, uint32_t idx) {
    float sum = 0.0f;
    for (int k = 0; k < TAPS; k++) {
        sum += h[k] * x[idx + k];
    }
    y[idx] = sum;
}

static inline void fir_vec4(float *y, const float *x, uint32_t idx) {
    vec_float4 xv[17];
    for (int k = 0; k < 17; k++) {
        xv[k] = *(const vec_float4*)(x + idx + k * 4);
    }
    vec_float4 s0 = spu_splats(0.0f);
    vec_float4 s1 = spu_splats(0.0f);
    vec_float4 s2 = spu_splats(0.0f);
    vec_float4 s3 = spu_splats(0.0f);
    for (int k = 0; k < VEC_TAPS; k++) {
        vec_float4 hv = h_vec[k];
        vec_float4 x0 = xv[k];
        vec_float4 x1 = spu_shuffle(xv[k], xv[k+1], shuffle_pat[0]);
        vec_float4 x2 = spu_shuffle(xv[k], xv[k+1], shuffle_pat[1]);
        vec_float4 x3 = spu_shuffle(xv[k], xv[k+1], shuffle_pat[2]);
        s0 = spu_madd(hv, x0, s0);
        s1 = spu_madd(hv, x1, s1);
        s2 = spu_madd(hv, x2, s2);
        s3 = spu_madd(hv, x3, s3);
    }
    y[idx+0] = spu_extract(s0,0)+spu_extract(s0,1)+spu_extract(s0,2)+spu_extract(s0,3);
    y[idx+1] = spu_extract(s1,0)+spu_extract(s1,1)+spu_extract(s1,2)+spu_extract(s1,3);
    y[idx+2] = spu_extract(s2,0)+spu_extract(s2,1)+spu_extract(s2,2)+spu_extract(s2,3);
    y[idx+3] = spu_extract(s3,0)+spu_extract(s3,1)+spu_extract(s3,2)+spu_extract(s3,3);
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t n = c->n;
    uint32_t spe_index = c->spe_index;
    uint32_t spe_count = c->spe_count;
    uint64_t ea_x = c->ea_in[0];
    uint64_t ea_h = c->ea_in[1];
    uint64_t ea_y = c->ea_out[0];

    cb_span_get(h, ea_h, TAPS * sizeof(float));
    for (int i = 0; i < VEC_TAPS; i++) {
        h_vec[i] = *(vec_float4*)(h + i * 4);
    }

    uint64_t begin, count;
    cb_slice(n, spe_index, spe_count, &begin, &count);
    uint64_t end = begin + count;

    for (uint64_t i = begin; i < end; i += BLOCK_SIZE) {
        uint64_t block_end = i + BLOCK_SIZE;
        if (block_end > end) block_end = end;
        uint32_t block_len = (uint32_t)(block_end - i);

        uint32_t x_load_len = block_len + TAPS - 1;
        cb_span_get(x_buf, ea_x + i * sizeof(float), x_load_len * sizeof(float));

        uint32_t j = 0;
        while (j < block_len && (j & 3)) {
            fir_scalar(y_buf, x_buf, j);
            j++;
        }
        while (j + 3 < block_len) {
            fir_vec4(y_buf, x_buf, j);
            j += 4;
        }
        while (j < block_len) {
            fir_scalar(y_buf, x_buf, j);
            j++;
        }

        cb_span_put(y_buf, ea_y + i * sizeof(float), block_len * sizeof(float));
    }
    return 0;
}
