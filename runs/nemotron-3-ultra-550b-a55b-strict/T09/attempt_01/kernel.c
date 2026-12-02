#include "cb_ctrl.h"
#include "cb_dma.h"
#include <stdint.h>

static uint32_t local_buf[4096] __attribute__((aligned(128)));

#define SCRATCH_CHUNK_TOTALS  0
#define SCRATCH_READY_FLAGS   24
#define SCRATCH_GO_FLAG       48
#define SCRATCH_CHUNK_OFFSETS 52

static uint32_t compute_chunk_total(uint64_t ea, uint64_t count) {
    uint32_t sum = 0;
    uint64_t remaining = count;
    uint64_t cur_ea = ea;

    while (remaining > 0) {
        uint32_t block_elements = remaining > 4096 ? 4096 : (uint32_t)remaining;
        uint32_t block_bytes = block_elements * 4;

        cb_span_get(local_buf, cur_ea, block_bytes);

        for (uint32_t i = 0; i < block_elements; i++) {
            sum += local_buf[i];
        }

        cur_ea += block_bytes;
        remaining -= block_elements;
    }
    return sum;
}

static void compute_output(uint64_t ea_in, uint64_t ea_out, uint64_t count, uint32_t offset) {
    uint32_t sum = offset;
    uint64_t remaining = count;
    uint64_t cur_ea_in = ea_in;
    uint64_t cur_ea_out = ea_out;

    while (remaining > 0) {
        uint32_t block_elements = remaining > 4096 ? 4096 : (uint32_t)remaining;
        uint32_t block_bytes = block_elements * 4;

        cb_span_get(local_buf, cur_ea_in, block_bytes);

        for (uint32_t i = 0; i < block_elements; i++) {
            sum += local_buf[i];
            local_buf[i] = sum;
        }

        cb_span_put(local_buf, cur_ea_out, block_bytes);

        cur_ea_in += block_bytes;
        cur_ea_out += block_bytes;
        remaining -= block_elements;
    }
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t n = c->n;
    uint32_t spe_index = c->spe_index;
    uint32_t spe_count = c->spe_count;
    uint64_t ea_in = c->ea_in[0];
    uint64_t ea_out = c->ea_out[0];
    uint64_t ea_scratch = c->ea_scratch;

    uint64_t begin, count;
    cb_slice(n, spe_index, spe_count, &begin, &count);

    if (count == 0) {
        return 0;
    }

    uint64_t my_ea_in = ea_in + begin * 4;
    uint64_t my_ea_out = ea_out + begin * 4;

    uint32_t chunk_total = compute_chunk_total(my_ea_in, count);

    uint32_t my_offset = 0;

    if (spe_count > 1) {
        cb_span_put(&chunk_total, ea_scratch + SCRATCH_CHUNK_TOTALS + spe_index * 4, 4);

        uint32_t ready = 1;
        cb_span_put(&ready, ea_scratch + SCRATCH_READY_FLAGS + spe_index * 4, 4);

        if (spe_index == 0) {
            uint32_t ready_flags[6];
            while (1) {
                cb_span_get(ready_flags, ea_scratch + SCRATCH_READY_FLAGS, spe_count * 4);
                int all_ready = 1;
                for (uint32_t i = 0; i < spe_count; i++) {
                    if (ready_flags[i] == 0) {
                        all_ready = 0;
                        break;
                    }
                }
                if (all_ready) break;
            }

            uint32_t chunk_totals[6];
            cb_span_get(chunk_totals, ea_scratch + SCRATCH_CHUNK_TOTALS, spe_count * 4);

            uint32_t chunk_offsets[6];
            chunk_offsets[0] = 0;
            for (uint32_t i = 1; i < spe_count; i++) {
                chunk_offsets[i] = chunk_offsets[i-1] + chunk_totals[i-1];
            }

            cb_span_put(chunk_offsets, ea_scratch + SCRATCH_CHUNK_OFFSETS, spe_count * 4);

            uint32_t go = 1;
            cb_span_put(&go, ea_scratch + SCRATCH_GO_FLAG, 4);

            my_offset = 0;
        } else {
            uint32_t go = 0;
            while (go == 0) {
                cb_span_get(&go, ea_scratch + SCRATCH_GO_FLAG, 4);
            }

            cb_span_get(&my_offset, ea_scratch + SCRATCH_CHUNK_OFFSETS + spe_index * 4, 4);
        }
    }

    compute_output(my_ea_in, my_ea_out, count, my_offset);

    return 0;
}
