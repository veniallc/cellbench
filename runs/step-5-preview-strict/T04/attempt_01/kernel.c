/* T04 SGEMM for Cell SPU.
 *
 * C[i,j] = sum_t A[i,t]*B[t,j], row-major float.
 *
 * Rows of C (and thus A) are partitioned across SPEs.  B (k x n) is the big
 * reused matrix, so the output is tiled in row blocks of R rows: a B row is
 * fetched once and reused across all R accumulators (R-way register blocking).
 *
 * Per row block:
 *   - the A slab (R contiguous rows, k floats each) is prefetched once, split
 *     in <=16 KiB chunks, then waited for;
 *   - B rows are streamed through a 2-slot prefetch queue so the DMA of B row
 *     t+1 overlaps the SIMD multiply-accumulate of B row t;
 *   - the inner update is a contiguous whole-vector `acc += a * B` sweep over
 *     n/4 lanes, with the broadcast scalar A[r][t] kept in a register.
 *
 * B rows and C rows are 16-byte aligned (n is a multiple of 4, base addresses
 * are 16-byte aligned), so every DMA is a multiple of 16 bytes.
 */

#include <cb_kernel.h>
#include <spu_intrinsics.h>
#include <spu_mfcio.h>

typedef float v4sf __attribute__((vector_size(16)));

#define R     8              /* output rows per register block           */
#define MAXNV 256            /* supports n up to 1024 (n/4 <= 256)       */
#define MAXK  1024

#define TAG_A  0             /* A-slab prefetch / C-store tag            */
#define TAG_B  1             /* B-row prefetch tag                       */

static v4sf    bstore[2][MAXNV] __attribute__((aligned(16)));
static v4sf    cacc[R][MAXNV]   __attribute__((aligned(16)));
static float   arow[MAXK * R]   __attribute__((aligned(16)));

int cb_kernel(const cb_ctrl_t *c)
{
    const uint64_t m  = c->m;
    const uint64_t n  = c->n;
    const uint64_t k  = c->k;
    const uint64_t eaA = c->ea_in[0];
    const uint64_t eaB = c->ea_in[1];
    const uint64_t eaC = c->ea_out[0];
    const uint32_t nspe = c->spe_count;
    const uint32_t ispe = c->spe_index;

    if (nspe == 0u || m == 0u || n == 0u || k == 0u)
        return 0;

    const uint32_t nv   = (uint32_t)(n >> 2);         /* 16-byte rows of C */
    const unsigned  bpb = (unsigned)(n << 2);        /* bytes per B/C row */

    if ((n & 3u) != 0u || nv > MAXNV || k > MAXK)
        return -1;

    /* row partition: SPE ispe owns C/A rows [r0, r0+cnt) */
    const uint64_t base = m / nspe;
    const uint64_t rem  = m % nspe;
    const uint64_t cnt  = base + (ispe < rem ? 1u : 0u);
    const uint64_t r0   = (uint64_t)ispe * base + (ispe < rem ? ispe : rem);

    for (uint64_t rb = 0; rb < cnt; rb += R) {
        const uint32_t realR = (rb + R <= cnt) ? R : (uint32_t)(cnt - rb);
        const uint64_t i0    = r0 + rb;

        /* --- prefetch A slab: realR rows of k floats (<=16 KiB chunks) --- */
        {
            const uint64_t ea = eaA + i0 * k * 4u;
            uint32_t len      = (uint32_t)(realR * k * 4u);
            uint32_t off      = 0u;
            while (len) {
                uint32_t chunk = len > 16384u ? 16384u : len;
                mfc_get((char *)arow + off, ea + off, chunk, TAG_A, 0, 0);
                off += chunk;
                len -= chunk;
            }
            mfc_write_tag_mask(1u << TAG_A);
            mfc_read_tag_status_all();
        }

        /* --- zero the realR row accumulators --- */
        for (uint32_t r = 0; r < realR; ++r)
            for (uint32_t v = 0; v < nv; ++v)
                cacc[r][v] = (v4sf){ 0.0f, 0.0f, 0.0f, 0.0f };

        /* --- stream B rows through a 2-slot prefetch pipeline --- */
        {
            const uint64_t eb = eaB;

            /* prime B row 0 into slot 0 and wait for it */
            mfc_get(bstore[0], eb, bpb, TAG_B, 0, 0);
            mfc_write_tag_mask(1u << TAG_B);
            mfc_read_tag_status_all();

            for (uint64_t t = 0; t < k; ++t) {
                const uint32_t cur  = (uint32_t)(t & 1u);
                const int      nxt  = (t + 1u < k);

                /* issue prefetch of B row t+1 into the other slot */
                if (nxt)
                    mfc_get(bstore[cur ^ 1u], eb + (t + 1u) * bpb, bpb,
                            TAG_B, 0, 0);

                /* multiply-accumulate B row t (resident) into all R rows */
                {
                    const v4sf *__restrict__ brow = bstore[cur];
                    for (uint32_t r = 0; r < realR; ++r) {
                        const float   av  = arow[r * k + t];
                        const v4sf    avs = (v4sf){ av, av, av, av };
                        v4sf *__restrict__ crow = cacc[r];
                        for (uint32_t v = 0; v < nv; ++v)
                            crow[v] += avs * brow[v];
                    }
                }

                if (nxt) {
                    mfc_write_tag_mask(1u << TAG_B);
                    mfc_read_tag_status_all();
                }
            }
        }

        /* --- store the realR rows of C (each a 16-byte multiple) --- */
        for (uint32_t r = 0; r < realR; ++r) {
            mfc_put(cacc[r], eaC + (i0 + r) * n * 4u, bpb, TAG_A, 0, 0);
            mfc_write_tag_mask(1u << TAG_A);
            mfc_read_tag_status_all();
        }
    }

    return 0;
}
