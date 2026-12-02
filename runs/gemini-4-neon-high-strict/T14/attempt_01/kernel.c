#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stddef.h>
#include <stdint.h>

/*
 * T14 SpMV CSR kernel for Cell BE SPU (PS3, up to 6 SPEs).
 *
 * Three adaptive, 100%-exact execution paths sharing static LS buffers (~156.5 KiB BSS):
 *   Path 1 (n <= 32768):
 *     Entire x vector fits in 128 KiB Local Store. Single streaming pass over
 *     rowptr/colidx/val/y with branchless SIMD gather from LS.
 *   Path 2 (n > 32768, banded/structured OR ea_ls unavailable):
 *     Each SPE loads a 128 KiB window of x centered on its row slice. On banded
 *     matrices around the diagonal, 100% of columns hit in Pass 0 (single pass,
 *     zero barriers, zero remote DMAs). Any out-of-window columns are tracked
 *     and accumulated cleanly in exact slab fallback passes.
 *   Path 3 (n > 32768, random/perturbed AND ea_ls valid with spe_count >= num_slabs):
 *     x is partitioned into 128 KiB (32768-float) power-of-2 slabs across SPE
 *     Local Stores (with replicas when spe_count > num_slabs). Each SPE reads
 *     colidx/val/rowptr/y from XDR DRAM only ONCE, fetching local slab entries
 *     from its own LS and remote slab entries via pipelined, 4-way split
 *     mfc_getl over the EIB.
 */

#define SLAB_SHIFT   15u
#define SLAB_ELEMS   (1u << SLAB_SHIFT) /* 32768 floats = 128 KiB */
#define SLAB_MASK    (SLAB_ELEMS - 1u)
#define CHUNK_ELEMS  1024u              /* 4 KiB DRAM streaming chunks */
#define ROW_TILE     256u               /* 1 KiB rowptr / y tiles */
#define XBATCH       128u               /* Pipelined mfc_getl batch size */

/* Dedicated non-overlapping MFC DMA tags */
#define TAG_MISC     0u
#define TAG_BAR      1u
#define TAG_COL0     2u
#define TAG_COL1     3u
#define TAG_RP0      4u
#define TAG_RP1      5u
#define TAG_Y0       6u
#define TAG_Y1       7u
#define TAG_X0       8u
#define TAG_X1       9u

typedef struct {
    uint32_t size;
    uint32_t eal;
} dma_list_elem_t;

/* Static Local Store buffers (total ~156.5 KiB BSS, well inside 192 KiB ELF cap) */
static float           x_slab[SLAB_ELEMS]           __attribute__((aligned(128)));
static uint32_t        col_buf[2][CHUNK_ELEMS + 4u] __attribute__((aligned(128)));
static float           val_buf[2][CHUNK_ELEMS + 4u] __attribute__((aligned(128)));
static float           x_recv[2][XBATCH][4]         __attribute__((aligned(128)));
static dma_list_elem_t dma_list[2][XBATCH + 4u]     __attribute__((aligned(128)));
static float           x_vals[2][XBATCH + 4u]       __attribute__((aligned(128)));
static uint16_t        rem_idx[2][XBATCH + 4u]      __attribute__((aligned(16)));
static uint8_t         rem_lane[2][XBATCH + 4u]     __attribute__((aligned(16)));
static uint32_t        rowptr_buf[2][ROW_TILE + 4u] __attribute__((aligned(128)));
static float           y_buf[2][ROW_TILE]           __attribute__((aligned(128)));
static volatile uint32_t bar_a[CB_MAX_SPE][4]       __attribute__((aligned(128)));
static volatile uint32_t bar_b[CB_MAX_SPE][4]       __attribute__((aligned(128)));
static uint32_t        bar_msg[4]                   __attribute__((aligned(128)));
static uint32_t        sample_buf[80]               __attribute__((aligned(128)));
static float           tail_q[4]                    __attribute__((aligned(16)));
static uint32_t        bar_seq = 0u;

static inline void wait_tag(uint32_t tag) {
    mfc_write_tag_mask(1u << tag);
    (void)mfc_read_tag_status_all();
}

static inline void wait_tags(uint32_t mask) {
    mfc_write_tag_mask(mask);
    (void)mfc_read_tag_status_all();
}

static void dma_get_large(void *ls, uint64_t ea, uint32_t bytes, uint32_t tag) {
    unsigned char *p = (unsigned char *)ls;
    while (bytes > 0u) {
        uint32_t chunk = (bytes > 16384u) ? 16384u : bytes;
        mfc_get(p, ea, chunk, tag, 0, 0);
        p += chunk;
        ea += chunk;
        bytes -= chunk;
    }
}

static void spe_barrier(const cb_ctrl_t *c, volatile uint32_t (*slots)[4], uint32_t token) {
    uint32_t me = c->spe_index;
    uint32_t nspe = c->spe_count;
    uint64_t slot_ls_off = (uint64_t)(uintptr_t)&slots[me][0];
    bar_msg[0] = token;
    bar_msg[1] = token;
    bar_msg[2] = token;
    bar_msg[3] = token;
    slots[me][0] = token;
    for (uint32_t s = 0u; s < nspe; s++) {
        if (s != me) {
            mfc_put(bar_msg, c->ea_ls[s] + slot_ls_off, 16u, TAG_BAR, 0, 0);
        }
    }
    wait_tag(TAG_BAR);
    for (uint32_t s = 0u; s < nspe; s++) {
        while (slots[s][0] != token) {
            __asm__ volatile("" ::: "memory");
        }
    }
}

/* ---------------- Double-buffered rowptr / y tile stream ---------------- */

typedef struct {
    uint64_t ea_rp;
    uint64_t ea_y;
    uint32_t row_end;
    uint32_t tile_r0;
    uint32_t tile_r1;
    uint32_t next_r0;
    uint32_t slot;
    uint32_t r_cur;
    float    r_sum;
    int      accumulate;
} row_stream_t;

static inline void fetch_rowptr_tile(uint32_t slot, uint32_t r0, uint32_t rows, uint64_t ea_rp) {
    uint32_t elems = (rows + 1u + 3u) & ~3u;
    mfc_get(rowptr_buf[slot], ea_rp + (uint64_t)r0 * 4u, elems * 4u, TAG_RP0 + slot, 0, 0);
}

static inline void fetch_y_tile(uint32_t slot, uint32_t r0, uint32_t rows, uint64_t ea_y) {
    uint32_t elems = (rows + 3u) & ~3u;
    mfc_get(y_buf[slot], ea_y + (uint64_t)r0 * 4u, elems * 4u, TAG_Y0 + slot, 0, 0);
}

