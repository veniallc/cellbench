#include "cb_ctrl.h"
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>
#include <string.h>

#define NBUF 4
#define CHUNK 4092u                 /* 16368 bytes, plus an alignment block */
#define IN_SIZE 16384u
#define OUT_STRIDE 16400u
#define READY_WORD 0x50534e31u

static unsigned char inbuf[NBUF][IN_SIZE] __attribute__((aligned(128)));
static unsigned char outbuf[NBUF][OUT_STRIDE] __attribute__((aligned(128)));

typedef vector unsigned int v_u32;
typedef vector unsigned char v_u8;

static inline void wait_tag(unsigned int tag)
{
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
}

static inline void wait_tags(unsigned int mask)
{
    mfc_write_tag_mask(mask);
    mfc_read_tag_status_all();
}

static inline void get_input_chunk(void *dst, uint64_t ea_in,
                                   uint64_t index, unsigned int count,
                                   unsigned int tag)
{
    uint64_t addr = ea_in + (index << 2);
    uint64_t base = addr & ~15ull;
    unsigned int skip = (unsigned int)(addr - base);
    unsigned int bytes = count << 2;
    unsigned int size = (skip + bytes + 15u) & ~15u;
    mfc_get(dst, base, size, tag, 0, 0);
}

static inline v_u8 realign_pattern(unsigned int skip)
{
    const v_u8 sequence = { 0, 1, 2, 3, 4, 5, 6, 7,
                            8, 9, 10, 11, 12, 13, 14, 15 };
    return spu_add(sequence, spu_splats((unsigned char)skip));
}

static inline v_u32 local_scan(v_u32 v)
{
    v = spu_add(v, spu_slqwbyte(v, 4));
    v = spu_add(v, spu_slqwbyte(v, 8));
    return v;
}

static inline v_u32 broadcast_last(v_u32 v)
{
    const v_u8 last = { 12, 13, 14, 15, 12, 13, 14, 15,
                        12, 13, 14, 15, 12, 13, 14, 15 };
    return spu_shuffle(v, v, last);
}

static inline void sum_buffer(const unsigned char *src, unsigned int skip,
                              unsigned int count, v_u32 acc[4],
                              uint32_t *tail_sum)
{
    const v_u32 *p = (const v_u32 *)src;
    v_u8 pattern = realign_pattern(skip);
    unsigned int nv = count >> 2;
    unsigned int j = 0;

    while (j + 4u <= nv) {
        v_u32 v0 = spu_shuffle(p[j],     p[j + 1], pattern);
        v_u32 v1 = spu_shuffle(p[j + 1], p[j + 2], pattern);
        v_u32 v2 = spu_shuffle(p[j + 2], p[j + 3], pattern);
        v_u32 v3 = spu_shuffle(p[j + 3], p[j + 4], pattern);
        acc[0] = spu_add(acc[0], v0);
        acc[1] = spu_add(acc[1], v1);
        acc[2] = spu_add(acc[2], v2);
        acc[3] = spu_add(acc[3], v3);
        j += 4;
    }
    while (j < nv) {
        v_u32 v = spu_shuffle(p[j], p[j + 1], pattern);
        acc[0] = spu_add(acc[0], v);
        ++j;
    }

    src += skip + (nv << 4);
    for (j = nv << 2; j < count; ++j) {
        uint32_t x;
        __builtin_memcpy(&x, src, 4);
        *tail_sum += x;
        src += 4;
    }
}

/* src is a DMA image, dst is 16-byte aligned, and running is the prefix
   immediately before the first live element in src. */
static inline void scan_buffer(const unsigned char *src, unsigned int skip,
                               unsigned int count, unsigned char *dst,
                               uint32_t *running)
{
    const v_u32 *p = (const v_u32 *)src;
    v_u32 *d = (v_u32 *)dst;
    v_u8 pattern = realign_pattern(skip);
    v_u32 carry = spu_splats((unsigned int)*running);
    unsigned int nv = count >> 2;
    unsigned int j = 0;

    while (j + 4u <= nv) {
        v_u32 v0 = local_scan(spu_shuffle(p[j],     p[j + 1], pattern));
        v_u32 v1 = local_scan(spu_shuffle(p[j + 1], p[j + 2], pattern));
        v_u32 v2 = local_scan(spu_shuffle(p[j + 2], p[j + 3], pattern));
        v_u32 v3 = local_scan(spu_shuffle(p[j + 3], p[j + 4], pattern));

        v0 = spu_add(v0, carry);
        carry = broadcast_last(v0);
        d[j] = v0;
        v1 = spu_add(v1, carry);
        carry = broadcast_last(v1);
        d[j + 1] = v1;
        v2 = spu_add(v2, carry);
        carry = broadcast_last(v2);
        d[j + 2] = v2;
        v3 = spu_add(v3, carry);
        carry = broadcast_last(v3);
        d[j + 3] = v3;
        j += 4;
    }
    while (j < nv) {
        v_u32 v = local_scan(spu_shuffle(p[j], p[j + 1], pattern));
        v = spu_add(v, carry);
        carry = broadcast_last(v);
        d[j] = v;
        ++j;
    }

    {
        uint32_t r = spu_extract(carry, 0);
        unsigned int done = nv << 2;
        src += skip + (nv << 4);
        dst += nv << 4;
        while (done < count) {
            uint32_t x;
            __builtin_memcpy(&x, src, 4);
            r += x;
            __builtin_memcpy(dst, &r, 4);
            src += 4;
            dst += 4;
            ++done;
        }
        *running = r;
    }
}

