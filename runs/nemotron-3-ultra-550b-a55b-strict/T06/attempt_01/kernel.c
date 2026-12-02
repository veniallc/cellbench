#include "cb_ctrl.h"
#include "cb_dma.h"
#include <math.h>
#include <stdint.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

typedef struct { float re, im; } complex_t;

static complex_t data[8192] __attribute__((aligned(16)));
static complex_t twiddle[4096] __attribute__((aligned(16)));
static uint16_t bitrev[8192] __attribute__((aligned(16)));

int cb_kernel(const cb_ctrl_t *c) {
    uint64_t N = c->n;
    uint64_t B = c->m;
    uint64_t ea_in = c->ea_in[0];
    uint64_t ea_out = c->ea_out[0];

    uint64_t batch_begin, batch_count;
    cb_slice(B, c->spe_index, c->spe_count, &batch_begin, &batch_count);
    if (batch_count == 0) return 0;

    int log2N = 0;
    while ((1ULL << log2N) < N) log2N++;

    for (int k = 0; k < N/2; k++) {
        float angle = -2.0f * M_PI * k / N;
        twiddle[k].re = cosf(angle);
        twiddle[k].im = sinf(angle);
    }

    for (int i = 0; i < N; i++) {
        int rev = 0;
        int x = i;
        for (int b = 0; b < log2N; b++) {
            rev = (rev << 1) | (x & 1);
            x >>= 1;
        }
        bitrev[i] = (uint16_t)rev;
    }

    for (uint64_t b = 0; b < batch_count; b++) {
        uint64_t batch_idx = batch_begin + b;
        uint64_t batch_offset = batch_idx * N;
        uint64_t ea_in_batch = ea_in + batch_offset * sizeof(complex_t);
        uint64_t ea_out_batch = ea_out + batch_offset * sizeof(complex_t);

        cb_xfer(0, data, ea_in_batch, (unsigned int)(N * sizeof(complex_t)));

        for (int i = 0; i < N; i++) {
            int j = bitrev[i];
            if (i < j) {
                complex_t tmp = data[i];
                data[i] = data[j];
                data[j] = tmp;
            }
        }

        for (int s = 1; s <= log2N; s++) {
            int m = 1 << s;
            int m2 = m >> 1;
            int step = N >> s;

            for (int k = 0; k < N; k += m) {
                for (int j = 0; j < m2; j++) {
                    int idx1 = k + j;
                    int idx2 = k + j + m2;

                    complex_t u = data[idx1];
                    complex_t v = data[idx2];
                    complex_t w = twiddle[j * step];

                    float vr = v.re * w.re - v.im * w.im;
                    float vi = v.re * w.im + v.im * w.re;

                    data[idx1].re = u.re + vr;
                    data[idx1].im = u.im + vi;
                    data[idx2].re = u.re - vr;
                    data[idx2].im = u.im - vi;
                }
            }
        }

        cb_xfer(1, data, ea_out_batch, (unsigned int)(N * sizeof(complex_t)));
    }

    return 0;
}
