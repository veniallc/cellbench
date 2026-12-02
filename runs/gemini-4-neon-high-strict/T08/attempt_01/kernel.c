#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>
#include <string.h>

#define CHUNK_VECS   992u
#define CHUNK_FLOATS (CHUNK_VECS * 4u)

#define TAG_GET_0 0u
#define TAG_GET_1 1u
#define TAG_PUT_0 2u
#define TAG_PUT_1 3u
#define TAG_SYNC  4u

static __vector float x_buf[2][1024] __attribute__((aligned(128)));
static __vector float y_buf[2][CHUNK_VECS] __attribute__((aligned(128)));
static __vector float h_splat[64] __attribute__((aligned(128)));
static unsigned char  span_buf[288] __attribute__((aligned(128)));

static inline void dma_wait(uint32_t mask) {
  mfc_write_tag_mask(mask);
  mfc_read_tag_status_all();
}

static void span_put_sync(const void *src, uint64_t ea, uint32_t bytes) {
  const unsigned char *sp = (const unsigned char *)src;
  while (bytes > 0u) {
    uint64_t base = ea & ~15ULL;
    uint32_t skip = (uint32_t)(ea - base);
    uint32_t take = bytes > 240u ? 240u : bytes;
    uint32_t need = (take + skip + 15u) & ~15u;
    if (skip != 0u || (take & 15u) != 0u) {
      mfc_get((void *)span_buf, base, need, TAG_SYNC, 0u, 0u);
      dma_wait(1u << TAG_SYNC);
    }
    memcpy(span_buf + skip, sp, take);
    mfc_put((void *)span_buf, base, need, TAG_SYNC, 0u, 0u);
    dma_wait(1u << TAG_SYNC);
    sp += take;
    ea += take;
    bytes -= take;
  }
}

static inline void start_x_get(uint32_t buf, uint64_t ea_x, uint64_t pos,
                               uint32_t cnt_floats,
                               uint32_t *out_skip, uint32_t *out_bytes) {
  uint64_t src_ea = ea_x + (pos << 2);
  uint64_t base_ea = src_ea & ~15ULL;
  uint32_t skip = (uint32_t)(src_ea - base_ea);
  uint32_t x_bytes = (cnt_floats + 63u) << 2;
  uint32_t dma_bytes = (x_bytes + skip + 15u) & ~15u;
  mfc_get((void *)x_buf[buf], base_ea, dma_bytes, buf, 0u, 0u);
  *out_skip = skip;
  *out_bytes = x_bytes;
}

