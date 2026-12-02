#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>
#include "cb_kernel.h"

/* T05 DGEMM: C = A * B, row-major doubles.
   Preferred-slot DFMA only (one double / 7 cycles). Data is expanded so every
   inner-loop load already sits in the preferred slot; the odd pipe issues
   dfma every 7 cycles and the even pipe owns loads, stores and pointer bumps.
   Rows are partitioned with cb_slice. n and k are multiples of 4, <= 512. */

#define MAXD 512
#define RM   4
#define BK   8
#define CN   4

static qword  Aexp[RM][MAXD] __attribute__((aligned(128)));
static double Bpack[2][BK * MAXD] __attribute__((aligned(128)));
static qword  Btile[BK][CN] __attribute__((aligned(128)));
static qword  Cexp[RM][MAXD] __attribute__((aligned(128)));
static double packtmp[MAXD] __attribute__((aligned(128)));

static const unsigned char pack_pat[16] __attribute__((aligned(16))) = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
    0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17
};

static inline void ls_dsync(void) {
    __asm__ volatile("dsync" ::: "memory");
}

static void dma_start(int put, void *ls, uint64_t ea, unsigned int bytes, unsigned int tag) {
    unsigned char *p = (unsigned char *)ls;
    if (put)
        ls_dsync();
    while (bytes) {
        unsigned int chunk = bytes > 16384u ? 16384u : bytes;
        if (put)
            mfc_put(p, ea, chunk, tag, 0, 0);
        else
            mfc_get(p, ea, chunk, tag, 0, 0);
        p += chunk;
        ea += chunk;
        bytes -= chunk;
    }
}

static void dma_wait(unsigned int tag) {
    mfc_write_tag_mask(1u << tag);
    mfc_read_tag_status_all();
}

/* Packed doubles -> one qword per double, value in the preferred slot. */
static void expand_A_row(qword *dst, const double *src, unsigned k) {
    qword p = si_from_ptr(src);
    unsigned t;
    for (t = 0; t < k; t += 2) {
        qword q = si_lqd(p, 0);
        dst[t]     = q;
        dst[t + 1] = si_shlqbyi(q, 8);
        p = si_ai(p, 16);
    }
}

static void expand_tile(const double *base, unsigned n, unsigned col, unsigned bk) {
    unsigned t;
    for (t = 0; t < bk; ++t) {
        const double *src = base + (unsigned)t * n + col;
        qword p = si_from_ptr(src);
        qword q0 = si_lqd(p, 0);
        qword q1 = si_lqd(p, 16);
        Btile[t][0] = q0;
        Btile[t][1] = si_shlqbyi(q0, 8);
        Btile[t][2] = q1;
        Btile[t][3] = si_shlqbyi(q1, 8);
    }
}

static void pack_row(double *dst, const qword *src, unsigned n) {
    qword pat = si_lqd(si_from_ptr(pack_pat), 0);
    unsigned j;
    for (j = 0; j < n; j += 2) {
        qword packed = si_shufb(src[j], src[j + 1], pat);
        si_stqd(packed, si_from_ptr(dst + j), 0);
    }
}

/* dfma block: 1 even op dual-issued with dfma, then 6 even ops (7-cycle pitch).
   Hardware issues an even-pipe op every cycle while the DP unit is busy. */
#define NOP1 "nop\n\t"
#define DF(dst, a, b) "dfma $" #dst ",$" #a ",$" #b ",$" #dst "\n\t"
#define BLK(e0, dst, a, b, e1, e2, e3, e4, e5, e6) \
    e0 "\n\t" DF(dst, a, b) e1 "\n\t" e2 "\n\t" e3 "\n\t" e4 "\n\t" e5 "\n\t" e6 "\n\t"
#define BLKN(dst, a, b) BLK("nop", dst, a, b, "nop", "nop", "nop", "nop", "nop", "nop")

/* Set X: a=$16..$19  b=$20..$23    Set Y: a=$24..$27  b=$28..$31
   Acc: c[r][c] = $32 + 4*r + c
   During compute-X, prefetch set Y (and vice versa). Pointers advance after the loads. */