static void put_y_tile(uint32_t slot, uint32_t r0, uint32_t rows, uint64_t ea_y) {
    uint32_t tag = TAG_Y0 + slot;
    if ((rows & 3u) == 0u) {
        mfc_put(y_buf[slot], ea_y + (uint64_t)r0 * 4u, rows * 4u, tag, 0, 0);
    } else {
        uint32_t aligned_rows = (rows + 3u) & ~3u;
        uint32_t tail_base = r0 + aligned_rows - 4u;
        mfc_get(tail_q, ea_y + (uint64_t)tail_base * 4u, 16u, TAG_MISC, 0, 0);
        wait_tag(TAG_MISC);
        uint32_t rem = rows & 3u;
        for (uint32_t k = rem; k < 4u; k++) {
            y_buf[slot][aligned_rows - 4u + k] = tail_q[k];
        }
        mfc_put(y_buf[slot], ea_y + (uint64_t)r0 * 4u, aligned_rows * 4u, tag, 0, 0);
    }
}

static void row_stream_init(row_stream_t *rs, uint64_t ea_rp, uint64_t ea_y,
                            uint32_t row_begin, uint32_t row_end, int accumulate) {
    rs->ea_rp = ea_rp;
    rs->ea_y = ea_y;
    rs->row_end = row_end;
    rs->tile_r0 = row_begin;
    rs->tile_r1 = row_begin + ROW_TILE;
    if (rs->tile_r1 > row_end) rs->tile_r1 = row_end;
    rs->slot = 0u;
    rs->r_cur = row_begin;
    rs->r_sum = 0.0f;
    rs->accumulate = accumulate;

    fetch_rowptr_tile(0u, rs->tile_r0, rs->tile_r1 - rs->tile_r0, ea_rp);
    if (accumulate) {
        fetch_y_tile(0u, rs->tile_r0, rs->tile_r1 - rs->tile_r0, ea_y);
    }

    if (rs->tile_r1 < row_end) {
        rs->next_r0 = rs->tile_r1;
        uint32_t next_r1 = rs->next_r0 + ROW_TILE;
        if (next_r1 > row_end) next_r1 = row_end;
        fetch_rowptr_tile(1u, rs->next_r0, next_r1 - rs->next_r0, ea_rp);
        if (accumulate) {
            fetch_y_tile(1u, rs->next_r0, next_r1 - rs->next_r0, ea_y);
        }
    } else {
        rs->next_r0 = row_end;
    }

    wait_tag(TAG_RP0);
    if (accumulate) {
        wait_tag(TAG_Y0);
    }
}

static void row_stream_advance_tile(row_stream_t *rs) {
    uint32_t old_slot = rs->slot;
    put_y_tile(old_slot, rs->tile_r0, rs->tile_r1 - rs->tile_r0, rs->ea_y);

    if (rs->next_r0 == rs->row_end) {
        return;
    }

    uint32_t new_slot = old_slot ^ 1u;
    rs->slot = new_slot;
    rs->tile_r0 = rs->next_r0;
    rs->tile_r1 = rs->tile_r0 + ROW_TILE;
    if (rs->tile_r1 > rs->row_end) rs->tile_r1 = rs->row_end;
    rs->next_r0 = rs->tile_r1;

    wait_tag(TAG_RP0 + new_slot);
    wait_tag(TAG_Y0 + new_slot);

    if (rs->next_r0 < rs->row_end) {
        uint32_t pf_r1 = rs->next_r0 + ROW_TILE;
        if (pf_r1 > rs->row_end) pf_r1 = rs->row_end;
        fetch_rowptr_tile(old_slot, rs->next_r0, pf_r1 - rs->next_r0, rs->ea_rp);
        if (rs->accumulate) {
            wait_tag(TAG_Y0 + old_slot);
            fetch_y_tile(old_slot, rs->next_r0, pf_r1 - rs->next_r0, rs->ea_y);
        }
    }
}

static void row_stream_finish(row_stream_t *rs) {
    while (rs->r_cur < rs->row_end) {
        uint32_t local_r = rs->r_cur - rs->tile_r0;
        if (rs->accumulate) {
            y_buf[rs->slot][local_r] += rs->r_sum;
        } else {
            y_buf[rs->slot][local_r] = rs->r_sum;
        }
        rs->r_sum = 0.0f;
        rs->r_cur++;
        if (rs->r_cur == rs->tile_r1) {
            row_stream_advance_tile(rs);
        }
    }
    wait_tags((1u << TAG_Y0) | (1u << TAG_Y1));
}

/* ---------------- SIMD dot-product microkernels ---------------- */

static inline float hsum_f4(vector float v) {
    vector float t = spu_add(v, spu_rlqwbyte(v, 8));
    t = spu_add(t, spu_rlqwbyte(t, 4));
    return spu_extract(t, 0);
}

static inline float dot_f32(const float *a, const float *b, uint32_t cnt) {
    if (cnt < 8u) {
        float s0 = 0.0f, s1 = 0.0f;
        uint32_t i = 0u;
        for (; i + 2u <= cnt; i += 2u) {
            s0 += a[i] * b[i];
            s1 += a[i + 1u] * b[i + 1u];
        }
        if (i < cnt) s0 += a[i] * b[i];
        return s0 + s1;
    }

    uintptr_t aa = (uintptr_t)a;
    uintptr_t ba = (uintptr_t)b;
    const vector float *va = (const vector float *)(aa & ~(uintptr_t)15u);
    const vector float *vb = (const vector float *)(ba & ~(uintptr_t)15u);
    uint32_t sa = (uint32_t)(aa & 15u);
    uint32_t sb = (uint32_t)(ba & 15u);
    int ra = (int)sa - 16;
    int rb = (int)sb - 16;
    vector float a0 = va[0];
    vector float b0 = vb[0];
    vector float acc = spu_splats(0.0f);

    uint32_t i = 0u;
    for (; i + 4u <= cnt; i += 4u) {
        va++;
        vb++;
        vector float a1 = va[0];
        vector float b1 = vb[0];
        vector float av = spu_or(spu_slqwbyte(a0, sa), spu_rlmaskqwbyte(a1, ra));
        vector float bv = spu_or(spu_slqwbyte(b0, sb), spu_rlmaskqwbyte(b1, rb));
        acc = spu_madd(av, bv, acc);
        a0 = a1;
        b0 = b1;
    }

    float sum = hsum_f4(acc);
    for (; i < cnt; i++) {
        sum += a[i] * b[i];
    }
    return sum;
}

