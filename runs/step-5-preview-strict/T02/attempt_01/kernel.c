/* T02 "Sum" - Cell Broadband Engine SPE kernel (spu-gcc 9.5.0)
 *
 * Each SPE sums its slice of the input float array x with block accumulation
 * (at most 4096 elements accumulated per lane block; a finished block is
 * folded into the running partial) and publishes that float partial into the
 * 16-byte slot ea_out[0] + spe_index*16.  The harness adds the six partials
 * in double after the timed window.
 *
 * Design
 * ------
 *  * The input effective address may be aligned to 1 byte, but every DMA
 *    effective and local address must be 16-byte aligned, so each transfer is
 *    issued from the enclosing aligned block; the live bytes are then copied
 *    into a 16-byte aligned staging buffer with __builtin_memcpy so the
 *    summation only ever sees aligned quadwords.
 *  * Every chunk carries a multiple of 16 elements (except the final,
 *    terminating one), so the 4096-element block boundaries always land on a
 *    group boundary and one comparison per 16 elements is enough to flush.
 *  * Transfers are double buffered (two DMA buffers + two staging buffers):
 *    the next chunk is fetched and realigned while the current one is summed,
 *    hiding latency behind the memory-bound summation.
 *  * Element sums are kept in four independent vector lanes so the float add
 *    latency does not throttle the loop; the four lanes of a finished block
 *    are reduced and folded into the partial.  The resulting rounding error
 *    stays far inside the task tolerance ((4096 + ceil(log2 n) + 8)*2^-23*A).
 */

#include <cb_kernel.h>
#include <spu_intrinsics.h>
#include <spu_mfcio.h>

#define TAG0  0u
#define TAG1  1u
#define TM0   (1u << TAG0)
#define TM1   (1u << TAG1)

#define BUFBYTES  16448u      /* 16 KiB + slack for the read-ahead      */
#define CAPBYTES  16352u      /* off + 4*cap is bounded by this         */
#define BLK       4096u       /* max elements accumulated per block    */

/* DMA targets, 128-byte aligned */
static unsigned char fbuf[2][BUFBYTES] __attribute__((aligned(128)));
/* aligned staging buffers the summation reads from */
static unsigned char sbuf[2][BUFBYTES] __attribute__((aligned(128)));
static unsigned char obuf[16] __attribute__((aligned(16)));

static inline void wait_mask(unsigned int m)
{
    mfc_write_tag_mask(m);
    mfc_read_tag_status_all();
}

static inline float f32(unsigned int u)
{
    union { unsigned int u; float f; } x;
    x.u = u;
    return x.f;
}

/* reduce the four lanes of a vector accumulator */
static inline float lanes_sum(vector float v)
{
    union { vector float v; float f[4]; } x;
    x.v = v;
    return x.f[0] + x.f[1] + x.f[2] + x.f[3];
}

/* fold the current block into the partial */
#define CB_FLUSH()                                                      \
    do {                                                                \
        vector float r = spu_add(spu_add(a0, a1), spu_add(a2, a3));     \
        partial += lanes_sum(r) + blk;                                  \
        a0 = a1 = a2 = a3 = spu_splats(0.f);                            \
        blk = 0.f;                                                      \
        inblk = 0;                                                      \
    } while (0)

int cb_kernel(const cb_ctrl_t *c)
{
    uint64_t n = c->n;
    uint32_t spe = c->spe_index;
    uint64_t begin = 0, count = 0;
    float partial = 0.f;

    cb_slice(n, spe, c->spe_count, &begin, &count);

    if (count != 0) {
        unsigned long long ea   = (unsigned long long)c->ea_in[0] + (begin << 2);
        uint64_t remain         = count;
        unsigned int bi         = 0;
        unsigned int cnt, off;
        unsigned long long base = ea & ~15ull;
        size_t size;
        unsigned int cap;

        /* block state, kept across chunks */
        vector float a0 = spu_splats(0.f), a1 = spu_splats(0.f);
        vector float a2 = spu_splats(0.f), a3 = spu_splats(0.f);
        float blk = 0.f;
        unsigned int inblk = 0;

        off = (unsigned int)(ea - base);
        cap = ((CAPBYTES - off) / 4u) & ~15u;
        cnt = (remain < (uint64_t)cap) ? (unsigned int)remain : cap;
        size = ((size_t)off + ((size_t)cnt << 2) + 15u) & ~(size_t)15u;

        mfc_get(fbuf[0], base, (unsigned int)size, TAG0, 0, 0);
        wait_mask(TM0);

        for (;;) {
            unsigned int have_next = 0, ncnt = 0, noff = 0, done = cnt;
            unsigned long long nea = 0;

            if (remain > (uint64_t)cnt) {
                uint64_t r = remain - cnt;
                unsigned long long ne = ea + ((unsigned long long)cnt << 2);
                unsigned long long nb = ne & ~15ull;
                unsigned int ncap;

                noff = (unsigned int)(ne - nb);
                ncap = ((CAPBYTES - noff) / 4u) & ~15u;
                ncnt = (r < (uint64_t)ncap) ? (unsigned int)r : ncap;
                nea  = ne;

                mfc_get(fbuf[bi ^ 1], nb,
                        (unsigned int)(((size_t)noff + ((size_t)ncnt << 2)
                                        + 15u) & ~(size_t)15u), TAG1, 0, 0);
                have_next = 1;
            }

            /* ---- sum cnt floats of the current chunk ---- */
            {
                const vector float *q;
                unsigned int n4 = cnt >> 2;
                unsigned int tail = cnt & 3u;
                unsigned int i = 0;

                if (off != 0) {
                    __builtin_memcpy(sbuf[bi], fbuf[bi] + off,
                                     (size_t)cnt << 2);
                    q = (const vector float *)sbuf[bi];
                } else {
                    q = (const vector float *)fbuf[bi];
                }

                for (; i + 4 <= n4; i += 4) {
                    a0 = spu_add(a0, q[0]);
                    a1 = spu_add(a1, q[1]);
                    a2 = spu_add(a2, q[2]);
                    a3 = spu_add(a3, q[3]);
                    q += 4;
                    inblk += 16u;
                    if (inblk >= BLK)
                        CB_FLUSH();
                }
                for (; i < n4; i++, q++) {
                    a0 = spu_add(a0, q[0]);
                    inblk += 4u;
                    if (inblk >= BLK)
                        CB_FLUSH();
                }
                if (tail) {
                    vector unsigned int u = (vector unsigned int)q[0];
                    blk += f32(spu_extract(u, 0));
                    if (tail > 1)
                        blk += f32(spu_extract(u, 1));
                    if (tail > 2)
                        blk += f32(spu_extract(u, 2));
                    inblk += tail;
                }
            }
#undef CB_FLUSH

            if (!have_next)
                break;

            wait_mask(TM1);
            bi  ^= 1u;
            ea   = nea;
            off  = noff;
            cnt  = ncnt;
            remain -= done;
            if (remain == 0)
                break;
        }

        /* trailing (incomplete) block */
        {
            vector float r = spu_add(spu_add(a0, a1), spu_add(a2, a3));
            partial += lanes_sum(r) + blk;
        }
    }

    /* publish this SPE's 16-byte partial slot (always written) */
    __builtin_memcpy(obuf, &partial, 4);
    __builtin_memset(obuf + 4, 0, 12);
    mfc_put(obuf, c->ea_out[0] + ((unsigned long long)spe << 4), 16,
            TAG0, 0, 0);
    wait_mask(TM0);

    return 0;
}
