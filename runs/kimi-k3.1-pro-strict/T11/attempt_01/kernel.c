#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>
#include <string.h>

#define DMA_CHUNK 16384u

static unsigned char g_inbuf[2][DMA_CHUNK] __attribute__((aligned(128)));
static uint32_t g_hist[256][16] __attribute__((aligned(128)));
static uint32_t g_out[256] __attribute__((aligned(128)));
static unsigned char g_outdma[1040] __attribute__((aligned(128)));

typedef uint32_t alias_u32 __attribute__((may_alias));

#define INC_BYTE(v, bank) do {                 \
    uint32_t ib_v_ = (uint32_t)(v);            \
    g_hist[ib_v_ & 255u][bank]++;              \
} while (0)

#define INC_WORD(w, bank) do {                 \
    uint32_t iw_w_ = (w);                      \
    INC_BYTE(iw_w_,       (bank));             \
    INC_BYTE(iw_w_ >> 8,  (bank) + 1);         \
    INC_BYTE(iw_w_ >> 16, (bank) + 2);         \
    INC_BYTE(iw_w_ >> 24, (bank) + 3);         \
} while (0)

static void count_general(const unsigned char *p, uint32_t len)
{
    uint32_t lane = 0;

    while (len && ((uintptr_t)p & 3u)) {
        INC_BYTE(*p, lane);
        lane = (lane + 1) & 15u;
        ++p;
        --len;
    }

    {
        const alias_u32 *w = (const alias_u32 *)p;
        while (len >= 16u) {
            uint32_t w0 = w[0];
            uint32_t w1 = w[1];
            uint32_t w2 = w[2];
            uint32_t w3 = w[3];
            INC_WORD(w0, 0);
            INC_WORD(w1, 4);
            INC_WORD(w2, 8);
            INC_WORD(w3, 12);
            w += 4;
            len -= 16u;
        }
        p = (const unsigned char *)w;
    }

    while (len) {
        INC_BYTE(*p, lane);
        lane = (lane + 1) & 15u;
        ++p;
        --len;
    }
}

/* Return true only after checking every live byte. */
static int count_if_uniform(const unsigned char *p, uint32_t len)
{
    unsigned char value = p[0];
    vec_uchar16 acc = spu_splats((unsigned char)0);
    vec_uchar16 match = spu_splats(value);
    uint32_t original_len = len;

    while (len && ((uintptr_t)p & 15u)) {
        if (*p++ != value)
            return 0;
        --len;
    }

    if (len >= 16u) {
        const vec_uchar16 *v = (const vec_uchar16 *)p;
        uint32_t nv = len >> 4;
        uint32_t i;
        for (i = 0; i < nv; ++i)
            acc = spu_or(acc, spu_xor(v[i], match));
        p += (uintptr_t)nv << 4;
        len &= 15u;

        {
            vec_uint4 a = (vec_uint4)acc;
            if (spu_extract(a, 0) | spu_extract(a, 1) |
                spu_extract(a, 2) | spu_extract(a, 3))
                return 0;
        }
    }

    while (len) {
        if (*p++ != value)
            return 0;
        --len;
    }

    g_hist[value][0] += original_len;
    return 1;
}

static void count_block(const unsigned char *p, uint32_t len)
{
    if (!len)
        return;

    /* The leading test makes the overwhelmingly nonuniform case cheap. */
    if (len >= 16u && p[0] == p[1] && p[0] == p[2] && p[0] == p[3]) {
        if (count_if_uniform(p, len))
            return;
    }
    count_general(p, len);
}

int cb_kernel(const cb_ctrl_t *c)
{
    uint64_t begin, count;
    uint32_t i;

    memset(g_hist, 0, sizeof(g_hist));
    cb_slice(c->n, c->spe_index, c->spe_count, &begin, &count);

    if (count) {
        uint64_t ea = c->ea_in[0] + begin;
        uint64_t source = ea & ~15ull;
        uint32_t skip = (uint32_t)(ea - source);
        uint64_t dma_left = (count + skip + 15u) & ~15ull;
        uint64_t remaining = count;
        uint32_t cur = 0;
        uint32_t cur_size = dma_left > DMA_CHUNK ? DMA_CHUNK : (uint32_t)dma_left;
        uint32_t next_size = 0;

        mfc_get(g_inbuf[0], source, cur_size, 0, 0, 0);
        source += cur_size;
        dma_left -= cur_size;

        for (;;) {
            uint32_t available = cur_size - skip;
            uint32_t live = remaining < available ? (uint32_t)remaining : available;

            if (dma_left) {
                uint32_t next = cur ^ 1u;
                next_size = dma_left > DMA_CHUNK ? DMA_CHUNK : (uint32_t)dma_left;
                mfc_get(g_inbuf[next], source, next_size, next, 0, 0);
                source += next_size;
                dma_left -= next_size;
            }

            mfc_write_tag_mask(1u << cur);
            mfc_read_tag_status_all();
            count_block(g_inbuf[cur] + skip, live);

            remaining -= live;
            if (!remaining)
                break;
            cur ^= 1u;
            cur_size = next_size;
            skip = 0;
        }
    }

    /* Each vector lane is an independent partial total for one byte value. */
    for (i = 0; i < 256; ++i) {
        vec_uint4 *row = (vec_uint4 *)g_hist[i];
        vec_uint4 s01 = spu_add(row[0], row[1]);
        vec_uint4 s23 = spu_add(row[2], row[3]);
        ((vec_uint4 *)g_out)[i] = spu_add(s01, s23);
    }

    {
        uint64_t out_ea = c->ea_out[0] + (uint64_t)c->spe_index * 1024u;
        if (!(out_ea & 15ull)) {
            mfc_put(g_out, out_ea, 1024, 2, 0, 0);
        } else {
            uint64_t base = out_ea & ~15ull;
            uint32_t skip = (uint32_t)(out_ea - base);
            uint32_t bytes = (1024u + skip + 15u) & ~15u;
            mfc_get(g_outdma, base, bytes, 2, 0, 0);
            mfc_write_tag_mask(4);
            mfc_read_tag_status_all();
            memcpy(g_outdma + skip, g_out, 1024);
            mfc_put(g_outdma, base, bytes, 2, 0, 0);
        }
        mfc_write_tag_mask(4);
        mfc_read_tag_status_all();
    }

    return 0;
}
