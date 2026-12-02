#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <stdint.h>

/* Three column tiles suffice for every possible n.  Keeping a tile resident
   avoids a DMA for every gathered x element. */
#define ROW_BLOCK   256u
#define ENTRY_BLOCK 512u
#define X_TILE      43691u

#define TAG_CONTROL 1u
#define TAG_STREAM0 2u
#define TAG_STREAM1 3u

static unsigned char x_store[X_TILE * 4u + 16u] __attribute__((aligned(128)));
static unsigned char rp_store[(ROW_BLOCK + 1u) * 4u + 16u]
    __attribute__((aligned(128)));
static unsigned char y_store[ROW_BLOCK * 4u + 16u]
    __attribute__((aligned(128)));
static unsigned char val_store[2][ENTRY_BLOCK * 4u + 16u]
    __attribute__((aligned(128)));
static unsigned char col_store[2][ENTRY_BLOCK * 4u + 16u]
    __attribute__((aligned(128)));

static inline void wait_tag(unsigned int tag)
{
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
}

/* Issue an aligned transfer, splitting it when necessary. */
static inline void get_raw(void *ls, uint64_t ea, unsigned int bytes,
                           unsigned int tag)
{
    unsigned char *p = (unsigned char *)ls;
    while (bytes != 0u) {
        unsigned int n = bytes > 16384u ? 16384u : bytes;
        mfc_get(p, ea, n, tag, 0u, 0u);
        p += n;
        ea += n;
        bytes -= n;
    }
}

static inline void put_raw(const void *ls, uint64_t ea, unsigned int bytes,
                           unsigned int tag)
{
    const unsigned char *p = (const unsigned char *)ls;
    while (bytes != 0u) {
        unsigned int n = bytes > 16384u ? 16384u : bytes;
        mfc_put((void *)p, ea, n, tag, 0u, 0u);
        p += n;
        ea += n;
        bytes -= n;
    }
}

/* Return the byte offset of the requested data in the destination buffer. */
static inline unsigned int get_span(void *ls, uint64_t ea,
                                    unsigned int bytes, unsigned int tag)
{
    uint64_t base = ea & ~(uint64_t)15;
    unsigned int skip = (unsigned int)(ea - base);
    unsigned int bytes_aligned = (bytes + skip + 15u) & ~15u;
    get_raw(ls, base, bytes_aligned, tag);
    return skip;
}

static inline void put_span(const void *src, uint64_t ea, unsigned int bytes,
                            void *staging)
{
    uint64_t base = ea & ~(uint64_t)15;
    unsigned int skip = (unsigned int)(ea - base);
    unsigned int bytes_aligned = (bytes + skip + 15u) & ~15u;

    if (skip != 0u || (bytes & 15u) != 0u) {
        get_raw(staging, base, bytes_aligned, TAG_CONTROL);
        wait_tag(TAG_CONTROL);
        __builtin_memcpy((unsigned char *)staging + skip, src, bytes);
        put_raw(staging, base, bytes_aligned, TAG_CONTROL);
    } else {
        put_raw(src, base, bytes_aligned, TAG_CONTROL);
    }
    wait_tag(TAG_CONTROL);
}

static inline void issue_entries(uint32_t first, unsigned int count,
                                 unsigned int buffer, uint64_t val_ea,
                                 uint64_t col_ea)
{
    unsigned int bytes = count * 4u;
    unsigned int tag = buffer == 0u ? TAG_STREAM0 : TAG_STREAM1;
    uint64_t offset = (uint64_t)first << 2;
    get_span(val_store[buffer], val_ea + offset, bytes, tag);
    get_span(col_store[buffer], col_ea + offset, bytes, tag);
}

