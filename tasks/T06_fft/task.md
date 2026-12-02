# T06 Batched complex FFT

Forward, unnormalized, interleaved `float` complex. Each sample is `(re, im)`. There are `B` independent transforms of length `N`. `N` is `n`, `B` is `m`. Input is `ea_in[0]`, output is `ea_out[0]`, both `B * N` complex values, transform-major.

`X[b, k] = sum_n x[b, n] * exp(-2*pi*i*k*n/N)`. Do not divide by `N`.

Public sizes: `N=1024, B=1024` and `N=4096, B=256`. Hidden: `N = 2^j` with `j` drawn from `[8, 13]`, and `B` drawn from `[64, 2^20/N]`.

Per transform, `||o - r||_2 <= 5 * log2(N) * 2^-23 * ||x||_2 * sqrt(N)`, with `r` the double reference.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the batches. Every output element must be written. DMA addresses are 64-bit and 16-byte aligned on this PS3.
