#include <stdint.h>
#include <string.h>
#include <spu_mfcio.h>
#include "cb_ctrl.h"
#include "cb_dma.h"

#define ROWPTR_BLOCK 4096

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t n = c->n;
    uint64_t m = c->m;
    uint32_t spe_index = c->spe_index;
    uint32_t spe_count = c->spe_count;
    
    uint64_t rowptr_ea = c->ea_in[0];
    uint64_t colidx_ea = c->ea_in[1];
    uint64_t val_ea = c->ea_in[2];
    uint64_t x_ea = c->ea_in[3];
    uint64_t y_ea = c->ea_out[0];
    
    uint64_t begin, count;
    cb_slice(n, spe_index, spe_count, &begin, &count);
    
    if (count == 0) {
        return 0;
    }
    
    // Stack buffers
    uint32_t rowptr_buf[ROWPTR_BLOCK + 1];
    uint32_t colidx_buf[32];
    float val_buf[32];
    
    uint64_t current_row = begin;
    uint64_t rows_left = count;
    
    while (rows_left > 0) {
        uint64_t block_rows = rows_left < ROWPTR_BLOCK ? rows_left : ROWPTR_BLOCK;
        
        // Load rowptr for [current_row, current_row + block_rows]
        uint64_t rp_ea = rowptr_ea + current_row * sizeof(uint32_t);
        unsigned int rp_bytes = (block_rows + 1) * sizeof(uint32_t);
        cb_xfer(0, rowptr_buf, rp_ea, rp_bytes);
        
        for (uint64_t i = 0; i < block_rows; i++) {
            uint64_t row = current_row + i;
            uint32_t start = rowptr_buf[i];
            uint32_t end = rowptr_buf[i + 1];
            uint32_t nnz = end - start;
            
            if (nnz == 0) {
                float zero = 0.0f;
                cb_span_put(&zero, y_ea + row * sizeof(float), sizeof(float));
                continue;
            }
            
            // Load colidx and val for this row
            cb_xfer(0, colidx_buf, colidx_ea + start * sizeof(uint32_t), nnz * sizeof(uint32_t));
            cb_xfer(0, val_buf, val_ea + start * sizeof(float), nnz * sizeof(float));
            
            // Compute dot product
            float sum = 0.0f;
            for (uint32_t j = 0; j < nnz; j++) {
                uint32_t col = colidx_buf[j];
                float x_val;
                cb_span_get(&x_val, x_ea + col * sizeof(float), sizeof(float));
                sum += val_buf[j] * x_val;
            }
            
            // Store result
            cb_span_put(&sum, y_ea + row * sizeof(float), sizeof(float));
        }
        
        current_row += block_rows;
        rows_left -= block_rows;
    }
    
    return 0;
}
