#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>
#include "cb_ctrl.h"
#include "cb_kernel.h"

#define M_TILE 64
#define N_TILE 64
#define K_TILE 128

// Local store buffers (max tile sizes, 16-byte aligned)
static float A_rowmajor[M_TILE * K_TILE] __attribute__((aligned(128)));
static float A_colmajor[K_TILE * M_TILE] __attribute__((aligned(128)));
static float B_local[K_TILE * N_TILE] __attribute__((aligned(128)));
static float C_local[M_TILE * N_TILE] __attribute__((aligned(128)));

#define DMA_TAG 1
#define DMA_TAG_MASK (1u << DMA_TAG)

static inline void dma_wait(void) {
    mfc_write_tag_mask(DMA_TAG_MASK);
    mfc_read_tag_status_all();
}

static inline void dma_get(void *ls, uint64_t ea, uint32_t size) {
    mfc_get(ls, ea, size, DMA_TAG, 0, 0);
}

static inline void dma_put(void *ls, uint64_t ea, uint32_t size) {
    mfc_put(ls, ea, size, DMA_TAG, 0, 0);
}

// Transpose A_rowmajor[m_tile][K_TILE] -> A_colmajor[k_tile][M_TILE]
// Uses 4x4 vector transpose with vec_mergeh/vec_mergel
static void transpose_A(int m_tile, int k_tile) {
    for (int i = 0; i < m_tile; i += 4) {
        for (int t = 0; t < k_tile; t += 4) {
            vector float r0 = *(vector float*)&A_rowmajor[i * K_TILE + t];
            vector float r1 = *(vector float*)&A_rowmajor[(i+1) * K_TILE + t];
            vector float r2 = *(vector float*)&A_rowmajor[(i+2) * K_TILE + t];
            vector float r3 = *(vector float*)&A_rowmajor[(i+3) * K_TILE + t];

            vector float t0 = vec_mergeh(r0, r2);
            vector float t1 = vec_mergeh(r1, r3);
            vector float t2 = vec_mergel(r0, r2);
            vector float t3 = vec_mergel(r1, r3);

            vector float c0 = vec_mergeh(t0, t1);
            vector float c1 = vec_mergel(t0, t1);
            vector float c2 = vec_mergeh(t2, t3);
            vector float c3 = vec_mergel(t2, t3);

            *(vector float*)&A_colmajor[t * M_TILE + i] = c0;
            *(vector float*)&A_colmajor[(t+1) * M_TILE + i] = c1;
            *(vector float*)&A_colmajor[(t+2) * M_TILE + i] = c2;
            *(vector float*)&A_colmajor[(t+3) * M_TILE + i] = c3;
        }
    }
}

// 4x4x4 register-blocked microkernel
// C_local[m_tile][N_TILE] += A_colmajor[k_tile][M_TILE] * B_local[k_tile][N_TILE]
static void gemm_microkernel(int m_tile, int n_tile, int k_tile) {
    for (int i = 0; i < m_tile; i += 4) {
        for (int j = 0; j < n_tile; j += 4) {
            // Load 4x4 C accumulators (stride N_TILE)
            vector float c0 = *(vector float*)&C_local[i * N_TILE + j];
            vector float c1 = *(vector float*)&C_local[(i+1) * N_TILE + j];
            vector float c2 = *(vector float*)&C_local[(i+2) * N_TILE + j];
            vector float c3 = *(vector float*)&C_local[(i+3) * N_TILE + j];

            for (int t = 0; t < k_tile; t += 4) {
                // Load 4 columns of A (each column: 4 rows, stride M_TILE)
                vector float a_c0 = *(vector float*)&A_colmajor[t * M_TILE + i];
                vector float a_c1 = *(vector float*)&A_colmajor[(t+1) * M_TILE + i];
                vector float a_c2 = *(vector float*)&A_colmajor[(t+2) * M_TILE + i];
                vector float a_c3 = *(vector float*)&A_colmajor[(t+3) * M_TILE + i];

                // Load 4 rows of B (each row: 4 cols, stride N_TILE)
                vector float b_r0 = *(vector float*)&B_local[t * N_TILE + j];
                vector float b_r1 = *(vector float*)&B_local[(t+1) * N_TILE + j];
                vector float b_r2 = *(vector float*)&B_local[(t+2) * N_TILE + j];
                vector float b_r3 = *(vector float*)&B_local[(t+3) * N_TILE + j];

                // c_row0 += a_c0[0]*b_r0 + a_c1[0]*b_r1 + a_c2[0]*b_r2 + a_c3[0]*b_r3
                c0 = spu_madd(spu_splat(a_c0, 0), b_r0, c0);
                c0 = spu_madd(spu_splat(a_c1, 0), b_r1, c0);
                c0 = spu_madd(spu_splat(a_c2, 0), b_r2, c0);
                c0 = spu_madd(spu_splat(a_c3, 0), b_r3, c0);

                c1 = spu_madd(spu_splat(a_c0, 1), b_r0, c1);
                c1 = spu_madd(spu_splat(a_c1, 1), b_r1, c1);
                c1 = spu_madd(spu_splat(a_c2, 1), b_r2, c1);
                c1 = spu_madd(spu_splat(a_c3, 1), b_r3, c1);

                c2 = spu_madd(spu_splat(a_c0, 2), b_r0, c2);
                c2 = spu_madd(spu_splat(a_c1, 2), b_r1, c2);
                c2 = spu_madd(spu_splat(a_c2, 2), b_r2, c2);
                c2 = spu_madd(spu_splat(a_c3, 2), b_r3, c2);

                c3 = spu_madd(spu_splat(a_c0, 3), b_r0, c3);
                c3 = spu_madd(spu_splat(a_c1, 3), b_r1, c3);
                c3 = spu_madd(spu_splat(a_c2, 3), b_r2, c3);
                c3 = spu_madd(spu_splat(a_c3, 3), b_r3, c3);
            }

            // Store back
            *(vector float*)&C_local[i * N_TILE + j] = c0;
            *(vector float*)&C_local[(i+1) * N_TILE + j] = c1;
            *(vector float*)&C_local[(i+2) * N_TILE + j] = c2;
            *(vector float*)&C_local[(i+3) * N_TILE + j] = c3;
        }
    }
}

