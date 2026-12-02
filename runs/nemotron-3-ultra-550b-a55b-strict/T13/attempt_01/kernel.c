#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include "cb_ctrl.h"
#include "cb_dma.h"

typedef struct { float x, y, z, w; } float4;

#define TILE_PARTICLES 1024
#define MAX_MY_PARTICLES 1366

static float4 my_targets[MAX_MY_PARTICLES] __attribute__((aligned(128)));
static float4 my_accumulators[MAX_MY_PARTICLES] __attribute__((aligned(128)));
static float4 tile_buffer[TILE_PARTICLES] __attribute__((aligned(128)));

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t n = c->n;
    uint32_t spe_index = c->spe_index;
    uint32_t spe_count = c->spe_count;

    uint64_t my_begin, my_count;
    cb_slice(n, spe_index, spe_count, &my_begin, &my_count);

    if (my_count == 0) return 0;

    cb_span_get(my_targets, c->ea_in[0] + my_begin * 16, my_count * 16);

    for (uint64_t i = 0; i < my_count; i++) {
        my_accumulators[i].x = 0.0f;
        my_accumulators[i].y = 0.0f;
        my_accumulators[i].z = 0.0f;
        my_accumulators[i].w = 0.0f;
    }

    vector float eps2 = spu_splats(0.01f);
    vector float half = spu_splats(0.5f);
    vector float three_half = spu_splats(1.5f);
    vector float zero = spu_splats(0.0f);

    for (uint64_t tile_start = 0; tile_start < n; tile_start += TILE_PARTICLES) {
        uint64_t tile_end = tile_start + TILE_PARTICLES;
        if (tile_end > n) tile_end = n;
        uint32_t tile_size = (uint32_t)(tile_end - tile_start);

        cb_span_get(tile_buffer, c->ea_in[0] + tile_start * 16, tile_size * 16);

        for (uint64_t i = 0; i < my_count; i += 4) {
            uint32_t valid = (my_count - i >= 4) ? 4 : (uint32_t)(my_count - i);

            vector float tx[4], ty[4], tz[4];
            vector float ax[4], ay[4], az[4];

            for (uint32_t k = 0; k < valid; k++) {
                float4 t = my_targets[i + k];
                float4 a = my_accumulators[i + k];
                tx[k] = spu_splats(t.x);
                ty[k] = spu_splats(t.y);
                tz[k] = spu_splats(t.z);
                ax[k] = spu_splats(a.x);
                ay[k] = spu_splats(a.y);
                az[k] = spu_splats(a.z);
            }
            for (uint32_t k = valid; k < 4; k++) {
                tx[k] = zero; ty[k] = zero; tz[k] = zero;
                ax[k] = zero; ay[k] = zero; az[k] = zero;
            }

            for (uint32_t j = 0; j < tile_size; j++) {
                float4 s = tile_buffer[j];
                uint64_t global_j = tile_start + j;

                vector float sx = spu_splats(s.x);
                vector float sy = spu_splats(s.y);
                vector float sz = spu_splats(s.z);
                vector float sm = spu_splats(s.w);

                vector unsigned int mask[4];
                for (uint32_t k = 0; k < valid; k++) {
                    uint64_t global_i = my_begin + i + k;
                    unsigned int m = (global_j == global_i) ? 0xFFFFFFFFu : 0u;
                    mask[k] = spu_splats((int)m);
                }
                for (uint32_t k = valid; k < 4; k++) {
                    mask[k] = (vector unsigned int)zero;
                }

                for (uint32_t k = 0; k < valid; k++) {
                    vector float dx = spu_sub(sx, tx[k]);
                    vector float dy = spu_sub(sy, ty[k]);
                    vector float dz = spu_sub(sz, tz[k]);

                    vector float r2 = spu_mul(dx, dx);
                    r2 = spu_madd(dy, dy, r2);
                    r2 = spu_madd(dz, dz, r2);
                    r2 = spu_add(r2, eps2);

                    vector float r = spu_rsqrt(r2);
                    vector float r2_half = spu_mul(r2, half);
                    vector float t = spu_mul(r2_half, spu_mul(r, r));
                    r = spu_mul(r, spu_sub(three_half, t));

                    vector float r3 = spu_mul(spu_mul(r, r), r);
                    vector float s_val = spu_mul(sm, r3);

                    vector float contrib_x = spu_mul(s_val, dx);
                    vector float contrib_y = spu_mul(s_val, dy);
                    vector float contrib_z = spu_mul(s_val, dz);

                    contrib_x = spu_andc(contrib_x, mask[k]);
                    contrib_y = spu_andc(contrib_y, mask[k]);
                    contrib_z = spu_andc(contrib_z, mask[k]);

                    ax[k] = spu_add(ax[k], contrib_x);
                    ay[k] = spu_add(ay[k], contrib_y);
                    az[k] = spu_add(az[k], contrib_z);
                }
            }

            for (uint32_t k = 0; k < valid; k++) {
                my_accumulators[i + k].x = spu_extract(ax[k], 0);
                my_accumulators[i + k].y = spu_extract(ay[k], 0);
                my_accumulators[i + k].z = spu_extract(az[k], 0);
            }
        }
    }

    cb_span_put(my_accumulators, c->ea_out[0] + my_begin * 16, my_count * 16);

    return 0;
}