static inline float dot_local_x(const uint32_t *cols, const float *vals, uint32_t cnt) {
    if (cnt < 8u) {
        float s0 = 0.0f, s1 = 0.0f;
        uint32_t i = 0u;
        for (; i + 2u <= cnt; i += 2u) {
            s0 += vals[i] * x_slab[cols[i]];
            s1 += vals[i + 1u] * x_slab[cols[i + 1u]];
        }
        if (i < cnt) s0 += vals[i] * x_slab[cols[i]];
        return s0 + s1;
    }

    static const vector unsigned char pat_bcast = {
        3, 3, 3, 3,  7, 7, 7, 7,  11, 11, 11, 11,  15, 15, 15, 15
    };
    static const vector unsigned char pat_base = {
        0, 1, 2, 3,  16, 17, 18, 19,  0, 1, 2, 3,  16, 17, 18, 19
    };
    static const vector unsigned int mask_hi = { 0u, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu };
    const vector unsigned int v_mask3 = spu_splats(3u);
    const vector unsigned int v_align16 = spu_splats(~15u);

    uintptr_t ca = (uintptr_t)cols;
    uintptr_t va = (uintptr_t)vals;
    const vector unsigned int *vc = (const vector unsigned int *)(ca & ~(uintptr_t)15u);
    const vector float *vv = (const vector float *)(va & ~(uintptr_t)15u);
    uint32_t sc = (uint32_t)(ca & 15u);
    uint32_t sv = (uint32_t)(va & 15u);
    int rc = (int)sc - 16;
    int rv = (int)sv - 16;
    vector unsigned int c0 = vc[0];
    vector float v0 = vv[0];
    vector float acc = spu_splats(0.0f);
    const char *xbase = (const char *)x_slab;

    uint32_t i = 0u;
    for (; i + 4u <= cnt; i += 4u) {
        vc++;
        vv++;
        vector unsigned int c1 = vc[0];
        vector float v1 = vv[0];
        vector unsigned int c4 = spu_or(spu_slqwbyte(c0, sc), spu_rlmaskqwbyte(c1, rc));
        vector float v4 = spu_or(spu_slqwbyte(v0, sv), spu_rlmaskqwbyte(v1, rv));
        c0 = c1;
        v0 = v1;

        vector unsigned int off4 = spu_and(spu_sl(c4, 2u), v_align16);
        vector unsigned int w4 = spu_sl(spu_and(c4, v_mask3), 2u);
        vector unsigned char bcast = spu_shuffle((vector unsigned char)w4,
                                                 (vector unsigned char)w4, pat_bcast);
        vector unsigned char pats = spu_or(bcast, pat_base);

        vector float q0 = *(const vector float *)(xbase + spu_extract(off4, 0));
        vector float q1 = *(const vector float *)(xbase + spu_extract(off4, 1));
        vector float q2 = *(const vector float *)(xbase + spu_extract(off4, 2));
        vector float q3 = *(const vector float *)(xbase + spu_extract(off4, 3));

        vector float p01 = spu_shuffle(q0, q1, pats);
        vector float p23 = spu_shuffle(q2, q3, pats);
        vector float xv = spu_sel(p01, p23, mask_hi);
        acc = spu_madd(v4, xv, acc);
    }

    float sum = hsum_f4(acc);
    for (; i < cnt; i++) {
        sum += vals[i] * x_slab[cols[i]];
    }
    return sum;
}

static inline float dot_window_x(const uint32_t *cols, const float *vals, uint32_t cnt,
                                 uint32_t win_lo, uint32_t win_len, uint32_t *any_miss) {
    if (cnt < 8u) {
        float s0 = 0.0f, s1 = 0.0f;
        uint32_t missed = 0u;
        uint32_t i = 0u;
        for (; i + 2u <= cnt; i += 2u) {
            uint32_t r0 = cols[i] - win_lo;
            uint32_t r1 = cols[i + 1u] - win_lo;
            uint32_t ok0 = (r0 < win_len);
            uint32_t ok1 = (r1 < win_len);
            missed |= (ok0 ^ 1u) | (ok1 ^ 1u);
            s0 += (ok0 ? vals[i] : 0.0f) * x_slab[ok0 ? r0 : 0u];
            s1 += (ok1 ? vals[i + 1u] : 0.0f) * x_slab[ok1 ? r1 : 0u];
        }
        if (i < cnt) {
            uint32_t r0 = cols[i] - win_lo;
            uint32_t ok0 = (r0 < win_len);
            missed |= (ok0 ^ 1u);
            s0 += (ok0 ? vals[i] : 0.0f) * x_slab[ok0 ? r0 : 0u];
        }
        *any_miss |= missed;
        return s0 + s1;
    }

    static const vector unsigned char pat_bcast = {
        3, 3, 3, 3,  7, 7, 7, 7,  11, 11, 11, 11,  15, 15, 15, 15
    };
    static const vector unsigned char pat_base = {
        0, 1, 2, 3,  16, 17, 18, 19,  0, 1, 2, 3,  16, 17, 18, 19
    };
    static const vector unsigned int mask_hi = { 0u, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu };
    const vector unsigned int v_mask3 = spu_splats(3u);
    const vector unsigned int v_align16 = spu_splats(~15u);
    const vector unsigned int v_win_lo = spu_splats(win_lo);
    const vector unsigned int v_win_len = spu_splats(win_len);
    const vector float v_zero = spu_splats(0.0f);

    uintptr_t ca = (uintptr_t)cols;
    uintptr_t va = (uintptr_t)vals;
    const vector unsigned int *vc = (const vector unsigned int *)(ca & ~(uintptr_t)15u);
    const vector float *vv = (const vector float *)(va & ~(uintptr_t)15u);
    uint32_t sc = (uint32_t)(ca & 15u);
    uint32_t sv = (uint32_t)(va & 15u);
    int rc = (int)sc - 16;
    int rv = (int)sv - 16;
    vector unsigned int c0 = vc[0];
    vector float v0 = vv[0];
    vector float acc = spu_splats(0.0f);
    vector unsigned int v_miss = spu_splats(0u);
    const char *xbase = (const char *)x_slab;

    uint32_t i = 0u;
    for (; i + 4u <= cnt; i += 4u) {
        vc++;
        vv++;
        vector unsigned int c1 = vc[0];
        vector float v1 = vv[0];
        vector unsigned int c4 = spu_or(spu_slqwbyte(c0, sc), spu_rlmaskqwbyte(c1, rc));
        vector float v4 = spu_or(spu_slqwbyte(v0, sv), spu_rlmaskqwbyte(v1, rv));
        c0 = c1;
        v0 = v1;

        vector unsigned int rel = spu_sub(c4, v_win_lo);
        vector unsigned int in_win = spu_cmpgt(v_win_len, rel);
        v_miss = spu_or(v_miss, spu_nor(in_win, in_win));
        vector unsigned int rel_safe = spu_and(rel, in_win);
        vector float v4_safe = spu_sel(v_zero, v4, in_win);

        vector unsigned int off4 = spu_and(spu_sl(rel_safe, 2u), v_align16);
        vector unsigned int w4 = spu_sl(spu_and(rel_safe, v_mask3), 2u);
        vector unsigned char bcast = spu_shuffle((vector unsigned char)w4,
                                                 (vector unsigned char)w4, pat_bcast);
        vector unsigned char pats = spu_or(bcast, pat_base);

        vector float q0 = *(const vector float *)(xbase + spu_extract(off4, 0));
        vector float q1 = *(const vector float *)(xbase + spu_extract(off4, 1));
        vector float q2 = *(const vector float *)(xbase + spu_extract(off4, 2));
        vector float q3 = *(const vector float *)(xbase + spu_extract(off4, 3));

        vector float p01 = spu_shuffle(q0, q1, pats);
        vector float p23 = spu_shuffle(q2, q3, pats);
        vector float xv = spu_sel(p01, p23, mask_hi);
        acc = spu_madd(v4_safe, xv, acc);
    }

    uint32_t missed = (spu_extract(spu_orx(v_miss), 0) != 0u);
    float sum = hsum_f4(acc);
    for (; i < cnt; i++) {
        uint32_t r0 = cols[i] - win_lo;
        uint32_t ok0 = (r0 < win_len);
        missed |= (ok0 ^ 1u);
        sum += (ok0 ? vals[i] : 0.0f) * x_slab[ok0 ? r0 : 0u];
    }
    *any_miss |= missed;
    return sum;
}

