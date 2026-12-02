#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>
#include "cb_ctrl.h"
#include "cb_kernel.h"

#define KB 64
#define NB 64
#define MR 4
#define GR 4

static double B_buf[2][KB][NB] __attribute__((aligned(128)));
static double A_buf[MR][KB] __attribute__((aligned(128)));
static double C_accum[GR * MR][NB] __attribute__((aligned(128)));

#define TAG_B0 1
#define TAG_B1 2
#define TAG_A  3
#define TAG_C  4
#define TAG_MASK_B0 (1u << TAG_B0)
#define TAG_MASK_B1 (1u << TAG_B1)
#define TAG_MASK_A  (1u << TAG_A)
#define TAG_MASK_C  (1u << TAG_C)

static inline void dma_get(void *ls, uint64_t ea, uint32_t size, uint32_t tag) {
    mfc_get(ls, ea, size, tag, 0, 0);
}

static inline void dma_put(const void *ls, uint64_t ea, uint32_t size, uint32_t tag) {
    mfc_put(ls, ea, size, tag, 0, 0);
}

static inline void dma_wait(uint32_t tag_mask) {
    mfc_write_tag_mask(tag_mask);
    mfc_read_tag_status_all();
}

static void load_B_tile(double (*dst)[NB], uint64_t ea_B, uint64_t n, uint64_t t0, uint64_t j0, uint64_t k_tile, uint64_t n_tile, uint32_t tag) {
    uint64_t row_bytes = n_tile * sizeof(double);
    uint64_t stride = n * sizeof(double);
    uint64_t base_ea = ea_B + (t0 * n + j0) * sizeof(double);
    unsigned char *dst_ptr = (unsigned char *)dst;
    
    for (uint64_t t = 0; t < k_tile; t++) {
        uint64_t row_ea = base_ea + t * stride;
        dma_get(dst_ptr + t * row_bytes, row_ea, (uint32_t)row_bytes, tag);
    }
}

static void load_A_tile(double (*dst)[KB], uint64_t ea_A, uint64_t k, uint64_t row_base, uint64_t t0, uint64_t rows_this_chunk, uint64_t k_tile) {
    uint64_t row_bytes = k_tile * sizeof(double);
    uint64_t stride = k * sizeof(double);
    uint64_t base_ea = ea_A + (row_base * k + t0) * sizeof(double);
    unsigned char *dst_ptr = (unsigned char *)dst;
    
    for (uint64_t r = 0; r < rows_this_chunk; r++) {
        uint64_t row_ea = base_ea + r * stride;
        dma_get(dst_ptr + r * row_bytes, row_ea, (uint32_t)row_bytes, TAG_A);
    }
}

static void store_C_tile(const double (*src)[NB], uint64_t ea_C, uint64_t n, uint64_t row_base, uint64_t j0, uint64_t rows_this_chunk, uint64_t n_tile) {
    uint64_t row_bytes = n_tile * sizeof(double);
    uint64_t stride = n * sizeof(double);
    uint64_t base_ea = ea_C + (row_base * n + j0) * sizeof(double);
    const unsigned char *src_ptr = (const unsigned char *)src;
    
    for (uint64_t r = 0; r < rows_this_chunk; r++) {
        uint64_t row_ea = base_ea + r * stride;
        dma_put(src_ptr + r * row_bytes, row_ea, (uint32_t)row_bytes, TAG_C);
    }
}

static void compute_tile(double C_loc[MR][NB], const double A_loc[MR][KB], const double B_loc[KB][NB], 
                         int rows, int k_tile, int n_tile) {
    for (int i = 0; i < rows; i++) {
        for (int j = 0; j < n_tile; j++) {
            double sum = 0.0;
            for (int t = 0; t < k_tile; t++) {
                sum += A_loc[i][t] * B_loc[t][j];
            }
            C_loc[i][j] += sum;
        }
    }
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t m = c->m;
    uint64_t n = c->n;
    uint64_t k = c->k;
    uint64_t ea_A = c->ea_in[0];
    uint64_t ea_B = c->ea_in[1];
    uint64_t ea_C = c->ea_out[0];
    
    uint64_t row_start, row_count;
    cb_slice(m, c->spe_index, c->spe_count, &row_start, &row_count);
    if (row_count == 0) return 0;
    
    uint64_t row_end = row_start + row_count;
    
    for (uint64_t j0 = 0; j0 < n; j0 += NB) {
        uint64_t n_tile = (j0 + NB <= n) ? NB : (n - j0);
        
        for (uint64_t i_group = 0; i_group < row_count; i_group += GR * MR) {
            uint64_t group_row_start = row_start + i_group;
            uint64_t rows_in_group = row_end - group_row_start;
            if (rows_in_group > GR * MR) rows_in_group = GR * MR;
            uint64_t chunks_in_group = (rows_in_group + MR - 1) / MR;
            
            for (uint64_t chunk = 0; chunk < chunks_in_group; chunk++) {
                for (int j = 0; j < n_tile; j++) {
                    for (int i = 0; i < MR; i++) {
                        C_accum[chunk * MR + i][j] = 0.0;
                    }
                }
            }
            
            int buf_idx = 0;
            int next_buf = 1;
            uint32_t tags[2] = {TAG_B0, TAG_B1};
            uint32_t tag_masks[2] = {TAG_MASK_B0, TAG_MASK_B1};
            
            if (k > 0) {
                uint64_t k_tile0 = (KB <= k) ? KB : k;
                load_B_tile(B_buf[buf_idx], ea_B, n, 0, j0, k_tile0, n_tile, tags[buf_idx]);
            }
            
            for (uint64_t t0 = 0; t0 < k; t0 += KB) {
                uint64_t k_tile = (t0 + KB <= k) ? KB : (k - t0);
                uint64_t next_t0 = t0 + KB;
                
                if (next_t0 < k) {
                    uint64_t next_k_tile = (next_t0 + KB <= k) ? KB : (k - next_t0);
                    load_B_tile(B_buf[next_buf], ea_B, n, next_t0, j0, next_k_tile, n_tile, tags[next_buf]);
                }
                
                dma_wait(tag_masks[buf_idx]);
                
                for (uint64_t chunk = 0; chunk < chunks_in_group; chunk++) {
                    uint64_t row_base = group_row_start + chunk * MR;
                    uint64_t rows_this_chunk = row_end - row_base;
                    if (rows_this_chunk > MR) rows_this_chunk = MR;
                    
                    load_A_tile(A_buf, ea_A, k, row_base, t0, rows_this_chunk, k_tile);
                    dma_wait(TAG_MASK_A);
                    
                    compute_tile(C_accum[chunk * MR], A_buf, B_buf[buf_idx], 
                                 (int)rows_this_chunk, (int)k_tile, (int)n_tile);
                }
                
                buf_idx = next_buf;
                next_buf ^= 1;
            }
            
            for (uint64_t chunk = 0; chunk < chunks_in_group; chunk++) {
                uint64_t row_base = group_row_start + chunk * MR;
                uint64_t rows_this_chunk = row_end - row_base;
                if (rows_this_chunk > MR) rows_this_chunk = MR;
                
                store_C_tile(C_accum[chunk * MR], ea_C, n, row_base, j0, rows_this_chunk, n_tile);
            }
            dma_wait(TAG_MASK_C);
        }
    }
    
    return 0;
}
