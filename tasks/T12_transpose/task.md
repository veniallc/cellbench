# T12 Transpose

Transpose a row-major `float` matrix. `A` has `m` rows and `n` columns at `ea_in[0]`. Write the `n` by `m` transpose at `ea_out[0]`, so `out[j * m + i] = A[i * n + j]`.

Public size: `m = n = 2048`. Hidden: `m` and `n` are drawn from `[512, 2048]`, both multiples of 4. The numbers themselves are drawn at run time.

The result is exact. The structured rep fills `A` with `0, 1, 2, ...`. Do not write `A`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the rows. Every output element must be written.
