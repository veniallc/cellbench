#include "cb_ctrl.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

static double local_x[4098] __attribute__((aligned(128)));
static double local_y[4098] __attribute__((aligned(128)));

static inline void dma_get_tag(void *dst, uint64_t ea, unsigned int bytes, unsigned int tag) {
    unsigned char *d = (unsigned char *)dst;
    while (bytes) {
        unsigned int chunk = bytes > 16384u ? 16384u : bytes;
        mfc_get(d, ea, chunk, tag, 0, 0);
        d += chunk;
        ea += chunk;
        bytes -= chunk;
    }
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t begin, count;
    cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);

    uint64_t ea_x = c->ea_in[0] + begin * 8;
    uint64_t ea_y = c->ea_in[1] + begin * 8;

    double sum = 0.0;
    uint64_t processed = 0;

    while (processed < count) {
        uint64_t remaining = count - processed;
        uint64_t block_elements = remaining > 4096 ? 4096 : remaining;

        uint64_t block_ea_x = ea_x + processed * 8;
        uint64_t block_ea_y = ea_y + processed * 8;

        int skip_el = (int)((block_ea_x & 15ull) >> 3);
        uint64_t base_x = block_ea_x & ~15ull;
        uint64_t base_y = block_ea_y & ~15ull;

        unsigned int block_bytes = (unsigned int)(block_elements * 8);
        unsigned int need_x = (block_bytes + (skip_el * 8) + 15u) & ~15u;
        unsigned int need_y = (block_bytes + (skip_el * 8) + 15u) & ~15u;

        dma_get_tag(local_x, base_x, need_x, 1);
        dma_get_tag(local_y, base_y, need_y, 2);
        mfc_write_tag_mask((1u << 1) | (1u << 2));
        mfc_read_tag_status_all();

        double *px = local_x + skip_el;
        double *py = local_y + skip_el;
        unsigned int elts = (unsigned int)block_elements;

        double block_sum = 0.0;

        if (skip_el) {
            block_sum += px[0] * py[0];
            px++;
            py++;
            elts--;
        }

        vector double *vpx = (vector double *)px;
        vector double *vpy = (vector double *)py;
        vector double vsum = (vector double){0.0, 0.0};
        unsigned int pairs = elts / 2;
        for (unsigned int i = 0; i < pairs; i++) {
            vector double vx = vpx[i];
            vector double vy = vpy[i];
            vsum = vec_madd(vx, vy, vsum);
        }
        block_sum += vsum[0] + vsum[1];

        if (elts & 1u) {
            block_sum += px[elts - 1] * py[elts - 1];
        }

        sum += block_sum;
        processed += block_elements;
    }

    double output_sum __attribute__((aligned(16))) = sum;
    mfc_put(&output_sum, c->ea_out[0] + c->spe_index * 16, 8, 1, 0, 0);
    mfc_write_tag_mask(2);
    mfc_read_tag_status_all();

    return 0;
}
