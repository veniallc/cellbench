#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>
#include "cb_ctrl.h"
#include "cb_dma.h"

#define VEC_SIZE 4
#define CHUNK_ELEMS 1024
#define CHUNK_BYTES (CHUNK_ELEMS * sizeof(float))

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t n = c->n;
    uint32_t spe_index = c->spe_index;
    uint32_t spe_count = c->spe_count;
    float a = c->fparam[0];
    
    uint64_t begin, count;
    cb_slice(n, spe_index, spe_count, &begin, &count);
    
    if (count == 0) {
        return 0;
    }
    
    uint64_t ea_x = c->ea_in[0] + begin * sizeof(float);
    uint64_t ea_y = c->ea_in[1] + begin * sizeof(float);
    uint64_t ea_out = c->ea_out[0] + begin * sizeof(float);
    
    vec_float4 va = spu_splats(a);
    
    float x_local[CHUNK_ELEMS] __attribute__((aligned(16)));
    float y_local[CHUNK_ELEMS] __attribute__((aligned(16)));
    float out_local[CHUNK_ELEMS] __attribute__((aligned(16)));
    
    uint64_t processed = 0;
    while (processed < count) {
        uint64_t remaining = count - processed;
        uint64_t chunk = remaining < CHUNK_ELEMS ? remaining : CHUNK_ELEMS;
        uint32_t chunk_bytes = (uint32_t)(chunk * sizeof(float));
        
        cb_span_get(x_local, ea_x + processed * sizeof(float), chunk_bytes);
        cb_span_get(y_local, ea_y + processed * sizeof(float), chunk_bytes);
        
        uint64_t vec_count = chunk / VEC_SIZE;
        uint64_t scalar_start = vec_count * VEC_SIZE;
        
        for (uint64_t i = 0; i < vec_count; i++) {
            vec_float4 vx = *((vec_float4*)(x_local + i * VEC_SIZE));
            vec_float4 vy = *((vec_float4*)(y_local + i * VEC_SIZE));
            vec_float4 vout = spu_madd(va, vx, vy);
            *((vec_float4*)(out_local + i * VEC_SIZE)) = vout;
        }
        
        for (uint64_t i = scalar_start; i < chunk; i++) {
            out_local[i] = a * x_local[i] + y_local[i];
        }
        
        cb_span_put(out_local, ea_out + processed * sizeof(float), chunk_bytes);
        
        processed += chunk;
    }
    
    return 0;
}
