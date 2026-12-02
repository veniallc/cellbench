# T03 Dot

Compute the dot product of `x[0..n)` and `y[0..n)` in `double`. `x` is `ea_in[0]`, `y` is `ea_in[1]`. Each SPE writes one partial into the 16-byte slot at `ea_out[0] + spe_index * 16`. The first 8 bytes are the `double` partial. The harness adds the six partials in double after the timed window.

Block-accumulate at most 4096 elements per lane, then reduce. A single accumulator over the whole slice will not meet the bound.

Public size: `n = 2097152`. Hidden range: `n` drawn from `[500000, 2097152]`, alignment 1.

Tolerance: `|combined - r| <= (4096 + ceil(log2(n)) + 8) * 2^-53 * sum(|x*y|)`, with `r` the double reference.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Every partial slot must be written. DMA addresses are 64-bit and must be 16-byte aligned on this PS3.