// Load A tile: A[row_start:row_start+m_tile, k_start:k_start+k_tile] -> A_rowmajor[m_tile][K_TILE]
static void load_A_tile(uint64_t A_ea, uint64_t ldk, int row_start, int k_start, int m_tile, int k_tile) {
    for (int i = 0; i < m_tile; i++) {
        uint64_t src_ea = A_ea + ((uint64_t)(row_start + i) * ldk + k_start) * sizeof(float);
        void *dst = &A_rowmajor[i * K_TILE];
        uint32_t size = k_tile * sizeof(float);
        dma_get(dst, src_ea, size);
    }
    dma_wait();
}

// Load B tile: B[k_start:k_start+k_tile, j_start:j_start+n_tile] -> B_local[k_tile][N_TILE]
static void load_B_tile(uint64_t B_ea, uint64_t ldn, int k_start, int j_start, int k_tile, int n_tile) {
    for (int t = 0; t < k_tile; t++) {
        uint64_t src_ea = B_ea + ((uint64_t)(k_start + t) * ldn + j_start) * sizeof(float);
        void *dst = &B_local[t * N_TILE];
        uint32_t size = n_tile * sizeof(float);
        dma_get(dst, src_ea, size);
    }
    dma_wait();
}

// Store C tile: C_local[m_tile][N_TILE] -> C[row_start:row_start+m_tile, j_start:j_start+n_tile]
static void store_C_tile(uint64_t C_ea, uint64_t ldn, int row_start, int j_start, int m_tile, int n_tile) {
    for (int i = 0; i < m_tile; i++) {
        uint64_t dst_ea = C_ea + ((uint64_t)(row_start + i) * ldn + j_start) * sizeof(float);
        void *src = &C_local[i * N_TILE];
        uint32_t size = n_tile * sizeof(float);
        dma_put(src, dst_ea, size);
    }
    dma_wait();
}

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t m = c->m;
    uint64_t n = c->n;
    uint64_t k = c->k;
    uint64_t A_ea = c->ea_in[0];
    uint64_t B_ea = c->ea_in[1];
    uint64_t C_ea = c->ea_out[0];

    uint32_t spe_index = c->spe_index;
    uint32_t spe_count = c->spe_count;

    uint64_t row_start, row_count;
    cb_slice(m, spe_index, spe_count, &row_start, &row_count);

    if (row_count == 0) {
        return 0;
    }

    // Loop over column tiles (N dimension)
    for (uint64_t jj = 0; jj < n; jj += N_TILE) {
        int n_tile = (int)(jj + N_TILE <= n ? N_TILE : n - jj);

        // Loop over row tiles for this SPE
        for (uint64_t ii = row_start; ii < row_start + row_count; ii += M_TILE) {
            int m_tile = (int)(ii + M_TILE <= row_start + row_count ? M_TILE : row_start + row_count - ii);

            // Zero C_local for this tile (stride N_TILE)
            for (int i = 0; i < m_tile; i++) {
                for (int j = 0; j < n_tile; j += 4) {
                    *(vector float*)&C_local[i * N_TILE + j] = spu_splats(0.0f);
                }
            }

            // Loop over K tiles
            for (uint64_t kk = 0; kk < k; kk += K_TILE) {
                int k_tile = (int)(kk + K_TILE <= k ? K_TILE : k - kk);

                // Load B tile for this K tile and J tile
                load_B_tile(B_ea, n, (int)kk, (int)jj, k_tile, n_tile);

                // Load A tile for this row tile and K tile
                load_A_tile(A_ea, k, (int)ii, (int)kk, m_tile, k_tile);

                // Transpose A to column-major for efficient microkernel access
                transpose_A(m_tile, k_tile);

                // Compute C_tile += A_tile * B_tile
                gemm_microkernel(m_tile, n_tile, k_tile);
            }

            // Store C tile to global memory
            store_C_tile(C_ea, n, (int)ii, (int)jj, m_tile, n_tile);
        }
    }

    return 0;
}