int cb_kernel(const cb_ctrl_t *c)
{
    uint32_t n = (uint32_t)c->n;
    uint32_t spe = c->spe_index;
    uint32_t nspe = c->spe_count;
    uint64_t group_begin, group_count;
    uint32_t row_begin, row_end;
    uint64_t rp_ea = c->ea_in[0];
    uint64_t col_ea = c->ea_in[1];
    uint64_t val_ea = c->ea_in[2];
    uint64_t x_ea = c->ea_in[3];
    uint64_t out_ea = c->ea_out[0];

    /* Internal row boundaries are multiples of four.  Thus, with the normal
       aligned output allocation, adjacent SPEs never read/modify/write the
       same boundary cache line. */
    cb_slice(((uint64_t)n + 3u) >> 2, spe, nspe,
             &group_begin, &group_count);
    row_begin = (uint32_t)(group_begin << 2);
    {
        uint64_t end = (group_begin + group_count) << 2;
        row_end = end < (uint64_t)n ? (uint32_t)end : n;
    }
    if (row_begin >= row_end)
        return 0;

    {
        uint32_t tile_lo;
        for (tile_lo = 0u; tile_lo < n; tile_lo += X_TILE) {
            uint32_t tile_width = n - tile_lo;
            uint32_t r0;
            unsigned int x_skip;
            const float *x;
            int whole_x;

            if (tile_width > X_TILE)
                tile_width = X_TILE;
            whole_x = (tile_lo == 0u && tile_width == n);

            x_skip = get_span(x_store, x_ea + ((uint64_t)tile_lo << 2),
                              tile_width * 4u, TAG_CONTROL);
            wait_tag(TAG_CONTROL);
            x = (const float *)(void *)(x_store + x_skip);

            for (r0 = row_begin; r0 < row_end; r0 += ROW_BLOCK) {
                uint32_t nr = row_end - r0;
                uint32_t nnz_begin, nnz_end;
                unsigned int rp_skip;
                const uint32_t *rp;
                float *y;
                uint64_t block_out_ea;
                unsigned int out_bytes;

                if (nr > ROW_BLOCK)
                    nr = ROW_BLOCK;

                rp_skip = get_span(rp_store,
                                   rp_ea + ((uint64_t)r0 << 2),
                                   (nr + 1u) * 4u, TAG_CONTROL);
                block_out_ea = out_ea + ((uint64_t)r0 << 2);
                out_bytes = nr * 4u;

                if (tile_lo == 0u) {
                    __builtin_memset(y_store, 0, out_bytes);
                    y = (float *)(void *)y_store;
                } else {
                    unsigned int y_skip = get_span(y_store, block_out_ea,
                                                   out_bytes, TAG_CONTROL);
                    y = (float *)(void *)(y_store + y_skip);
                }
                wait_tag(TAG_CONTROL);
                rp = (const uint32_t *)(void *)(rp_store + rp_skip);
                nnz_begin = rp[0];
                nnz_end = rp[nr];

                if (nnz_begin < nnz_end) {
                    uint32_t pos = nnz_begin;
                    uint32_t row = 0u;
                    unsigned int buffer = 0u;
                    unsigned int first_count = nnz_end - pos;
                    if (first_count > ENTRY_BLOCK)
                        first_count = ENTRY_BLOCK;
                    issue_entries(pos, first_count, buffer, val_ea, col_ea);

                    while (pos < nnz_end) {
                        uint32_t chunk_first = pos;
                        uint32_t count = nnz_end - chunk_first;
                        uint32_t chunk_end;
                        uint32_t cur;
                        unsigned int next_count;
                        unsigned int tag = buffer == 0u ? TAG_STREAM0 : TAG_STREAM1;
                        unsigned int val_skip, col_skip;
                        const float *values;
                        const uint32_t *columns;

                        if (count > ENTRY_BLOCK)
                            count = ENTRY_BLOCK;
                        chunk_end = chunk_first + count;
                        pos = chunk_end;
                        if (pos < nnz_end) {
                            next_count = nnz_end - pos;
                            if (next_count > ENTRY_BLOCK)
                                next_count = ENTRY_BLOCK;
                            issue_entries(pos, next_count, buffer ^ 1u,
                                          val_ea, col_ea);
                        }

                        wait_tag(tag);
                        val_skip = (unsigned int)
                            ((val_ea + ((uint64_t)chunk_first << 2)) & 15u);
                        col_skip = (unsigned int)
                            ((col_ea + ((uint64_t)chunk_first << 2)) & 15u);
                        values = (const float *)(void *)
                            (val_store[buffer] + val_skip);
                        columns = (const uint32_t *)(void *)
                            (col_store[buffer] + col_skip);
                        cur = chunk_first;

                        while (cur < chunk_end) {
                            uint32_t entry_end;
                            uint32_t row_limit;
                            unsigned int offset, count_row, j;
                            const float *vv;
                            const uint32_t *cc;
                            float sum = 0.0f;

                            while (row < nr && rp[row + 1u] <= cur)
                                ++row;
                            if (row >= nr)
                                break;
                            row_limit = rp[row + 1u];
                            entry_end = row_limit < chunk_end ? row_limit : chunk_end;
                            offset = cur - chunk_first;
                            count_row = entry_end - cur;
                            vv = values + offset;
                            cc = columns + offset;

                            if (whole_x) {
                                for (j = 0u; j < count_row; ++j)
                                    sum += vv[j] * x[cc[j]];
                            } else {
                                for (j = 0u; j < count_row; ++j) {
                                    uint32_t q = cc[j] - tile_lo;
                                    if (q < tile_width)
                                        sum += vv[j] * x[q];
                                }
                            }
                            y[row] += sum;
                            cur = entry_end;
                        }
                        buffer ^= 1u;
                    }
                }

                /* val_store is idle here and is large enough for the aligned
                   output span, including read/modify/write edge bytes. */
                put_span(y, block_out_ea, out_bytes, val_store[0]);
            }
        }
    }
    return 0;
}
