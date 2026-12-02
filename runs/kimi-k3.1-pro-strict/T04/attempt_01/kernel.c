#include "cb_kernel.h"
#include <spu_intrinsics.h>
#include <spu_mfcio.h>
#include <stdint.h>

/* The tiles are deliberately large enough to amortize DMA and small enough
   to leave ample room for code and the harness stack. */
#define RB 96
#define NB 128
#define KC 64

static float a_buf[2][RB * KC] __attribute__((aligned(128)));
static float b_buf[2][KC * NB] __attribute__((aligned(128)));
static float c_buf[RB * NB] __attribute__((aligned(128)));

#define DECL_ROW(r)                                                         \
  vector float c##r##0  = ((const vector float *)cp##r)[0];                 \
  vector float c##r##1  = ((const vector float *)cp##r)[1];                 \
  vector float c##r##2  = ((const vector float *)cp##r)[2];                 \
  vector float c##r##3  = ((const vector float *)cp##r)[3];                 \
  vector float c##r##4  = ((const vector float *)cp##r)[4];                 \
  vector float c##r##5  = ((const vector float *)cp##r)[5];                 \
  vector float c##r##6  = ((const vector float *)cp##r)[6];                 \
  vector float c##r##7  = ((const vector float *)cp##r)[7];                 \
  vector float c##r##8  = ((const vector float *)cp##r)[8];                 \
  vector float c##r##9  = ((const vector float *)cp##r)[9];                 \
  vector float c##r##10 = ((const vector float *)cp##r)[10];                \
  vector float c##r##11 = ((const vector float *)cp##r)[11];                \
  vector float c##r##12 = ((const vector float *)cp##r)[12];                \
  vector float c##r##13 = ((const vector float *)cp##r)[13];                \
  vector float c##r##14 = ((const vector float *)cp##r)[14];                \
  vector float c##r##15 = ((const vector float *)cp##r)[15]

/* Four independent rows by 64 columns.  Keeping the B temporary in this
   scope avoids needing sixteen live B registers in addition to the 64
   accumulators. */
#define STEP(q) do {                                                        \
  vector float bv = ((const vector float *)bp)[q];                          \
  c0##q = spu_madd(v0, bv, c0##q);                                          \
  c1##q = spu_madd(v1, bv, c1##q);                                          \
  c2##q = spu_madd(v2, bv, c2##q);                                          \
  c3##q = spu_madd(v3, bv, c3##q);                                          \
} while (0)