static uint32_t first_pass(uint64_t ea_in, uint64_t begin, uint64_t count)
{
    unsigned int chunks = (unsigned int)((count + CHUNK - 1u) / CHUNK);
    unsigned int k, prime = chunks < NBUF ? chunks : NBUF;
    v_u32 acc[4] = { spu_splats(0u), spu_splats(0u),
                     spu_splats(0u), spu_splats(0u) };
    uint32_t tail_sum = 0;

    for (k = 0; k < prime; ++k) {
        uint64_t left = count - (uint64_t)k * CHUNK;
        unsigned int n = left > CHUNK ? CHUNK : (unsigned int)left;
        get_input_chunk(inbuf[k], ea_in, begin + (uint64_t)k * CHUNK, n, k);
    }

    for (k = 0; k < chunks; ++k) {
        unsigned int slot = k & (NBUF - 1u);
        uint64_t left = count - (uint64_t)k * CHUNK;
        unsigned int n = left > CHUNK ? CHUNK : (unsigned int)left;
        uint64_t addr = ea_in + ((begin + (uint64_t)k * CHUNK) << 2);
        unsigned int skip = (unsigned int)(addr & 15u);
        unsigned int next = k + NBUF;

        wait_tag(slot);
        sum_buffer(inbuf[slot], skip, n, acc, &tail_sum);
        if (next < chunks) {
            uint64_t nleft = count - (uint64_t)next * CHUNK;
            unsigned int nn = nleft > CHUNK ? CHUNK : (unsigned int)nleft;
            get_input_chunk(inbuf[slot], ea_in,
                            begin + (uint64_t)next * CHUNK, nn, slot);
        }
    }

    acc[0] = spu_add(acc[0], acc[1]);
    acc[2] = spu_add(acc[2], acc[3]);
    acc[0] = spu_add(acc[0], acc[2]);
    return tail_sum + spu_extract(acc[0], 0) + spu_extract(acc[0], 1)
                    + spu_extract(acc[0], 2) + spu_extract(acc[0], 3);
}

/* Form the bytes preceding this SPE's first output element in its first
   output DMA block.  At an interior partition those bytes belong to the
   preceding SPE.  Recomputing them avoids a racy read/modify/write of a
   block shared by two SPEs. */
static void make_left_bytes(unsigned char left[16], const cb_ctrl_t *c,
                            uint64_t begin, uint32_t prefix,
                            unsigned int skip)
{
    unsigned int spe = c->spe_index;
    uint64_t ea_out = c->ea_out[0] + (begin << 2);

    if (spe == 0) {
        mfc_get(left, ea_out & ~15ull, 16, 15, 0, 0);
        wait_tag(15);
    } else {
        unsigned int m = (skip + 3u) >> 2;
        unsigned int j, size, iskip;
        uint64_t addr = c->ea_in[0] + ((begin - m) << 2);
        uint64_t base = addr & ~15ull;
        unsigned char image[32] __attribute__((aligned(16)));
        uint32_t values[4];
        unsigned char stream[16];

        iskip = (unsigned int)(addr - base);
        size = (iskip + (m << 2) + 15u) & ~15u;
        mfc_get(image, base, size, 15, 0, 0);
        wait_tag(15);

        values[m - 1u] = prefix;
        for (j = 1; j < m; ++j) {
            uint32_t x;
            __builtin_memcpy(&x, image + iskip + ((m - j) << 2), 4);
            values[m - 1u - j] = values[m - j] - x;
        }
        for (j = 0; j < m; ++j)
            __builtin_memcpy(stream + (j << 2), &values[j], 4);
        __builtin_memcpy(left, stream + (m << 2) - skip, skip);
    }
}