#define COMPUTE_X_LOAD_Y                                                         \
    BLK("lqd $24, 0($10)", 32, 16, 20,                                          \
        "lqd $25, 0($11)", "lqd $26, 0($12)", "lqd $27, 0($13)",                \
        "lqd $28, 0($14)", "lqd $29, 16($14)", "lqd $30, 32($14)")              \
    BLK("lqd $31, 48($14)", 33, 16, 21,                                         \
        "ai $10, $10, 16", "ai $11, $11, 16", "ai $12, $12, 16",                \
        "ai $13, $13, 16", "ai $14, $14, 64", "nop")                            \
    BLKN(34, 16, 22) BLKN(35, 16, 23)                                           \
    BLKN(36, 17, 20) BLKN(37, 17, 21) BLKN(38, 17, 22) BLKN(39, 17, 23)        \
    BLKN(40, 18, 20) BLKN(41, 18, 21) BLKN(42, 18, 22) BLKN(43, 18, 23)        \
    BLKN(44, 19, 20) BLKN(45, 19, 21) BLKN(46, 19, 22) BLKN(47, 19, 23)

#define COMPUTE_Y_LOAD_X                                                         \
    BLK("lqd $16, 0($10)", 32, 24, 28,                                          \
        "lqd $17, 0($11)", "lqd $18, 0($12)", "lqd $19, 0($13)",                \
        "lqd $20, 0($14)", "lqd $21, 16($14)", "lqd $22, 32($14)")              \
    BLK("lqd $23, 48($14)", 33, 24, 29,                                         \
        "ai $10, $10, 16", "ai $11, $11, 16", "ai $12, $12, 16",                \
        "ai $13, $13, 16", "ai $14, $14, 64", "nop")                            \
    BLKN(34, 24, 30) BLKN(35, 24, 31)                                           \
    BLKN(36, 25, 28) BLKN(37, 25, 29) BLKN(38, 25, 30) BLKN(39, 25, 31)        \
    BLKN(40, 26, 28) BLKN(41, 26, 29) BLKN(42, 26, 30) BLKN(43, 26, 31)        \
    BLKN(44, 27, 28) BLKN(45, 27, 29) BLKN(46, 27, 30) BLKN(47, 27, 31)

#define COMPUTE_Y_ONLY                                                           \
    BLKN(32, 24, 28) BLKN(33, 24, 29) BLKN(34, 24, 30) BLKN(35, 24, 31)        \
    BLKN(36, 25, 28) BLKN(37, 25, 29) BLKN(38, 25, 30) BLKN(39, 25, 31)        \
    BLKN(40, 26, 28) BLKN(41, 26, 29) BLKN(42, 26, 30) BLKN(43, 26, 31)        \
    BLKN(44, 27, 28) BLKN(45, 27, 29) BLKN(46, 27, 30) BLKN(47, 27, 31)

#define DRAIN                                                                    \
    NOP1 NOP1 NOP1 NOP1 NOP1 NOP1 NOP1 NOP1 NOP1 NOP1 NOP1 NOP1

#define STORES                                                                   \
    "stqd $32, 0($48)\n\t"  "stqd $33, 16($48)\n\t"                              \
    "stqd $34, 32($48)\n\t" "stqd $35, 48($48)\n\t"                              \
    "stqd $36, 0($49)\n\t"  "stqd $37, 16($49)\n\t"                              \
    "stqd $38, 32($49)\n\t" "stqd $39, 48($49)\n\t"                              \
    "stqd $40, 0($50)\n\t"  "stqd $41, 16($50)\n\t"                              \
    "stqd $42, 32($50)\n\t" "stqd $43, 48($50)\n\t"                              \
    "stqd $44, 0($51)\n\t"  "stqd $45, 16($51)\n\t"                              \
    "stqd $46, 32($51)\n\t" "stqd $47, 48($51)\n\t"

/* in[] layout (qword index = byte offset / 16):
   0..3 A row ptrs, 4 B tile ptr, 5..8 C row ptrs, 9 loop count (splatted), 10 flag */
#define LOAD_ARGS                                                                \
    "ori $4, %0, 0\n\t"                                                          \
    "lqd $10, 0($4)\n\t"   "lqd $11, 16($4)\n\t"                                 \
    "lqd $12, 32($4)\n\t"  "lqd $13, 48($4)\n\t"                                 \
    "lqd $14, 64($4)\n\t"  "lqd $48, 80($4)\n\t"                                 \
    "lqd $49, 96($4)\n\t"  "lqd $50, 112($4)\n\t"                                \
    "lqd $51, 128($4)\n\t" "lqd $15, 144($4)\n\t"                                \
    "lqd $52, 160($4)\n\t"

