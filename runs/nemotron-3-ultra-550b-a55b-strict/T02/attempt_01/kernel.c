#include "cb_kernel.h"
#include "cb_dma.h"
#include <spu_intrinsics.h>

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t begin, count;
    cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);

    if (count == 0) {
        float zero = 0.0f;
        cb_span_put(&zero, c->ea_out[0] + c->spe_index * 16, 4);
        return 0;
    }

    uint64_t ea = c->ea_in[0] + begin * sizeof(float);
    uint64_t end = ea + count * sizeof(float);

    float block = 0.0f;
    float partial = 0.0f;
    int block_count = 0;
    vector float vsum = spu_splats(0.0f);

    uint64_t current_ea = ea;
    const uint32_t MAX_DMA = 16384;

    while (current_ea < end) {
        uint64_t remaining = end - current_ea;
        uint32_t chunk_bytes = remaining > MAX_DMA ? MAX_DMA : (uint32_t)remaining;

        uint64_t aligned_ea = current_ea & ~15ull;
        uint32_t skip = (uint32_t)(current_ea - aligned_ea);
        uint32_t need = (chunk_bytes + skip + 15) & ~15u;

        cb_xfer(0, cb_dma_buf, aligned_ea, need);

        float *data = (float *)(cb_dma_buf + skip);
        uint32_t elements = chunk_bytes / sizeof(float);

        int i = 0;
        for (; i <= (int)elements - 4; i += 4) {
            vector float v = *(vector float *)(data + i);
            vsum = spu_add(vsum, v);
            block_count += 4;

            if (block_count >= 4096) {
                float sum[4];
                spu_st(vsum, sum, 0);
                block += sum[0] + sum[1] + sum[2] + sum[3];
                partial += block;
                block = 0.0f;
                block_count = 0;
                vsum = spu_splats(0.0f);
            }
        }

        for (; i < (int)elements; i++) {
            block += data[i];
            block_count++;
            if (block_count >= 4096) {
                partial += block;
                block = 0.0f;
                block_count = 0;
            }
        }

        current_ea += chunk_bytes;
    }

    if (block_count > 0) {
        float sum[4];
        spu_st(vsum, sum, 0);
        block += sum[0] + sum[1] + sum[2] + sum[3];
    }
    partial += block;

    cb_span_put(&partial, c->ea_out[0] + c->spe_index * 16, 4);

    return 0;
}