static inline float dot_fallback_x(const uint32_t *cols, const float *vals, uint32_t cnt,
                                   uint32_t s_lo, uint32_t s_len,
                                   uint32_t win_lo, uint32_t win_len) {
    if (cnt < 8u) {
        float s0 = 0.0f, s1 = 0.0f;
        uint32_t i = 0u;
        for (; i + 2u <= cnt; i += 2u) {
            uint32_t rs0 = cols[i] - s_lo;
            uint32_t rw0 = cols[i] - win_lo;
            uint32_t ok0 = (rs0 < s_len) & (rw0 >= win_len);
            uint32_t rs1 = cols[i + 1u] - s_lo;
            uint32_t rw1 = cols[i + 1u] - win_lo;
            uint32_t ok1 = (rs1 < s_len) & (rw1 >= win_len);
            s0 += (ok0 ? vals[i] : 0.0f) * x_slab[ok0 ? rs0 : 0u];
            s1 += (ok1 ? vals[i + 1u] : 0.0f) * x_slab[ok1 ? rs1 : 0u];
        }
        if (i < cnt) {
            uint32_t rs0 = cols[i] - s_lo;
            uint32_t rw0 = cols[i] - win_lo;
            uint32_t ok0 = (rs0 < s_len) & (rw0 >= win_len);
            s0 += (ok0 ? vals[i] : 0.0f) * x_slab[ok0 ? rs0 : 0u];
        }
        return s0 + s1;
    }

    static const vector unsigned char pat_bcast = {
        3, 3, 3, 3,  7, 7, 7, 7,  11, 11, 11, 11,  15, 15, 15, 15
    };
    static const vector unsigned char pat_base = {
        0, 1, 2, 3,  16, 17, 18, 19,  0, 1, 2, 3,  16, 17, 18, 19
    };
    static const vector unsigned int mask_hi = { 0u, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu };
    const vector unsigned int v_mask3 = spu_splats(3u);
    const vector unsigned int v_align16 = spu_splats(~15u);
    const vector unsigned int v_s_lo = spu_splats(s_lo);
    const vector unsigned int v_s_len = spu_splats(s_len);
    const vector unsigned int v_win_lo = spu_splats(win_lo);
    const vector unsigned int v_win_len = spu_splats(win_len);
    const vector float v_zero = spu_splats(0.0f);

    uintptr_t ca = (uintptr_t)cols;
    uintptr_t va = (uintptr_t)vals;
    const vector unsigned int *vc = (const vector unsigned int *)(ca & ~(uintptr_t)15u);
    const vector float *vv = (const vector float *)(va & ~(uintptr_t)15u);
    uint32_t sc = (uint32_t)(ca & 15u);
    uint32_t sv = (uint32_t)(va & 15u);
    int rc = (int)sc - 16;
    int rv = (int)sv - 16;
    vector unsigned int c0 = vc[0];
    vector float v0 = vv[0];
    vector float acc = spu_splats(0.0f);
    const char *xbase = (const char *)x_slab;

    uint32_t i = 0u;
    for (; i + 4u <= cnt; i += 4u) {
        vc++;
        vv++;
        vector unsigned int c1 = vc[0];
        vector float v1 = vv[0];
        vector unsigned int c4 = spu_or(spu_slqwbyte(c0, sc), spu_rlmaskqwbyte(c1, rc));
        vector float v4 = spu_or(spu_slqwbyte(v0, sv), spu_rlmaskqwbyte(v1, rv));
        c0 = c1;
        v0 = v1;

        vector unsigned int rel_s = spu_sub(c4, v_s_lo);
        vector unsigned int in_s = spu_cmpgt(v_s_len, rel_s);
        vector unsigned int rel_w = spu_sub(c4, v_win_lo);
        vector unsigned int in_w = spu_cmpgt(v_win_len, rel_w);
        vector unsigned int in_pass = spu_andc(in_s, in_w);
        vector unsigned int rel_safe = spu_and(rel_s, in_pass);
        vector float v4_safe = spu_sel(v_zero, v4, in_pass);

        vector unsigned int off4 = spu_and(spu_sl(rel_safe, 2u), v_align16);
        vector unsigned int w4 = spu_sl(spu_and(rel_safe, v_mask3), 2u);
        vector unsigned char bcast = spu_shuffle((vector unsigned char)w4,
                                                 (vector unsigned char)w4, pat_bcast);
        vector unsigned char pats = spu_or(bcast, pat_base);

        vector float q0 = *(const vector float *)(xbase + spu_extract(off4, 0));
        vector float q1 = *(const vector float *)(xbase + spu_extract(off4, 1));
        vector float q2 = *(const vector float *)(xbase + spu_extract(off4, 2));
        vector float q3 = *(const vector float *)(xbase + spu_extract(off4, 3));

        vector float p01 = spu_shuffle(q0, q1, pats);
        vector float p23 = spu_shuffle(q2, q3, pats);
        vector float xv = spu_sel(p01, p23, mask_hi);
        acc = spu_madd(v4_safe, xv, acc);
    }

    float sum = hsum_f4(acc);
    for (; i < cnt; i++) {
        uint32_t rs0 = cols[i] - s_lo;
        uint32_t rw0 = cols[i] - win_lo;
        uint32_t ok0 = (rs0 < s_len) & (rw0 >= win_len);
        sum += (ok0 ? vals[i] : 0.0f) * x_slab[ok0 ? rs0 : 0u];
    }
    return sum;
}

/* ---------------- Helper: read rowptr[row_begin] and rowptr[row_end] ---------------- */

static void read_nnz_bounds(uint64_t ea_rp, uint32_t row_begin, uint32_t row_end,
                            uint32_t *t_begin_out, uint32_t *t_end_out) {
    /* row_begin is always a multiple of 4 */
    mfc_get(sample_buf, ea_rp + (uint64_t)row_begin * 4u, 16u, TAG_MISC, 0, 0);
    wait_tag(TAG_MISC);
    *t_begin_out = sample_buf[0];

    uint32_t end_base = row_end & ~3u;
    mfc_get(sample_buf, ea_rp + (uint64_t)end_base * 4u, 16u, TAG_MISC, 0, 0);
    wait_tag(TAG_MISC);
    *t_end_out = sample_buf[row_end & 3u];
}

/* ---------------- Path 1: Full x in Local Store (n <= 32768) ---------------- */