#define ACC_INIT                                                                 \
    "brz $52, .Lzero%=\n\t"                                                      \
    "lqd $32, 0($48)\n\t"  "lqd $33, 16($48)\n\t"                                \
    "lqd $34, 32($48)\n\t" "lqd $35, 48($48)\n\t"                                \
    "lqd $36, 0($49)\n\t"  "lqd $37, 16($49)\n\t"                                \
    "lqd $38, 32($49)\n\t" "lqd $39, 48($49)\n\t"                                \
    "lqd $40, 0($50)\n\t"  "lqd $41, 16($50)\n\t"                                \
    "lqd $42, 32($50)\n\t" "lqd $43, 48($50)\n\t"                                \
    "lqd $44, 0($51)\n\t"  "lqd $45, 16($51)\n\t"                                \
    "lqd $46, 32($51)\n\t" "lqd $47, 48($51)\n\t"                                \
    "br .Lacc%=\n\t"                                                             \
    ".Lzero%=:\n\t"                                                              \
    "xor $32, $32, $32\n\t" "xor $33, $33, $33\n\t"                              \
    "xor $34, $34, $34\n\t" "xor $35, $35, $35\n\t"                              \
    "xor $36, $36, $36\n\t" "xor $37, $37, $37\n\t"                              \
    "xor $38, $38, $38\n\t" "xor $39, $39, $39\n\t"                              \
    "xor $40, $40, $40\n\t" "xor $41, $41, $41\n\t"                              \
    "xor $42, $42, $42\n\t" "xor $43, $43, $43\n\t"                              \
    "xor $44, $44, $44\n\t" "xor $45, $45, $45\n\t"                              \
    "xor $46, $46, $46\n\t" "xor $47, $47, $47\n\t"                              \
    ".Lacc%=:\n\t"

#define PROLOGUE                                                                 \
    "lqd $16, 0($10)\n\t" "lqd $17, 0($11)\n\t"                                  \
    "lqd $18, 0($12)\n\t" "lqd $19, 0($13)\n\t"                                  \
    "lqd $20, 0($14)\n\t" "lqd $21, 16($14)\n\t"                                 \
    "lqd $22, 32($14)\n\t" "lqd $23, 48($14)\n\t"                                \
    "ai $10, $10, 16\n\t" "ai $11, $11, 16\n\t"                                  \
    "ai $12, $12, 16\n\t" "ai $13, $13, 16\n\t"                                  \
    "ai $14, $14, 64\n\t"                                                        \
    NOP1 NOP1 NOP1 NOP1 NOP1 NOP1 NOP1 NOP1

/* bk is 4 or 8 (even, >= 2). loops = bk/2 - 1.
   Prologue loads t0. The counted loop runs `loops` double-steps, then the
   epilogue always retires the last two k-steps (no prefetch past the tile). */
static inline void micro(qword *A0, qword *A1, qword *A2, qword *A3,
                         qword *B, qword *C0, qword *C1, qword *C2, qword *C3,
                         unsigned bk, int do_load) {
    volatile qword in[11] __attribute__((aligned(16)));
    unsigned loops = (bk >> 1) - 1u;
    qword apv;

    in[0] = si_from_ptr(A0);
    in[1] = si_from_ptr(A1);
    in[2] = si_from_ptr(A2);
    in[3] = si_from_ptr(A3);
    in[4] = si_from_ptr(B);
    in[5] = si_from_ptr(C0);
    in[6] = si_from_ptr(C1);
    in[7] = si_from_ptr(C2);
    in[8] = si_from_ptr(C3);
    in[9]  = (qword)spu_splats(loops);
    in[10] = (qword)spu_splats((unsigned)do_load);
    apv = si_from_ptr((const void *)in);

    __asm__ volatile(
        LOAD_ARGS
        ACC_INIT
        PROLOGUE
        "brz $15, .Lep%=\n\t"
        ".align 3\n\t"
        ".Ltop%=:\n\t"
        COMPUTE_X_LOAD_Y
        COMPUTE_Y_LOAD_X
        "ai $15, $15, -1\n\t"
        "brnz $15, .Ltop%=\n\t"
        ".Lep%=:\n\t"
        ".align 3\n\t"
        COMPUTE_X_LOAD_Y
        COMPUTE_Y_ONLY
        DRAIN
        STORES
        :
        : "r"(apv)
        : "memory",
          "$4", "$5", "$6", "$7", "$8", "$9",
          "$10", "$11", "$12", "$13", "$14", "$15",
          "$16", "$17", "$18", "$19", "$20", "$21", "$22", "$23",
          "$24", "$25", "$26", "$27", "$28", "$29", "$30", "$31",
          "$32", "$33", "$34", "$35", "$36", "$37", "$38", "$39",
          "$40", "$41", "$42", "$43", "$44", "$45", "$46", "$47",
          "$48", "$49", "$50", "$51", "$52"
    );
}

