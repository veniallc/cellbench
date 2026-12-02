#include "cb_kernel.h"
#include <spu_mfcio.h>
#include <spu_intrinsics.h>
#include <stdint.h>

typedef vector float vf;

#define CB_MAX_N 8192u
#define CB_DMA_PARTICLES 1024u
#define CB_OUT_PARTICLES 256u

/* Structure-of-arrays storage makes each iteration handle four sources. */
static float cb_x[CB_MAX_N] __attribute__((aligned(128)));
static float cb_y[CB_MAX_N] __attribute__((aligned(128)));
static float cb_z[CB_MAX_N] __attribute__((aligned(128)));
static float cb_m[CB_MAX_N] __attribute__((aligned(128)));
static float cb_stage[4 * CB_DMA_PARTICLES] __attribute__((aligned(128)));
static vf cb_out[CB_OUT_PARTICLES] __attribute__((aligned(128)));

static inline void cb_wait_tag0(void)
{
    mfc_write_tag_mask(1u);
    mfc_read_tag_status_all();
}

int cb_kernel(const cb_ctrl_t *c)
{
    const uint32_t n = (uint32_t)c->n;
    uint64_t begin, count;
    uint32_t base, i;
    uint32_t used = 0;
    uint64_t flushed = 0;
    const vf eps = spu_splats(0.01f);
    const vf half = spu_splats(0.5f);
    const vf threehalves = spu_splats(1.5f);

    /* Bring in and transpose the shared source array once per SPE. */
    for (base = 0; base < n; base += CB_DMA_PARTICLES) {
        uint32_t left = n - base;
        uint32_t cnt = left < CB_DMA_PARTICLES ? left : CB_DMA_PARTICLES;
        uint32_t k;
        mfc_get(cb_stage, c->ea_in[0] + (uint64_t)base * 16ull,
                cnt * 16u, 0, 0, 0);
        cb_wait_tag0();
        for (k = 0; k < cnt; ++k) {
            cb_x[base + k] = cb_stage[4 * k + 0];
            cb_y[base + k] = cb_stage[4 * k + 1];
            cb_z[base + k] = cb_stage[4 * k + 2];
            cb_m[base + k] = cb_stage[4 * k + 3];
        }
    }

    cb_slice((uint64_t)n, c->spe_index, c->spe_count, &begin, &count);

    /*
     * Four independent accumulation chains keep rounding error comfortably
     * below the required relative bound while also exposing ample ILP.
     * A Newton step raises the reciprocal-square-root estimate to full
     * single-precision accuracy.  The self term needs no branch: its
     * displacement, and hence its contribution, is exactly zero.
     */
#define CB_STEP(AX, AY, AZ, J)                                                \
    do {                                                                      \
        const vf jx = *(const vf *)(cb_x + (J));                              \
        const vf jy = *(const vf *)(cb_y + (J));                              \
        const vf jz = *(const vf *)(cb_z + (J));                              \
        const vf jm = *(const vf *)(cb_m + (J));                              \
        const vf dx = spu_sub(jx, vxi);                                       \
        const vf dy = spu_sub(jy, vyi);                                       \
        const vf dz = spu_sub(jz, vzi);                                       \
        vf r2 = spu_madd(dx, dx, eps);                                        \
        vf q, q2, t, scale;                                                   \
        r2 = spu_madd(dy, dy, r2);                                            \
        r2 = spu_madd(dz, dz, r2);                                            \
        q = spu_rsqrte(r2);                                                   \
        q2 = spu_mul(q, q);                                                   \
        t = spu_mul(spu_mul(r2, half), q2);                                   \
        q = spu_mul(q, spu_sub(threehalves, t));                              \
        scale = spu_mul(jm, spu_mul(q, spu_mul(q, q)));                       \
        (AX) = spu_madd(scale, dx, (AX));                                     \
        (AY) = spu_madd(scale, dy, (AY));                                     \
        (AZ) = spu_madd(scale, dz, (AZ));                                     \
    } while (0)

    for (i = 0; i < (uint32_t)count; ++i) {
        const uint32_t ip = (uint32_t)begin + i;
        const vf vxi = spu_splats(cb_x[ip]);
        const vf vyi = spu_splats(cb_y[ip]);
        const vf vzi = spu_splats(cb_z[ip]);
        vf ax0 = spu_splats(0.0f), ay0 = spu_splats(0.0f), az0 = spu_splats(0.0f);
        vf ax1 = spu_splats(0.0f), ay1 = spu_splats(0.0f), az1 = spu_splats(0.0f);
        vf ax2 = spu_splats(0.0f), ay2 = spu_splats(0.0f), az2 = spu_splats(0.0f);
        vf ax3 = spu_splats(0.0f), ay3 = spu_splats(0.0f), az3 = spu_splats(0.0f);
        vf ax, ay, az;
        uint32_t j = 0;
        union { vf v; float f[4]; } ux, uy, uz;
        float ox, oy, oz;

        for (; j + 15u < n; j += 16u) {
            CB_STEP(ax0, ay0, az0, j);
            CB_STEP(ax1, ay1, az1, j + 4u);
            CB_STEP(ax2, ay2, az2, j + 8u);
            CB_STEP(ax3, ay3, az3, j + 12u);
        }
        if (j < n) {
            CB_STEP(ax0, ay0, az0, j);
            j += 4u;
        }
        if (j < n) {
            CB_STEP(ax1, ay1, az1, j);
            j += 4u;
        }
        if (j < n) {
            CB_STEP(ax2, ay2, az2, j);
        }

        ax = spu_add(spu_add(ax0, ax1), spu_add(ax2, ax3));
        ay = spu_add(spu_add(ay0, ay1), spu_add(ay2, ay3));
        az = spu_add(spu_add(az0, az1), spu_add(az2, az3));
        ux.v = ax;
        uy.v = ay;
        uz.v = az;
        ox = (ux.f[0] + ux.f[1]) + (ux.f[2] + ux.f[3]);
        oy = (uy.f[0] + uy.f[1]) + (uy.f[2] + uy.f[3]);
        oz = (uz.f[0] + uz.f[1]) + (uz.f[2] + uz.f[3]);
        cb_out[used++] = (vf){ox, oy, oz, 0.0f};

        if (used == CB_OUT_PARTICLES) {
            mfc_put(cb_out, c->ea_out[0] + (begin + flushed) * 16ull,
                    CB_OUT_PARTICLES * 16u, 0, 0, 0);
            cb_wait_tag0();
            flushed += used;
            used = 0;
        }
        if ((i & 255u) == 255u) {
            /* The full-buffer case was handled above. */
        }
    }

#undef CB_STEP

    if (used) {
        mfc_put(cb_out, c->ea_out[0] + (begin + flushed) * 16ull,
                used * 16u, 0, 0, 0);
        cb_wait_tag0();
    }
    return 0;
}
