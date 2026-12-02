#include "cb_ctrl.h"
#include "cb_dma.h"
#include <mathf.h>
#include <stdint.h>

#define CHUNK_SIZE 4096

static float s_buf[CHUNK_SIZE] __attribute__((aligned(128)));
static float k_buf[CHUNK_SIZE] __attribute__((aligned(128)));
static float t_buf[CHUNK_SIZE] __attribute__((aligned(128)));
static float call_buf[CHUNK_SIZE] __attribute__((aligned(128)));
static float put_buf[CHUNK_SIZE] __attribute__((aligned(128)));

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t begin, count;
    cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
    
    if (count == 0) {
        return 0;
    }
    
    float r = c->fparam[0];
    float sigma = c->fparam[1];
    float half_sigma_sq = 0.5f * sigma * sigma;
    float r_plus_half_sigma_sq = r + half_sigma_sq;
    float inv_sqrt2 = 0.7071067811865475f; // 1/sqrt(2)
    
    uint64_t ea_S = c->ea_in[0];
    uint64_t ea_K = c->ea_in[1];
    uint64_t ea_T = c->ea_in[2];
    uint64_t ea_call = c->ea_out[0];
    uint64_t ea_put = c->ea_out[1];
    
    uint64_t processed = 0;
    while (processed < count) {
        uint32_t chunk = (count - processed > CHUNK_SIZE) ? CHUNK_SIZE : (uint32_t)(count - processed);
        
        uint64_t offset = begin + processed;
        uint64_t S_ea = ea_S + offset * sizeof(float);
        uint64_t K_ea = ea_K + offset * sizeof(float);
        uint64_t T_ea = ea_T + offset * sizeof(float);
        uint64_t call_ea = ea_call + offset * sizeof(float);
        uint64_t put_ea = ea_put + offset * sizeof(float);
        
        cb_span_get(s_buf, S_ea, chunk * sizeof(float));
        cb_span_get(k_buf, K_ea, chunk * sizeof(float));
        cb_span_get(t_buf, T_ea, chunk * sizeof(float));
        
        for (uint32_t i = 0; i < chunk; i++) {
            float S = s_buf[i];
            float K = k_buf[i];
            float T = t_buf[i];
            
            if (T <= 0.0f || sigma <= 0.0f || S <= 0.0f || K <= 0.0f) {
                call_buf[i] = 0.0f;
                put_buf[i] = 0.0f;
                continue;
            }
            
            float sqrt_T = sqrtf(T);
            float sigma_sqrt_T = sigma * sqrt_T;
            float log_S_K = logf(S / K);
            float d1 = (log_S_K + r_plus_half_sigma_sq * T) / sigma_sqrt_T;
            float d2 = d1 - sigma_sqrt_T;
            float df = expf(-r * T);
            
            float nd1 = 0.5f * (1.0f + erff(d1 * inv_sqrt2));
            float nd2 = 0.5f * (1.0f + erff(d2 * inv_sqrt2));
            float n_d1 = 0.5f * (1.0f + erff(-d1 * inv_sqrt2));
            float n_d2 = 0.5f * (1.0f + erff(-d2 * inv_sqrt2));
            
            call_buf[i] = S * nd1 - K * df * nd2;
            put_buf[i] = K * df * n_d2 - S * n_d1;
        }
        
        cb_span_put(call_buf, call_ea, chunk * sizeof(float));
        cb_span_put(put_buf, put_ea, chunk * sizeof(float));
        
        processed += chunk;
    }
    
    return 0;
}