static unsigned strip_bk(unsigned remain) {
    return remain >= (unsigned)BK ? (unsigned)BK : 4u;
}

static void gemm_rows(uint64_t eaA, uint64_t eaB, uint64_t eaC,
                      unsigned n, unsigned k, uint64_t row, unsigned nrows) {
    unsigned r, col, strip, bk, phase;

    for (r = 0; r < nrows; ++r) {
        dma_start(0, packtmp, eaA + (row + r) * (uint64_t)k * 8ull, k * 8u, 3);
        dma_wait(3);
        expand_A_row(Aexp[r], packtmp, k);
    }
    if (nrows < (unsigned)RM)
        memset(&Aexp[nrows][0], 0, (unsigned)(RM - nrows) * MAXD * sizeof(qword));

    strip = 0;
    bk = strip_bk(k);
    phase = 0;
    dma_start(0, Bpack[0], eaB + (uint64_t)strip * n * 8ull, bk * n * 8u, 1);
    dma_wait(1);

    for (;;) {
        unsigned next = strip + bk;
        unsigned bk_next = 0;
        unsigned next_phase = phase ^ 1u;
        const double *bbase = Bpack[phase];

        if (next < k) {
            bk_next = strip_bk(k - next);
            dma_start(0, Bpack[next_phase],
                      eaB + (uint64_t)next * n * 8ull,
                      bk_next * n * 8u, next_phase + 1u);
        }

        for (col = 0; col < n; col += (unsigned)CN) {
            expand_tile(bbase, n, col, bk);
            micro(&Aexp[0][strip], &Aexp[1][strip],
                  &Aexp[2][strip], &Aexp[3][strip],
                  &Btile[0][0],
                  &Cexp[0][col], &Cexp[1][col],
                  &Cexp[2][col], &Cexp[3][col],
                  bk, strip == 0);
        }

        if (next >= k)
            break;
        dma_wait(next_phase + 1u);
        phase = next_phase;
        strip = next;
        bk = bk_next;
    }

    for (r = 0; r < nrows; ++r) {
        pack_row(packtmp, Cexp[r], n);
        dma_start(1, packtmp, eaC + (row + r) * (uint64_t)n * 8ull, n * 8u, 3);
        dma_wait(3);
    }
}

int cb_kernel(const cb_ctrl_t *c) {
    uint32_t nspe = c->spe_count;
    uint64_t m, n64, k64, begin, count, row;
    unsigned n, k;
    uint64_t eaA, eaB, eaC;

    if (nspe == 0)
        return 0;

    m = c->m;
    n64 = c->n;
    k64 = c->k;
    cb_slice(m, c->spe_index, nspe, &begin, &count);
    if (count == 0 || begin >= m || n64 == 0)
        return 0;
    if (begin + count > m)
        count = m - begin;

    n = (unsigned)n64;
    k = (unsigned)k64;
    eaA = c->ea_in[0];
    eaB = c->ea_in[1];
    eaC = c->ea_out[0];

    if (k == 0 || n == 0) {
        unsigned bytes = n * 8u;
        memset(packtmp, 0, bytes ? bytes : 16u);
        for (row = 0; row < count; ++row) {
            dma_start(1, packtmp, eaC + (begin + row) * (uint64_t)n * 8ull, bytes, 3);
            dma_wait(3);
        }
        return 0;
    }

    for (row = begin; row < begin + count; ) {
        uint64_t left = begin + count - row;
        unsigned nrows = left >= (uint64_t)RM ? (unsigned)RM : (unsigned)left;
        gemm_rows(eaA, eaB, eaC, n, k, row, nrows);
        row += nrows;
    }
    return 0;
}