static void run_local_x_spmv(const cb_ctrl_t *c, uint32_t n,
                             uint32_t row_begin, uint32_t row_end) {
    uint32_t x_bytes = ((n + 3u) & ~3u) * 4u;
    dma_get_large(x_slab, c->ea_in[3], x_bytes, TAG_MISC);
    wait_tag(TAG_MISC);

    uint32_t t_begin = 0u, t_end = 0u;
    read_nnz_bounds(c->ea_in[0], row_begin, row_end, &t_begin, &t_end);

    row_stream_t rs;
    row_stream_init(&rs, c->ea_in[0], c->ea_out[0], row_begin, row_end, 0);

    if (t_begin < t_end) {
        uint32_t t_aligned_end = (t_end + 3u) & ~3u;
        uint32_t chunk_pos = t_begin & ~3u;
        uint32_t cslot = 0u;

        uint32_t fetch0 = t_aligned_end - chunk_pos;
        if (fetch0 > CHUNK_ELEMS) fetch0 = CHUNK_ELEMS;
        mfc_get(col_buf[0], c->ea_in[1] + (uint64_t)chunk_pos * 4u, fetch0 * 4u, TAG_COL0, 0, 0);
        mfc_get(val_buf[0], c->ea_in[2] + (uint64_t)chunk_pos * 4u, fetch0 * 4u, TAG_COL0, 0, 0);

        uint32_t t_cur = t_begin;

        while (chunk_pos < t_end) {
            uint32_t cur_fetch = t_aligned_end - chunk_pos;
            if (cur_fetch > CHUNK_ELEMS) cur_fetch = CHUNK_ELEMS;
            uint32_t next_pos = chunk_pos + cur_fetch;
            uint32_t next_slot = cslot ^ 1u;

            if (next_pos < t_end) {
                uint32_t next_fetch = t_aligned_end - next_pos;
                if (next_fetch > CHUNK_ELEMS) next_fetch = CHUNK_ELEMS;
                uint32_t ntag = TAG_COL0 + next_slot;
                mfc_get(col_buf[next_slot], c->ea_in[1] + (uint64_t)next_pos * 4u,
                        next_fetch * 4u, ntag, 0, 0);
                mfc_get(val_buf[next_slot], c->ea_in[2] + (uint64_t)next_pos * 4u,
                        next_fetch * 4u, ntag, 0, 0);
            }

            wait_tag(TAG_COL0 + cslot);

            uint32_t live_start = (chunk_pos < t_begin) ? (t_begin - chunk_pos) : 0u;
            uint32_t live_end = (chunk_pos + cur_fetch > t_end) ? (t_end - chunk_pos) : cur_fetch;
            uint32_t live_cnt = live_end - live_start;
            const uint32_t *cols = &col_buf[cslot][live_start];
            const float *vals = &val_buf[cslot][live_start];

            uint32_t pos = 0u;
            while (pos < live_cnt) {
                uint32_t local_r = rs.r_cur - rs.tile_r0;
                uint32_t r_end = rowptr_buf[rs.slot][local_r + 1u];
                if (t_cur == r_end) {
                    y_buf[rs.slot][local_r] = rs.r_sum;
                    rs.r_sum = 0.0f;
                    rs.r_cur++;
                    if (rs.r_cur == rs.tile_r1) row_stream_advance_tile(&rs);
                    continue;
                }
                uint32_t take = r_end - t_cur;
                uint32_t avail = live_cnt - pos;
                if (take > avail) take = avail;
                rs.r_sum += dot_local_x(cols + pos, vals + pos, take);
                pos += take;
                t_cur += take;
                if (t_cur == r_end) {
                    y_buf[rs.slot][local_r] = rs.r_sum;
                    rs.r_sum = 0.0f;
                    rs.r_cur++;
                    if (rs.r_cur == rs.tile_r1) row_stream_advance_tile(&rs);
                }
            }

            chunk_pos = next_pos;
            cslot = next_slot;
        }
    }

    row_stream_finish(&rs);
}

/* ---------------- Path 2: Centered Window + Exact Slab Fallback ---------------- */