#define FIR_PROLOGUE_STEP(R15, R14, R13, R12, R11, R10, R9, R8,                \
                          R7,  R6,  R5,  R4,  R3,  R2,  R1, R0,                \
                          CUR, NXT, X_IDX) do {                                \
  __vector float x1 = spu_shuffle(CUR, NXT, p1);                               \
  __vector float x2 = spu_shuffle(CUR, NXT, p2);                               \
  __vector float x3 = spu_shuffle(CUR, NXT, p3);                               \
  R15 = spu_madd(CUR, h60, R15);                                               \
  R14 = spu_madd(CUR, h56, R14);                                               \
  R13 = spu_madd(CUR, h52, R13);                                               \
  R12 = spu_madd(CUR, h48, R12);                                               \
  R11 = spu_madd(CUR, h44, R11);                                               \
  R10 = spu_madd(CUR, h40, R10);                                               \
  R9  = spu_madd(CUR, h36, R9);                                                \
  R8  = spu_madd(CUR, h32, R8);                                                \
  R7  = spu_madd(CUR, h28, R7);                                                \
  R6  = spu_madd(CUR, h24, R6);                                                \
  R5  = spu_madd(CUR, h20, R5);                                                \
  R4  = spu_madd(CUR, h16, R4);                                                \
  R3  = spu_madd(CUR, h12, R3);                                                \
  R2  = spu_madd(CUR, h8,  R2);                                                \
  R1  = spu_madd(CUR, h4,  R1);                                                \
  R0  = spu_mul(CUR,  h0);                                                     \
  CUR = x[X_IDX];                                                              \
  R15 = spu_madd(x1, h61, R15);                                                \
  R14 = spu_madd(x1, h57, R14);                                                \
  R13 = spu_madd(x1, h53, R13);                                                \
  R12 = spu_madd(x1, h49, R12);                                                \
  R11 = spu_madd(x1, h45, R11);                                                \
  R10 = spu_madd(x1, h41, R10);                                                \
  R9  = spu_madd(x1, h37, R9);                                                 \
  R8  = spu_madd(x1, h33, R8);                                                 \
  R7  = spu_madd(x1, h29, R7);                                                 \
  R6  = spu_madd(x1, h25, R6);                                                 \
  R5  = spu_madd(x1, h21, R5);                                                 \
  R4  = spu_madd(x1, h17, R4);                                                 \
  R3  = spu_madd(x1, h13, R3);                                                 \
  R2  = spu_madd(x1, h9,  R2);                                                 \
  R1  = spu_madd(x1, h5,  R1);                                                 \
  R0  = spu_madd(x1, h1,  R0);                                                 \
  R15 = spu_madd(x2, h62, R15);                                                \
  R14 = spu_madd(x2, h58, R14);                                                \
  R13 = spu_madd(x2, h54, R13);                                                \
  R12 = spu_madd(x2, h50, R12);                                                \
  R11 = spu_madd(x2, h46, R11);                                                \
  R10 = spu_madd(x2, h42, R10);                                                \
  R9  = spu_madd(x2, h38, R9);                                                 \
  R8  = spu_madd(x2, h34, R8);                                                 \
  R7  = spu_madd(x2, h30, R7);                                                 \
  R6  = spu_madd(x2, h26, R6);                                                 \
  R5  = spu_madd(x2, h22, R5);                                                 \
  R4  = spu_madd(x2, h18, R4);                                                 \
  R3  = spu_madd(x2, h14, R3);                                                 \
  R2  = spu_madd(x2, h10, R2);                                                 \
  R1  = spu_madd(x2, h6,  R1);                                                 \
  R0  = spu_madd(x2, h2,  R0);                                                 \
  R15 = spu_madd(x3, h63, R15);                                                \
  R14 = spu_madd(x3, h59, R14);                                                \
  R13 = spu_madd(x3, h55, R13);                                                \
  R12 = spu_madd(x3, h51, R12);                                                \
  R11 = spu_madd(x3, h47, R11);                                                \
  R10 = spu_madd(x3, h43, R10);                                                \
  R9  = spu_madd(x3, h39, R9);                                                 \
  R8  = spu_madd(x3, h35, R8);                                                 \
  R7  = spu_madd(x3, h31, R7);                                                 \
  R6  = spu_madd(x3, h27, R6);                                                 \
  R5  = spu_madd(x3, h23, R5);                                                 \
  R4  = spu_madd(x3, h19, R4);                                                 \
  R3  = spu_madd(x3, h15, R3);                                                 \
  R2  = spu_madd(x3, h11, R2);                                                 \
  R1  = spu_madd(x3, h7,  R1);                                                 \
  R0  = spu_madd(x3, h3,  R0);                                                 \
  __asm__ volatile("" ::: "memory");                                           \
} while (0)