#define STORE_ROW(r) do {                                                   \
  ((vector float *)cp##r)[0]  = c##r##0;                                    \
  ((vector float *)cp##r)[1]  = c##r##1;                                    \
  ((vector float *)cp##r)[2]  = c##r##2;                                    \
  ((vector float *)cp##r)[3]  = c##r##3;                                    \
  ((vector float *)cp##r)[4]  = c##r##4;                                    \
  ((vector float *)cp##r)[5]  = c##r##5;                                    \
  ((vector float *)cp##r)[6]  = c##r##6;                                    \
  ((vector float *)cp##r)[7]  = c##r##7;                                    \
  ((vector float *)cp##r)[8]  = c##r##8;                                    \
  ((vector float *)cp##r)[9]  = c##r##9;                                    \
  ((vector float *)cp##r)[10] = c##r##10;                                   \
  ((vector float *)cp##r)[11] = c##r##11;                                   \
  ((vector float *)cp##r)[12] = c##r##12;                                   \
  ((vector float *)cp##r)[13] = c##r##13;                                   \
  ((vector float *)cp##r)[14] = c##r##14;                                   \
  ((vector float *)cp##r)[15] = c##r##15;                                   \
} while (0)

static __attribute__((noinline)) void
micro4x64(const float *restrict a, const float *restrict b,
          float *restrict c, int row, int col, int kt)
{
  const float *ap0 = a + (row + 0) * KC;
  const float *ap1 = a + (row + 1) * KC;
  const float *ap2 = a + (row + 2) * KC;
  const float *ap3 = a + (row + 3) * KC;
  const float *bp = b + col;
  float *cp0 = c + (row + 0) * NB + col;
  float *cp1 = c + (row + 1) * NB + col;
  float *cp2 = c + (row + 2) * NB + col;
  float *cp3 = c + (row + 3) * NB + col;
  int t;

  DECL_ROW(0);
  DECL_ROW(1);
  DECL_ROW(2);
  DECL_ROW(3);

  for (t = 0; t < kt; ++t) {
    vector float v0 = spu_splats(ap0[0]);
    vector float v1 = spu_splats(ap1[0]);
    vector float v2 = spu_splats(ap2[0]);
    vector float v3 = spu_splats(ap3[0]);

    STEP(0);  STEP(1);  STEP(2);  STEP(3);
    STEP(4);  STEP(5);  STEP(6);  STEP(7);
    STEP(8);  STEP(9);  STEP(10); STEP(11);
    STEP(12); STEP(13); STEP(14); STEP(15);

    ++ap0; ++ap1; ++ap2; ++ap3;
    bp += NB;
  }

  STORE_ROW(0);
  STORE_ROW(1);
  STORE_ROW(2);
  STORE_ROW(3);
}

/* Edge tiles use four vector accumulators, so even narrow remainder tiles
   do not serialize on one floating-point dependency chain. */
static void
generic_tile(const float *restrict a, const float *restrict b,
             float *restrict c, int r0, int r1, int c0, int c1, int kt)
{
  int i, j, t;
  for (i = r0; i < r1; ++i) {
    j = c0;
    for (; j + 16 <= c1; j += 16) {
      const float *ap = a + i * KC;
      const float *bp = b + j;
      float *cp = c + i * NB + j;
      vector float s0 = ((vector float *)cp)[0];
      vector float s1 = ((vector float *)cp)[1];
      vector float s2 = ((vector float *)cp)[2];
      vector float s3 = ((vector float *)cp)[3];
      for (t = 0; t < kt; ++t) {
        vector float av = spu_splats(ap[0]);
        s0 = spu_madd(av, ((const vector float *)bp)[0], s0);
        s1 = spu_madd(av, ((const vector float *)bp)[1], s1);
        s2 = spu_madd(av, ((const vector float *)bp)[2], s2);
        s3 = spu_madd(av, ((const vector float *)bp)[3], s3);
        ++ap;
        bp += NB;
      }
      ((vector float *)cp)[0] = s0;
      ((vector float *)cp)[1] = s1;
      ((vector float *)cp)[2] = s2;
      ((vector float *)cp)[3] = s3;
    }
    for (; j + 4 <= c1; j += 4) {
      const float *ap = a + i * KC;
      const float *bp = b + j;
      float *cp = c + i * NB + j;
      vector float s0 = *(vector float *)cp;
      for (t = 0; t < kt; ++t) {
        vector float av = spu_splats(ap[0]);
        s0 = spu_madd(av, *(const vector float *)bp, s0);
        ++ap;
        bp += NB;
      }
      *(vector float *)cp = s0;
    }
  }
}

static void
start_load(int which, uint64_t ea_a, uint64_t ea_b,
           uint64_t global_row, unsigned int K, unsigned int N,
           int rows, int kb, int kt, int col, int cols)
{
  int i;
  unsigned int tag = (unsigned int)which;
  for (i = 0; i < rows; ++i) {
    uint64_t ea = ea_a + ((global_row + (unsigned int)i) * K + kb) * 4u;
    mfc_get(a_buf[which] + i * KC, ea, (unsigned int)kt * 4u,
            tag, 0, 0);
  }
  for (i = 0; i < kt; ++i) {
    uint64_t ea = ea_b + ((uint64_t)(kb + i) * N + col) * 4u;
    mfc_get(b_buf[which] + i * NB, ea, (unsigned int)cols * 4u,
            tag, 0, 0);
  }
}

static inline void wait_get(int which)
{
  mfc_write_tag_mask(1u << which);
  mfc_read_tag_status_all();
}

int cb_kernel(const cb_ctrl_t *ctrl)
{
  unsigned int M = (unsigned int)ctrl->m;
  unsigned int N = (unsigned int)ctrl->n;
  unsigned int K = (unsigned int)ctrl->k;
  uint64_t row_begin, row_count;
  uint64_t ea_a = ctrl->ea_in[0];
  uint64_t ea_b = ctrl->ea_in[1];
  uint64_t ea_c = ctrl->ea_out[0];
  uint64_t gr;
  int rows_this_spe;

  cb_slice(M, ctrl->spe_index, ctrl->spe_count, &row_begin, &row_count);
  rows_this_spe = (int)row_count;

  for (gr = 0; gr < (uint64_t)rows_this_spe; gr += RB) {
    int rows = rows_this_spe - (int)gr;
    int col;
    if (rows > RB) rows = RB;

    for (col = 0; col < (int)N; col += NB) {
      int cols = (int)N - col;
      int kb, kt, cur;
      int i, nv = rows * (NB / 4);
      vector float zero = spu_splats(0.0f);
      vector float *cz = (vector float *)c_buf;

      if (cols > NB) cols = NB;
      for (i = 0; i < nv; ++i) cz[i] = zero;

      kt = (int)K;
      if (kt > KC) kt = KC;
      start_load(0, ea_a, ea_b, row_begin + gr, K, N,
                 rows, 0, kt, col, cols);

      cur = 0;
      for (kb = 0; kb < (int)K; kb += KC) {
        int next_kb = kb + KC;
        int r, cc;
        int fast_rows, fast_cols;
        const float *aa;
        const float *bb;

        kt = (int)K - kb;
        if (kt > KC) kt = KC;
        wait_get(cur);

        if (next_kb < (int)K) {
          int next_kt = (int)K - next_kb;
          if (next_kt > KC) next_kt = KC;
          start_load(cur ^ 1, ea_a, ea_b, row_begin + gr, K, N,
                     rows, next_kb, next_kt, col, cols);
        }

        aa = a_buf[cur];
        bb = b_buf[cur];
        fast_rows = rows & ~3;
        fast_cols = cols & ~63;

        for (r = 0; r < fast_rows; r += 4)
          for (cc = 0; cc < fast_cols; cc += 64)
            micro4x64(aa, bb, c_buf, r, cc, kt);

        if (fast_cols < cols)
          generic_tile(aa, bb, c_buf, 0, fast_rows,
                       fast_cols, cols, kt);
        if (fast_rows < rows)
          generic_tile(aa, bb, c_buf, fast_rows, rows, 0, cols, kt);

        cur ^= 1;
      }

      for (i = 0; i < rows; ++i) {
        uint64_t ea = ea_c +
          ((row_begin + gr + (unsigned int)i) * N + (unsigned int)col) * 4u;
        mfc_put(c_buf + i * NB, ea, (unsigned int)cols * 4u, 2, 0, 0);
      }
      mfc_write_tag_mask(4);
      mfc_read_tag_status_all();
    }
  }

  return 0;
}
