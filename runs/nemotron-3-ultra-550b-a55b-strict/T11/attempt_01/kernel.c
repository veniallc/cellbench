#include "cb_ctrl.h"
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

static uint32_t hist[256] __attribute__((aligned(128)));
static unsigned char dma_buf[2][16384] __attribute__((aligned(128)));

static inline void process_buffer(const unsigned char *buf, uint32_t len) {
    uint32_t i = 0;
    for (; i + 15 < len; i += 16) {
        hist[buf[i]]++;
        hist[buf[i+1]]++;
        hist[buf[i+2]]++;
        hist[buf[i+3]]++;
        hist[buf[i+4]]++;
        hist[buf[i+5]]++;
        hist[buf[i+6]]++;
        hist[buf[i+7]]++;
        hist[buf[i+8]]++;
        hist[buf[i+9]]++;
        hist[buf[i+10]]++;
        hist[buf[i+11]]++;
        hist[buf[i+12]]++;
        hist[buf[i+13]]++;
        hist[buf[i+14]]++;
        hist[buf[i+15]]++;
    }
    for (; i < len; i++) hist[buf[i]]++;
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t begin, count;
    cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);
    
    memset(hist, 0, sizeof(hist));
    
    if (count == 0) {
        mfc_put(hist, c->ea_out[0] + c->spe_index * 1024ull, 1024, 1, 0, 0);
        mfc_write_tag_mask(2);
        mfc_read_tag_status_all();
        return 0;
    }
    
    uint64_t ea = c->ea_in[0] + begin;
    uint64_t end = ea + count;
    
    if (ea & 15ull) {
        uint64_t block_ea = ea & ~15ull;
        unsigned char block[16] __attribute__((aligned(16)));
        mfc_get(block, block_ea, 16, 1, 0, 0);
        mfc_write_tag_mask(2);
        mfc_read_tag_status_all();
        uint32_t first_valid = (uint32_t)(ea - block_ea);
        uint32_t bytes_in_block = (uint32_t)((end - ea) < (16 - first_valid) ? (end - ea) : (16 - first_valid));
        for (uint32_t i = 0; i < bytes_in_block; i++) {
            hist[block[first_valid + i]]++;
        }
        ea += bytes_in_block;
    }
    
    uint64_t aligned_end = end & ~15ull;
    uint64_t middle_bytes = (aligned_end > ea) ? (aligned_end - ea) : 0;
    
    if (middle_bytes > 0) {
        const uint32_t CHUNK_SIZE = 16384;
        uint64_t processed = 0;
        uint32_t chunk_sizes[2] = {0, 0};
        int tags[2] = {1, 2};
        int cur = 0;
        int in_flight = 0;
        
        for (int i = 0; i < 2; i++) {
            if (processed >= middle_bytes) break;
            uint32_t chunk = (uint32_t)((middle_bytes - processed) > CHUNK_SIZE ? CHUNK_SIZE : (middle_bytes - processed));
            mfc_get(dma_buf[i], ea + processed, chunk, tags[i], 0, 0);
            chunk_sizes[i] = chunk;
            processed += chunk;
            in_flight++;
        }
        
        while (in_flight > 0) {
            mfc_write_tag_mask(1u << tags[cur]);
            mfc_read_tag_status_all();
            
            process_buffer(dma_buf[cur], chunk_sizes[cur]);
            in_flight--;
            
            if (processed < middle_bytes) {
                uint32_t chunk = (uint32_t)((middle_bytes - processed) > CHUNK_SIZE ? CHUNK_SIZE : (middle_bytes - processed));
                mfc_get(dma_buf[cur], ea + processed, chunk, tags[cur], 0, 0);
                chunk_sizes[cur] = chunk;
                processed += chunk;
                in_flight++;
            }
            
            cur = 1 - cur;
        }
    }
    
    if (end != aligned_end) {
        uint64_t block_ea = aligned_end;
        unsigned char block[16] __attribute__((aligned(16)));
        mfc_get(block, block_ea, 16, 1, 0, 0);
        mfc_write_tag_mask(2);
        mfc_read_tag_status_all();
        uint32_t bytes_in_block = (uint32_t)(end - aligned_end);
        for (uint32_t i = 0; i < bytes_in_block; i++) {
            hist[block[i]]++;
        }
    }
    
    mfc_put(hist, c->ea_out[0] + c->spe_index * 1024ull, 1024, 1, 0, 0);
    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();
    
    return 0;
}