#define FIR_STEP(R15, R14, R13, R12, R11, R10, R9, R8,                         \
                 R7,  R6,  R5,  R4,  R3,  R2,  R1, R0,                         \
                 CUR, NXT, X_IDX, Y_IDX) do {                                  \
  __vector float x1 = spu_shuffle(CUR, NXT, p1);                               \
  __vector float x2 = spu_shuffle(CUR, NXT, p2);                               \
  __vector float x3 = spu_shuffle(CUR, NXT, p3);                               \
  R15 = spu_madd(CUR, h60, R15);                                               \
  R14 = spu_madd(CUR, h56, R14);                                               \
  R13 = spu_madd(CUR, h52, R13);                                               \
  R12 = spu_madd(CUR, h48, R12);                                               \
  R11 = spu_madd(CUR, h44, R11);                                               \
  R10 = spu_madd(CUR, h40, R10);                                               \
  R9  = spu_madd(CUR, h36, R9);                                                \
  R8  = spu_madd(CUR, h32, R8);                                                \
  R7  = spu_madd(CUR, h28, R7);                                                \
  R6  = spu_madd(CUR, h24, R6);                                                \
  R5  = spu_madd(CUR, h20, R5);                                                \
  R4  = spu_madd(CUR, h16, R4);                                                \
  R3  = spu_madd(CUR, h12, R3);                                                \
  R2  = spu_madd(CUR, h8,  R2);                                                \
  R1  = spu_madd(CUR, h4,  R1);                                                \
  R0  = spu_mul(CUR,  h0);                                                     \
  CUR = xp[X_IDX];                                                             \
  R15 = spu_madd(x1, h61, R15);                                                \
  R14 = spu_madd(x1, h57, R14);                                                \
  R13 = spu_madd(x1, h53, R13);                                                \
  R12 = spu_madd(x1, h49, R12);                                                \
  R11 = spu_madd(x1, h45, R11);                                                \
  R10 = spu_madd(x1, h41, R10);                                                \
  R9  = spu_madd(x1, h37, R9);                                                 \
  R8  = spu_madd(x1, h33, R8);                                                 \
  R7  = spu_madd(x1, h29, R7);                                                 \
  R6  = spu_madd(x1, h25, R6);                                                 \
  R5  = spu_madd(x1, h21, R5);                                                 \
  R4  = spu_madd(x1, h17, R4);                                                 \
  R3  = spu_madd(x1, h13, R3);                                                 \
  R2  = spu_madd(x1, h9,  R2);                                                 \
  R1  = spu_madd(x1, h5,  R1);                                                 \
  R0  = spu_madd(x1, h1,  R0);                                                 \
  R15 = spu_madd(x2, h62, R15);                                                \
  R14 = spu_madd(x2, h58, R14);                                                \
  R13 = spu_madd(x2, h54, R13);                                                \
  R12 = spu_madd(x2, h50, R12);                                                \
  R11 = spu_madd(x2, h46, R11);                                                \
  R10 = spu_madd(x2, h42, R10);                                                \
  R9  = spu_madd(x2, h38, R9);                                                 \
  R8  = spu_madd(x2, h34, R8);                                                 \
  R7  = spu_madd(x2, h30, R7);                                                 \
  R6  = spu_madd(x2, h26, R6);                                                 \
  R5  = spu_madd(x2, h22, R5);                                                 \
  R4  = spu_madd(x2, h18, R4);                                                 \
  R3  = spu_madd(x2, h14, R3);                                                 \
  R2  = spu_madd(x2, h10, R2);                                                 \
  R1  = spu_madd(x2, h6,  R1);                                                 \
  R0  = spu_madd(x2, h2,  R0);                                                 \
  R15 = spu_madd(x3, h63, R15);                                                \
  R14 = spu_madd(x3, h59, R14);                                                \
  R13 = spu_madd(x3, h55, R13);                                                \
  R12 = spu_madd(x3, h51, R12);                                                \
  R11 = spu_madd(x3, h47, R11);                                                \
  R10 = spu_madd(x3, h43, R10);                                                \
  R9  = spu_madd(x3, h39, R9);                                                 \
  R8  = spu_madd(x3, h35, R8);                                                 \
  R7  = spu_madd(x3, h31, R7);                                                 \
  R6  = spu_madd(x3, h27, R6);                                                 \
  R5  = spu_madd(x3, h23, R5);                                                 \
  R4  = spu_madd(x3, h19, R4);                                                 \
  R3  = spu_madd(x3, h15, R3);                                                 \
  R2  = spu_madd(x3, h11, R2);                                                 \
  R1  = spu_madd(x3, h7,  R1);                                                 \
  R0  = spu_madd(x3, h3,  R0);                                                 \
  yp[Y_IDX] = R15;                                                             \
  __asm__ volatile("" ::: "memory");                                           \
} while (0)