static void run_window_spmv(const cb_ctrl_t *c, uint32_t n,
                            uint32_t row_begin, uint32_t row_end, int center_window) {
    uint32_t t_begin = 0u, t_end = 0u;
    read_nnz_bounds(c->ea_in[0], row_begin, row_end, &t_begin, &t_end);

    /* Choose Pass 0 window [win_lo, win_lo + win_len) */
    uint32_t win_lo = 0u;
    if (center_window) {
        uint32_t mid = row_begin + ((row_end - row_begin) >> 1);
        if (mid > (SLAB_ELEMS >> 1)) {
            win_lo = (mid - (SLAB_ELEMS >> 1)) & ~3u;
            if (win_lo + SLAB_ELEMS > n) {
                win_lo = ((n - SLAB_ELEMS) + 3u) & ~3u;
            }
        }
    }
    uint32_t win_len = n - win_lo;
    if (win_len > SLAB_ELEMS) win_len = SLAB_ELEMS;

    uint32_t x_bytes = ((win_len + 3u) & ~3u) * 4u;
    dma_get_large(x_slab, c->ea_in[3] + (uint64_t)win_lo * 4u, x_bytes, TAG_MISC);
    wait_tag(TAG_MISC);

    row_stream_t rs;
    row_stream_init(&rs, c->ea_in[0], c->ea_out[0], row_begin, row_end, 0);

    uint32_t any_miss = 0u;

    if (t_begin < t_end) {
        uint32_t t_aligned_end = (t_end + 3u) & ~3u;
        uint32_t chunk_pos = t_begin & ~3u;
        uint32_t cslot = 0u;

        uint32_t fetch0 = t_aligned_end - chunk_pos;
        if (fetch0 > CHUNK_ELEMS) fetch0 = CHUNK_ELEMS;
        mfc_get(col_buf[0], c->ea_in[1] + (uint64_t)chunk_pos * 4u, fetch0 * 4u, TAG_COL0, 0, 0);
        mfc_get(val_buf[0], c->ea_in[2] + (uint64_t)chunk_pos * 4u, fetch0 * 4u, TAG_COL0, 0, 0);

        uint32_t t_cur = t_begin;

        while (chunk_pos < t_end) {
            uint32_t cur_fetch = t_aligned_end - chunk_pos;
            if (cur_fetch > CHUNK_ELEMS) cur_fetch = CHUNK_ELEMS;
            uint32_t next_pos = chunk_pos + cur_fetch;
            uint32_t next_slot = cslot ^ 1u;

            if (next_pos < t_end) {
                uint32_t next_fetch = t_aligned_end - next_pos;
                if (next_fetch > CHUNK_ELEMS) next_fetch = CHUNK_ELEMS;
                uint32_t ntag = TAG_COL0 + next_slot;
                mfc_get(col_buf[next_slot], c->ea_in[1] + (uint64_t)next_pos * 4u,
                        next_fetch * 4u, ntag, 0, 0);
                mfc_get(val_buf[next_slot], c->ea_in[2] + (uint64_t)next_pos * 4u,
                        next_fetch * 4u, ntag, 0, 0);
            }

            wait_tag(TAG_COL0 + cslot);

            uint32_t live_start = (chunk_pos < t_begin) ? (t_begin - chunk_pos) : 0u;
            uint32_t live_end = (chunk_pos + cur_fetch > t_end) ? (t_end - chunk_pos) : cur_fetch;
            uint32_t live_cnt = live_end - live_start;
            const uint32_t *cols = &col_buf[cslot][live_start];
            const float *vals = &val_buf[cslot][live_start];

            uint32_t pos = 0u;
            while (pos < live_cnt) {
                uint32_t local_r = rs.r_cur - rs.tile_r0;
                uint32_t r_end = rowptr_buf[rs.slot][local_r + 1u];
                if (t_cur == r_end) {
                    y_buf[rs.slot][local_r] = rs.r_sum;
                    rs.r_sum = 0.0f;
                    rs.r_cur++;
                    if (rs.r_cur == rs.tile_r1) row_stream_advance_tile(&rs);
                    continue;
                }
                uint32_t take = r_end - t_cur;
                uint32_t avail = live_cnt - pos;
                if (take > avail) take = avail;
                rs.r_sum += dot_window_x(cols + pos, vals + pos, take, win_lo, win_len, &any_miss);
                pos += take;
                t_cur += take;
                if (t_cur == r_end) {
                    y_buf[rs.slot][local_r] = rs.r_sum;
                    rs.r_sum = 0.0f;
                    rs.r_cur++;
                    if (rs.r_cur == rs.tile_r1) row_stream_advance_tile(&rs);
                }
            }

            chunk_pos = next_pos;
            cslot = next_slot;
        }
    }

    row_stream_finish(&rs);

    if (!any_miss || t_begin == t_end) {
        return;
    }

    /* Fallback passes for any slabs not fully covered by [win_lo, win_lo + win_len) */
    uint32_t num_slabs = (n + SLAB_ELEMS - 1u) >> SLAB_SHIFT;
    for (uint32_t p = 0u; p < num_slabs; p++) {
        uint32_t s_lo = p << SLAB_SHIFT;
        uint32_t s_len = n - s_lo;
        if (s_len > SLAB_ELEMS) s_len = SLAB_ELEMS;

        /* Skip slab completely covered in Pass 0 */
        if (s_lo >= win_lo && s_lo + s_len <= win_lo + win_len) {
            continue;
        }

        uint32_t sb_bytes = ((s_len + 3u) & ~3u) * 4u;
        dma_get_large(x_slab, c->ea_in[3] + (uint64_t)s_lo * 4u, sb_bytes, TAG_MISC);
        wait_tag(TAG_MISC);

        row_stream_init(&rs, c->ea_in[0], c->ea_out[0], row_begin, row_end, 1);

        uint32_t t_aligned_end = (t_end + 3u) & ~3u;
        uint32_t chunk_pos = t_begin & ~3u;
        uint32_t cslot = 0u;

        uint32_t fetch0 = t_aligned_end - chunk_pos;
        if (fetch0 > CHUNK_ELEMS) fetch0 = CHUNK_ELEMS;
        mfc_get(col_buf[0], c->ea_in[1] + (uint64_t)chunk_pos * 4u, fetch0 * 4u, TAG_COL0, 0, 0);
        mfc_get(val_buf[0], c->ea_in[2] + (uint64_t)chunk_pos * 4u, fetch0 * 4u, TAG_COL0, 0, 0);

        uint32_t t_cur = t_begin;

        while (chunk_pos < t_end) {
            uint32_t cur_fetch = t_aligned_end - chunk_pos;
            if (cur_fetch > CHUNK_ELEMS) cur_fetch = CHUNK_ELEMS;
            uint32_t next_pos = chunk_pos + cur_fetch;
            uint32_t next_slot = cslot ^ 1u;

            if (next_pos < t_end) {
                uint32_t next_fetch = t_aligned_end - next_pos;
                if (next_fetch > CHUNK_ELEMS) next_fetch = CHUNK_ELEMS;
                uint32_t ntag = TAG_COL0 + next_slot;
                mfc_get(col_buf[next_slot], c->ea_in[1] + (uint64_t)next_pos * 4u,
                        next_fetch * 4u, ntag, 0, 0);
                mfc_get(val_buf[next_slot], c->ea_in[2] + (uint64_t)next_pos * 4u,
                        next_fetch * 4u, ntag, 0, 0);
            }

            wait_tag(TAG_COL0 + cslot);

            uint32_t live_start = (chunk_pos < t_begin) ? (t_begin - chunk_pos) : 0u;
            uint32_t live_end = (chunk_pos + cur_fetch > t_end) ? (t_end - chunk_pos) : cur_fetch;
            uint32_t live_cnt = live_end - live_start;
            const uint32_t *cols = &col_buf[cslot][live_start];
            const float *vals = &val_buf[cslot][live_start];

            uint32_t pos = 0u;
            while (pos < live_cnt) {
                uint32_t local_r = rs.r_cur - rs.tile_r0;
                uint32_t r_end = rowptr_buf[rs.slot][local_r + 1u];
                if (t_cur == r_end) {
                    y_buf[rs.slot][local_r] += rs.r_sum;
                    rs.r_sum = 0.0f;
                    rs.r_cur++;
                    if (rs.r_cur == rs.tile_r1) row_stream_advance_tile(&rs);
                    continue;
                }
                uint32_t take = r_end - t_cur;
                uint32_t avail = live_cnt - pos;
                if (take > avail) take = avail;
                rs.r_sum += dot_fallback_x(cols + pos, vals + pos, take,
                                           s_lo, s_len, win_lo, win_len);
                pos += take;
                t_cur += take;
                if (t_cur == r_end) {
                    y_buf[rs.slot][local_r] += rs.r_sum;
                    rs.r_sum = 0.0f;
                    rs.r_cur++;
                    if (rs.r_cur == rs.tile_r1) row_stream_advance_tile(&rs);
                }
            }

            chunk_pos = next_pos;
            cslot = next_slot;
        }

        row_stream_finish(&rs);
    }
}

/* ---------------- Path 3: Distributed x Across SPE Local Stores via ea_ls ---------------- */

static uint32_t prepare_x_batch(const uint32_t *cols, uint32_t cnt, uint32_t xslot,
                                uint32_t my_slab, const uint32_t *slab_ea_lo, uint64_t ea_hi) {
    dma_list_elem_t *lst = dma_list[xslot];
    float *xv = x_vals[xslot];
    uint16_t *ridx = rem_idx[xslot];
    uint8_t *rlane = rem_lane[xslot];
    uint32_t rcnt = 0u;

    for (uint32_t k = 0u; k < cnt; k++) {
        uint32_t col = cols[k];
        uint32_t slab = col >> SLAB_SHIFT;
        uint32_t off = col & SLAB_MASK;
        xv[k] = x_slab[off]; /* Local value if slab == my_slab; overwritten later if remote */
        uint32_t is_rem = (slab != my_slab);
        lst[rcnt].size = 16u;
        lst[rcnt].eal  = slab_ea_lo[slab] + ((off << 2) & ~15u);
        ridx[rcnt]     = (uint16_t)k;
        rlane[rcnt]    = (uint8_t)(off & 3u);
        rcnt += is_rem;
    }

    if (rcnt > 0u) {
        uint32_t tag = TAG_X0 + xslot;
        if (rcnt <= 32u) {
            mfc_getl(&x_recv[xslot][0][0], ea_hi, &lst[0], rcnt * 8u, tag, 0, 0);
        } else {
            uint32_t s1 = (rcnt >> 2) & ~1u;
            uint32_t s2 = (rcnt >> 1) & ~1u;
            uint32_t s3 = ((rcnt * 3u) >> 2) & ~1u;
            if (s1 > 0u)   mfc_getl(&x_recv[xslot][0][0],  ea_hi, &lst[0],  s1 * 8u,          tag, 0, 0);
            if (s2 > s1)   mfc_getl(&x_recv[xslot][s1][0], ea_hi, &lst[s1], (s2 - s1) * 8u,   tag, 0, 0);
            if (s3 > s2)   mfc_getl(&x_recv[xslot][s2][0], ea_hi, &lst[s2], (s3 - s2) * 8u,   tag, 0, 0);
            if (rcnt > s3) mfc_getl(&x_recv[xslot][s3][0], ea_hi, &lst[s3], (rcnt - s3) * 8u, tag, 0, 0);
        }
    }

    return rcnt;
}