static void second_pass(const cb_ctrl_t *c, uint64_t begin, uint64_t count,
                        uint32_t running)
{
    uint64_t ea_in = c->ea_in[0];
    uint64_t out_start = c->ea_out[0] + (begin << 2);
    unsigned int chunks = (unsigned int)((count + CHUNK - 1u) / CHUNK);
    unsigned int k, prime = chunks < NBUF ? chunks : NBUF;
    unsigned int left_skip = (unsigned int)(out_start & 15u);
    unsigned char left[16] __attribute__((aligned(16)));
    unsigned char carry[16];
    unsigned int carry_count = 0;
    uint64_t last_base = 0;
    unsigned int last_put = 0;

    if (left_skip)
        make_left_bytes(left, c, begin, running, left_skip);

    for (k = 0; k < prime; ++k) {
        uint64_t left_count = count - (uint64_t)k * CHUNK;
        unsigned int n = left_count > CHUNK ? CHUNK : (unsigned int)left_count;
        get_input_chunk(inbuf[k], ea_in, begin + (uint64_t)k * CHUNK, n, k);
    }

    for (k = 0; k < chunks; ++k) {
        unsigned int slot = k & (NBUF - 1u);
        uint64_t done_elements = (uint64_t)k * CHUNK;
        uint64_t left_count = count - done_elements;
        unsigned int n = left_count > CHUNK ? CHUNK : (unsigned int)left_count;
        unsigned int bytes = n << 2;
        uint64_t input_addr = ea_in + ((begin + done_elements) << 2);
        unsigned int input_skip = (unsigned int)(input_addr & 15u);
        uint64_t current_out = out_start + (done_elements << 2);
        uint64_t output_base = current_out & ~15ull;
        unsigned int output_skip = (unsigned int)(current_out - output_base);
        unsigned int put_size = (output_skip + bytes) & ~15u;
        unsigned int new_carry = output_skip + bytes - put_size;
        unsigned int next = k + NBUF;
        unsigned char *o = outbuf[slot];

        /* The output tag also protects this buffer from its previous put. */
        wait_tags((1u << slot) | (1u << (8 + slot)));

        if (output_skip) {
            if (k == 0)
                __builtin_memcpy(o, left, output_skip);
            else
                __builtin_memcpy(o, carry, output_skip);
        }

        scan_buffer(inbuf[slot], input_skip, n, o + 16, &running);
        if (new_carry)
            __builtin_memcpy(carry, o + 16 + bytes - new_carry, new_carry);
        carry_count = new_carry;

        /* Shift the packed result over its arbitrary byte alignment.  The
           first 16 bytes remain available for the carried prefix. */
        memmove(o + output_skip, o + 16, bytes);

        if (put_size)
            mfc_put(o, output_base, put_size, 8 + slot, 0, 0);
        last_base = output_base;
        last_put = put_size;

        if (next < chunks) {
            uint64_t nl = count - (uint64_t)next * CHUNK;
            unsigned int nn = nl > CHUNK ? CHUNK : (unsigned int)nl;
            get_input_chunk(inbuf[slot], ea_in,
                            begin + (uint64_t)next * CHUNK, nn, slot);
        }
    }

    wait_tags(0x0f00u);

    /* An interior final partial block is written by the following SPE as
       part of its first block.  Only the last SPE owns the global tail. */
    if (carry_count && c->spe_index + 1u == c->spe_count) {
        unsigned char tail[16] __attribute__((aligned(16)));
        uint64_t ea = last_base + last_put;
        mfc_get(tail, ea, 16, 15, 0, 0);
        wait_tag(15);
        __builtin_memcpy(tail, carry, carry_count);
        mfc_put(tail, ea, 16, 15, 0, 0);
        wait_tag(15);
    }
}

int cb_kernel(const cb_ctrl_t *c)
{
    struct slot {
        uint32_t total;
        uint32_t ready;
        uint32_t pad[2];
    };
    struct slot own __attribute__((aligned(16)));
    volatile struct slot table[CB_MAX_SPE] __attribute__((aligned(16)));
    uint64_t n = c->n, begin, count, base, rem;
    uint32_t total, prefix = 0;
    unsigned int spe = c->spe_index, nspe = c->spe_count;
    unsigned int i;

    if (nspe == 0)
        return 0;
    base = n / nspe;
    rem = n % nspe;
    count = base + (spe < rem ? 1u : 0u);
    begin = (uint64_t)spe * base + (spe < rem ? spe : rem);

    total = count ? first_pass(c->ea_in[0], begin, count) : 0;

    own.total = total;
    own.ready = READY_WORD;
    own.pad[0] = own.pad[1] = 0;
    mfc_put(&own, c->ea_scratch + spe * 16u, 16, 15, 0, 0);
    wait_tag(15);

    if (spe) {
        for (;;) {
            int ready = 1;
            prefix = 0;
            mfc_get((void *)table, c->ea_scratch, nspe * 16u, 15, 0, 0);
            wait_tag(15);
            for (i = 0; i < spe; ++i) {
                if (table[i].ready != READY_WORD) {
                    ready = 0;
                    break;
                }
                prefix += table[i].total;
            }
            if (ready)
                break;
        }
    }

    if (count)
        second_pass(c, begin, count, prefix);
    return 0;
}