static __attribute__((noinline)) void
fir64_block(const __vector float * __restrict__ x,
            __vector float * __restrict__ y,
            const __vector float * __restrict__ hs,
            uint32_t n_blocks) {
  const __vector unsigned char p1 = {
    4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19
  };
  const __vector unsigned char p2 = {
    8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23
  };
  const __vector unsigned char p3 = {
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27
  };

  const __vector float h0  = hs[0],  h1  = hs[1],  h2  = hs[2],  h3  = hs[3];
  const __vector float h4  = hs[4],  h5  = hs[5],  h6  = hs[6],  h7  = hs[7];
  const __vector float h8  = hs[8],  h9  = hs[9],  h10 = hs[10], h11 = hs[11];
  const __vector float h12 = hs[12], h13 = hs[13], h14 = hs[14], h15 = hs[15];
  const __vector float h16 = hs[16], h17 = hs[17], h18 = hs[18], h19 = hs[19];
  const __vector float h20 = hs[20], h21 = hs[21], h22 = hs[22], h23 = hs[23];
  const __vector float h24 = hs[24], h25 = hs[25], h26 = hs[26], h27 = hs[27];
  const __vector float h28 = hs[28], h29 = hs[29], h30 = hs[30], h31 = hs[31];
  const __vector float h32 = hs[32], h33 = hs[33], h34 = hs[34], h35 = hs[35];
  const __vector float h36 = hs[36], h37 = hs[37], h38 = hs[38], h39 = hs[39];
  const __vector float h40 = hs[40], h41 = hs[41], h42 = hs[42], h43 = hs[43];
  const __vector float h44 = hs[44], h45 = hs[45], h46 = hs[46], h47 = hs[47];
  const __vector float h48 = hs[48], h49 = hs[49], h50 = hs[50], h51 = hs[51];
  const __vector float h52 = hs[52], h53 = hs[53], h54 = hs[54], h55 = hs[55];
  const __vector float h56 = hs[56], h57 = hs[57], h58 = hs[58], h59 = hs[59];
  const __vector float h60 = hs[60], h61 = hs[61], h62 = hs[62], h63 = hs[63];

  __vector float zero = spu_splats(0.0f);
  __vector float a0  = zero, a1  = zero, a2  = zero, a3  = zero;
  __vector float a4  = zero, a5  = zero, a6  = zero, a7  = zero;
  __vector float a8  = zero, a9  = zero, a10 = zero, a11 = zero;
  __vector float a12 = zero, a13 = zero, a14 = zero, a15 = zero;

  __vector float xa = x[0];
  __vector float xb = x[1];

  FIR_PROLOGUE_STEP(a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  xa, xb, 2);
  FIR_PROLOGUE_STEP(a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  xb, xa, 3);
  FIR_PROLOGUE_STEP(a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  xa, xb, 4);
  FIR_PROLOGUE_STEP(a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  xb, xa, 5);
  FIR_PROLOGUE_STEP(a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  xa, xb, 6);
  FIR_PROLOGUE_STEP(a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  xb, xa, 7);
  FIR_PROLOGUE_STEP(a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  xa, xb, 8);
  FIR_PROLOGUE_STEP(a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  xb, xa, 9);
  FIR_PROLOGUE_STEP(a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  xa, xb, 10);
  FIR_PROLOGUE_STEP(a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  xb, xa, 11);
  FIR_PROLOGUE_STEP(a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, xa, xb, 12);
  FIR_PROLOGUE_STEP(a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, xb, xa, 13);
  FIR_PROLOGUE_STEP(a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, xa, xb, 14);
  FIR_PROLOGUE_STEP(a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, xb, xa, 15);
  FIR_PROLOGUE_STEP(a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, xa, xb, 16);

  const __vector float *xp = x + 17;
  __vector float *yp = y;

  do {
    FIR_STEP(a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, xb, xa, 0,  0);
    FIR_STEP(a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  xa, xb, 1,  1);
    FIR_STEP(a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  xb, xa, 2,  2);
    FIR_STEP(a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  xa, xb, 3,  3);
    FIR_STEP(a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  xb, xa, 4,  4);
    FIR_STEP(a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  xa, xb, 5,  5);
    FIR_STEP(a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  xb, xa, 6,  6);
    FIR_STEP(a7,  a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  xa, xb, 7,  7);
    FIR_STEP(a8,  a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  xb, xa, 8,  8);
    FIR_STEP(a9,  a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  xa, xb, 9,  9);
    FIR_STEP(a10, a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  xb, xa, 10, 10);
    FIR_STEP(a11, a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, xa, xb, 11, 11);
    FIR_STEP(a12, a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, xb, xa, 12, 12);
    FIR_STEP(a13, a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, xa, xb, 13, 13);
    FIR_STEP(a14, a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, xb, xa, 14, 14);
    FIR_STEP(a15, a0,  a1,  a2,  a3,  a4,  a5,  a6,  a7,  a8,  a9,  a10, a11, a12, a13, a14, xa, xb, 15, 15);
    xp += 16;
    yp += 16;
  } while (--n_blocks != 0u);
}