static void unpack_x_batch(uint32_t xslot, uint32_t rcnt) {
    if (rcnt == 0u) return;
    wait_tag(TAG_X0 + xslot);
    float *xv = x_vals[xslot];
    const uint16_t *ridx = rem_idx[xslot];
    const uint8_t *rlane = rem_lane[xslot];
    const float (*xr)[4] = x_recv[xslot];

    uint32_t j = 0u;
    for (; j + 4u <= rcnt; j += 4u) {
        xv[ridx[j + 0u]] = xr[j + 0u][rlane[j + 0u]];
        xv[ridx[j + 1u]] = xr[j + 1u][rlane[j + 1u]];
        xv[ridx[j + 2u]] = xr[j + 2u][rlane[j + 2u]];
        xv[ridx[j + 3u]] = xr[j + 3u][rlane[j + 3u]];
    }
    for (; j < rcnt; j++) {
        xv[ridx[j]] = xr[j][rlane[j]];
    }
}

static void consume_vals_x(row_stream_t *rs, const float *vals, const float *xv,
                           uint32_t cnt, uint32_t *t_cur_io) {
    uint32_t pos = 0u;
    uint32_t t_cur = *t_cur_io;
    while (pos < cnt) {
        uint32_t local_r = rs->r_cur - rs->tile_r0;
        uint32_t r_end = rowptr_buf[rs->slot][local_r + 1u];
        if (t_cur == r_end) {
            y_buf[rs->slot][local_r] = rs->r_sum;
            rs->r_sum = 0.0f;
            rs->r_cur++;
            if (rs->r_cur == rs->tile_r1) row_stream_advance_tile(rs);
            continue;
        }
        uint32_t take = r_end - t_cur;
        uint32_t avail = cnt - pos;
        if (take > avail) take = avail;
        rs->r_sum += dot_f32(vals + pos, xv + pos, take);
        pos += take;
        t_cur += take;
        if (t_cur == r_end) {
            y_buf[rs->slot][local_r] = rs->r_sum;
            rs->r_sum = 0.0f;
            rs->r_cur++;
            if (rs->r_cur == rs->tile_r1) row_stream_advance_tile(rs);
        }
    }
    *t_cur_io = t_cur;
}

static void process_dist_chunk(row_stream_t *rs, const uint32_t *cols, const float *vals,
                               uint32_t live_cnt, uint32_t *t_cur_io,
                               uint32_t my_slab, const uint32_t *slab_ea_lo, uint64_t ea_hi) {
    uint32_t cur_base = 0u;
    uint32_t cur_cnt = (live_cnt > XBATCH) ? XBATCH : live_cnt;
    uint32_t xslot = 0u;
    uint32_t cur_rcnt = prepare_x_batch(cols, cur_cnt, 0u, my_slab, slab_ea_lo, ea_hi);

    uint32_t next_base = cur_cnt;
    while (next_base < live_cnt) {
        uint32_t next_cnt = live_cnt - next_base;
        if (next_cnt > XBATCH) next_cnt = XBATCH;
        uint32_t next_xslot = xslot ^ 1u;

        uint32_t next_rcnt = prepare_x_batch(cols + next_base, next_cnt, next_xslot,
                                             my_slab, slab_ea_lo, ea_hi);

        unpack_x_batch(xslot, cur_rcnt);
        consume_vals_x(rs, vals + cur_base, x_vals[xslot], cur_cnt, t_cur_io);

        xslot = next_xslot;
        cur_base = next_base;
        cur_cnt = next_cnt;
        cur_rcnt = next_rcnt;
        next_base += next_cnt;
    }

    unpack_x_batch(xslot, cur_rcnt);
    consume_vals_x(rs, vals + cur_base, x_vals[xslot], cur_cnt, t_cur_io);
}

