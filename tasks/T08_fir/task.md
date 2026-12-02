# T08 FIR

64-tap filter in `float`. `y[i] = sum_{t=0}^{63} h[t] * x[i+t]` for `i` in `0 .. n-1`. `x` has `n+63` samples at `ea_in[0]`. `h` has 64 samples at `ea_in[1]`. `y` has `n` samples at `ea_out[0]`.

Public size: `n = 2097152`. Hidden: `n` drawn from `[500000, 2097152]`, alignment 1. The numbers themselves are drawn at run time. The tail may not be a multiple of 4. Do not write past `n`.

Per output, against a double reference: `|y - r| <= (64 + 8) * 2^-23 * sum_t |h[t] * x[i+t]|`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the outputs. Every output element must be written.