int cb_kernel(const cb_ctrl_t *c) {
  uint64_t n = c->n;
  uint32_t spe = c->spe_index;
  uint32_t nspe = c->spe_count;

  if (n == 0ULL || nspe == 0u || spe >= nspe) {
    return 0;
  }

  uint64_t ea_x = c->ea_in[0];
  uint64_t ea_h = c->ea_in[1];
  uint64_t ea_y = c->ea_out[0];

  uint32_t lead_floats = 0u;
  uint64_t start, end;

  if ((ea_y & 3ULL) == 0ULL) {
    lead_floats = ((128u - (uint32_t)(ea_y & 127ULL)) & 127u) >> 2;
    if (n <= (uint64_t)lead_floats + 32ULL * (uint64_t)nspe) {
      if (spe != 0u) return 0;
      start = 0ULL;
      end = n;
    } else {
      uint64_t n_cl = (n - (uint64_t)lead_floats) >> 5;
      uint64_t b_begin, b_count;
      cb_slice(n_cl, spe, nspe, &b_begin, &b_count);
      start = (spe == 0u) ? 0ULL : (uint64_t)lead_floats + (b_begin << 5);
      end   = (spe == nspe - 1u) ? n : (uint64_t)lead_floats + ((b_begin + b_count) << 5);
    }
  } else {
    if (spe != 0u) return 0;
    start = 0ULL;
    end = n;
  }

  if (start >= end) {
    return 0;
  }

  /* Load and splat the 64 filter taps */
  {
    uint64_t h_base = ea_h & ~15ULL;
    uint32_t h_skip = (uint32_t)(ea_h - h_base);
    uint32_t h_need = (256u + h_skip + 15u) & ~15u;
    float h_f[64];
    mfc_get((void *)span_buf, h_base, h_need, TAG_SYNC, 0u, 0u);
    dma_wait(1u << TAG_SYNC);
    memcpy(h_f, span_buf + h_skip, 256u);
    for (uint32_t t = 0u; t < 64u; t++) {
      h_splat[t] = spu_splats(h_f[t]);
    }
  }

  /* If SPE 0 starts at a non-16-byte-aligned 4-byte address, align it first */
  if (spe == 0u && (ea_y & 3ULL) == 0ULL && (ea_y & 15ULL) != 0ULL) {
    uint64_t total = end - start;
    uint32_t lead_cnt = (uint64_t)lead_floats < total ? lead_floats : (uint32_t)total;
    uint32_t skip0, bytes0;
    start_x_get(TAG_GET_0, ea_x, start, lead_cnt, &skip0, &bytes0);
    dma_wait(1u << TAG_GET_0);
    if (skip0 != 0u) {
      memmove((void *)x_buf[0], ((unsigned char *)x_buf[0]) + skip0, bytes0);
    }
    fir64_block(x_buf[0], y_buf[0], h_splat, 1u);
    span_put_sync((const void *)y_buf[0], ea_y + (start << 2), lead_cnt << 2);
    start += (uint64_t)lead_cnt;
    if (start >= end) {
      return 0;
    }
  }

  /* Double-buffered main pipeline */
  uint64_t total = end - start;
  uint64_t num_chunks = (total + (uint64_t)CHUNK_FLOATS - 1ULL) / (uint64_t)CHUNK_FLOATS;

  uint32_t x_skip[2] = { 0u, 0u };
  uint32_t x_bytes[2] = { 0u, 0u };
  uint32_t put_active[2] = { 0u, 0u };

  {
    uint32_t cnt0 = (total > (uint64_t)CHUNK_FLOATS) ? CHUNK_FLOATS : (uint32_t)total;
    start_x_get(0u, ea_x, start, cnt0, &x_skip[0], &x_bytes[0]);
  }

  for (uint64_t chunk = 0ULL; chunk < num_chunks; chunk++) {
    uint32_t buf = (uint32_t)(chunk & 1ULL);
    uint32_t next_buf = buf ^ 1u;

    uint64_t pos = start + chunk * (uint64_t)CHUNK_FLOATS;
    uint32_t cnt = (pos + (uint64_t)CHUNK_FLOATS <= end)
                   ? CHUNK_FLOATS
                   : (uint32_t)(end - pos);

    if (chunk + 1ULL < num_chunks) {
      uint64_t next_pos = pos + (uint64_t)CHUNK_FLOATS;
      uint32_t next_cnt = (next_pos + (uint64_t)CHUNK_FLOATS <= end)
                          ? CHUNK_FLOATS
                          : (uint32_t)(end - next_pos);
      start_x_get(next_buf, ea_x, next_pos, next_cnt,
                  &x_skip[next_buf], &x_bytes[next_buf]);
    }

    uint32_t wait_mask = (1u << buf) | (put_active[buf] ? (1u << (2u + buf)) : 0u);
    dma_wait(wait_mask);
    put_active[buf] = 0u;

    if (x_skip[buf] != 0u) {
      memmove((void *)x_buf[buf], ((unsigned char *)x_buf[buf]) + x_skip[buf], x_bytes[buf]);
    }

    uint32_t cur_vecs = (cnt + 3u) >> 2;
    uint32_t n_blocks = (cur_vecs + 15u) >> 4;
    fir64_block(x_buf[buf], y_buf[buf], h_splat, n_blocks);

    uint64_t dst_ea = ea_y + (pos << 2);
    uint32_t out_bytes = cnt << 2;

    if ((dst_ea & 15ULL) == 0ULL) {
      uint32_t full_bytes = out_bytes & ~15u;
      uint32_t rem_bytes = out_bytes & 15u;
      if (full_bytes != 0u) {
        mfc_put((void *)y_buf[buf], dst_ea, full_bytes, 2u + buf, 0u, 0u);
        put_active[buf] = 1u;
      }
      if (rem_bytes != 0u) {
        uint64_t tail_ea = dst_ea + (uint64_t)full_bytes;
        mfc_get((void *)span_buf, tail_ea, 16u, TAG_SYNC, 0u, 0u);
        dma_wait(1u << TAG_SYNC);
        memcpy(span_buf, ((const unsigned char *)y_buf[buf]) + full_bytes, rem_bytes);
        mfc_put((void *)span_buf, tail_ea, 16u, TAG_SYNC, 0u, 0u);
        dma_wait(1u << TAG_SYNC);
      }
    } else {
      span_put_sync((const void *)y_buf[buf], dst_ea, out_bytes);
    }
  }

  uint32_t drain_mask = (put_active[0] ? (1u << TAG_PUT_0) : 0u) |
                        (put_active[1] ? (1u << TAG_PUT_1) : 0u);
  if (drain_mask != 0u) {
    dma_wait(drain_mask);
  }

  return 0;
}