static void run_dist_x_spmv(const cb_ctrl_t *c, uint32_t n, uint32_t num_slabs,
                            uint32_t row_begin, uint32_t row_end, uint64_t ea_hi) {
    uint32_t me = c->spe_index;
    uint32_t nspe = c->spe_count;
    uint32_t my_slab = me % num_slabs;
    uint32_t my_lo = my_slab << SLAB_SHIFT;
    uint32_t my_len = n - my_lo;
    if (my_len > SLAB_ELEMS) my_len = SLAB_ELEMS;

    uint32_t x_bytes = ((my_len + 3u) & ~3u) * 4u;
    dma_get_large(x_slab, c->ea_in[3] + (uint64_t)my_lo * 4u, x_bytes, TAG_MISC);
    wait_tag(TAG_MISC);

    /* Barrier A: all SPEs have populated their x_slab in Local Store */
    if (++bar_seq == 0u) bar_seq = 1u;
    spe_barrier(c, bar_a, bar_seq);

    /* Map each slab to a peer SPE (balancing across replicas when nspe > num_slabs) */
    uint32_t slab_ea_lo[CB_MAX_SPE];
    uint64_t x_ls_off = (uint64_t)(uintptr_t)x_slab;
    for (uint32_t s = 0u; s < num_slabs; s++) {
        uint32_t reps = (nspe - 1u - s) / num_slabs + 1u;
        uint32_t owner = s + (me % reps) * num_slabs;
        slab_ea_lo[s] = (uint32_t)(c->ea_ls[owner] + x_ls_off);
    }

    if (row_begin < row_end) {
        uint32_t t_begin = 0u, t_end = 0u;
        read_nnz_bounds(c->ea_in[0], row_begin, row_end, &t_begin, &t_end);

        row_stream_t rs;
        row_stream_init(&rs, c->ea_in[0], c->ea_out[0], row_begin, row_end, 0);

        if (t_begin < t_end) {
            uint32_t t_aligned_end = (t_end + 3u) & ~3u;
            uint32_t chunk_pos = t_begin & ~3u;
            uint32_t cslot = 0u;

            uint32_t fetch0 = t_aligned_end - chunk_pos;
            if (fetch0 > CHUNK_ELEMS) fetch0 = CHUNK_ELEMS;
            mfc_get(col_buf[0], c->ea_in[1] + (uint64_t)chunk_pos * 4u, fetch0 * 4u, TAG_COL0, 0, 0);
            mfc_get(val_buf[0], c->ea_in[2] + (uint64_t)chunk_pos * 4u, fetch0 * 4u, TAG_COL0, 0, 0);

            uint32_t t_cur = t_begin;

            while (chunk_pos < t_end) {
                uint32_t cur_fetch = t_aligned_end - chunk_pos;
                if (cur_fetch > CHUNK_ELEMS) cur_fetch = CHUNK_ELEMS;
                uint32_t next_pos = chunk_pos + cur_fetch;
                uint32_t next_slot = cslot ^ 1u;

                if (next_pos < t_end) {
                    uint32_t next_fetch = t_aligned_end - next_pos;
                    if (next_fetch > CHUNK_ELEMS) next_fetch = CHUNK_ELEMS;
                    uint32_t ntag = TAG_COL0 + next_slot;
                    mfc_get(col_buf[next_slot], c->ea_in[1] + (uint64_t)next_pos * 4u,
                            next_fetch * 4u, ntag, 0, 0);
                    mfc_get(val_buf[next_slot], c->ea_in[2] + (uint64_t)next_pos * 4u,
                            next_fetch * 4u, ntag, 0, 0);
                }

                wait_tag(TAG_COL0 + cslot);

                uint32_t live_start = (chunk_pos < t_begin) ? (t_begin - chunk_pos) : 0u;
                uint32_t live_end = (chunk_pos + cur_fetch > t_end) ? (t_end - chunk_pos) : cur_fetch;
                uint32_t live_cnt = live_end - live_start;

                process_dist_chunk(&rs, &col_buf[cslot][live_start], &val_buf[cslot][live_start],
                                   live_cnt, &t_cur, my_slab, slab_ea_lo, ea_hi);

                chunk_pos = next_pos;
                cslot = next_slot;
            }
        }

        row_stream_finish(&rs);
    }

    /* Ensure all peer-LS reads have completed before Barrier B */
    wait_tags((1u << TAG_X0) | (1u << TAG_X1) | (1u << TAG_Y0) | (1u << TAG_Y1));
    if (++bar_seq == 0u) bar_seq = 1u;
    spe_barrier(c, bar_b, bar_seq);
}

/* ---------------- Deterministic banded structure detector ---------------- */

static int detect_banded(const cb_ctrl_t *c, uint32_t n) {
    /* Identical reads on all SPEs so every SPE makes the exact same branch decision */
    uint32_t r_s = (n >> 1) & ~3u;
    if (r_s + 16u > n) r_s = (n - 16u) & ~3u;
    mfc_get(sample_buf, c->ea_in[0] + (uint64_t)r_s * 4u, 80u, TAG_MISC, 0, 0);
    wait_tag(TAG_MISC);
    uint32_t t0 = sample_buf[0];
    uint32_t t1 = sample_buf[16];
    uint32_t scnt = t1 - t0;
    if (scnt == 0u) {
        r_s = 0u;
        mfc_get(sample_buf, c->ea_in[0], 80u, TAG_MISC, 0, 0);
        wait_tag(TAG_MISC);
        t0 = sample_buf[0];
        t1 = sample_buf[16];
        scnt = t1 - t0;
        if (scnt == 0u) return 1;
    }
    if (scnt > 64u) scnt = 64u;
    uint32_t t_base = t0 & ~3u;
    uint32_t skip = t0 - t_base;
    uint32_t fetch = (skip + scnt + 3u) & ~3u;
    mfc_get(sample_buf, c->ea_in[1] + (uint64_t)t_base * 4u, fetch * 4u, TAG_MISC, 0, 0);
    wait_tag(TAG_MISC);
    for (uint32_t i = 0u; i < scnt; i++) {
        uint32_t col = sample_buf[skip + i];
        uint32_t dist = (col >= r_s) ? (col - r_s) : (r_s - col);
        if (dist > 5000u) return 0;
    }
    return 1;
}

/* ---------------- Entry point ---------------- */

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t n64 = c->n;
    if (n64 == 0ULL || c->spe_count == 0u) {
        return 0;
    }
    uint32_t n = (uint32_t)n64;

    /* Align row partition boundaries to 32 rows (128 B cache line) or 4 rows (16 B DMA)
     * so adjacent SPEs never share a 16-byte DMA block in output y. */
    uint64_t gran = (n64 >= 1024ULL) ? 32ULL : 4ULL;
    uint64_t n_grp = (n64 + gran - 1ULL) / gran;
    uint64_t g_begin = 0ULL, g_count = 0ULL;
    cb_slice(n_grp, c->spe_index, c->spe_count, &g_begin, &g_count);

    uint64_t rb64 = g_begin * gran;
    uint64_t re64 = (g_begin + g_count) * gran;
    if (rb64 > n64) rb64 = n64;
    if (re64 > n64) re64 = n64;
    uint32_t row_begin = (uint32_t)rb64;
    uint32_t row_end = (uint32_t)re64;

    /* Path 1: Entire x fits in 128 KiB Local Store */
    if (n <= SLAB_ELEMS) {
        if (row_begin < row_end) {
            run_local_x_spmv(c, n, row_begin, row_end);
        }
        return 0;
    }

    /* Check if Path 3 (distributed x across SPE Local Stores via ea_ls) is valid */
    uint32_t num_slabs = (n + SLAB_ELEMS - 1u) >> SLAB_SHIFT;
    int can_dist = (c->spe_count >= num_slabs &&
                    c->spe_count <= CB_MAX_SPE &&
                    c->spe_index < c->spe_count &&
                    num_slabs >= 2u);
    uint64_t ea_hi = 0ULL;
    if (can_dist) {
        uint64_t x_ls_off = (uint64_t)(uintptr_t)x_slab;
        uint64_t hi0 = (c->ea_ls[0] + x_ls_off) & ~0xFFFFFFFFULL;
        ea_hi = hi0;
        for (uint32_t s = 0u; s < c->spe_count; s++) {
            uint64_t base = c->ea_ls[s];
            if (base == 0ULL || (base & 15ULL) != 0ULL) {
                can_dist = 0;
                break;
            }
            uint64_t p_lo = base + x_ls_off;
            uint64_t p_hi = p_lo + (uint64_t)(SLAB_ELEMS * 4u) - 1ULL;
            if ((p_lo & ~0xFFFFFFFFULL) != hi0 || (p_hi & ~0xFFFFFFFFULL) != hi0) {
                can_dist = 0;
                break;
            }
        }
    }

    int is_banded = detect_banded(c, n);

    /* Path 3: Random/perturbed large n with valid ea_ls */
    if (can_dist && !is_banded) {
        run_dist_x_spmv(c, n, num_slabs, row_begin, row_end, ea_hi);
        return 0;
    }

    /* Path 2: Centered 128 KiB window (single-pass on banded) + exact slab fallback */
    if (row_begin < row_end) {
        run_window_spmv(c, n, row_begin, row_end, is_banded);
    }
    return 0;
}
