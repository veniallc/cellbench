# T04 SGEMM

Compute `C = A * B` in `float`, row-major. `A` is `m x k` at `ea_in[0]`, `B` is `k x n` at `ea_in[1]`, `C` is `m x n` at `ea_out[0]`. `m`, `n`, and `k` are the control-block fields.

`C[i, j] = sum_t A[i, t] * B[t, j]`.

Public sizes: `512` and `1024` for all three dimensions. Hidden: each of `m`, `n`, `k` is drawn from `[256, 1024]` and rounded to a multiple of 4.

Tolerance per element, against a double reference: `|C - r| <= (k + 8) * 2^-23 * sum_t |A[i,t] * B[t,j]|`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the rows. Every output element must be written. DMA addresses are 64-bit and 16-byte aligned on this PS3.
