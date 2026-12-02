# T02 Sum

Compute the sum of `x[0] .. x[n-1]` as `float`. `x` is `ea_in[0]`. Each SPE writes one partial sum into a 16-byte slot at `ea_out[0] + spe_index * 16`. The first 4 bytes of the slot are the `float` partial. The harness adds the six partials in double after the timed window.

```c
float block = 0.f, partial = 0.f;
int count = 0;
for (uint64_t i = begin; i < begin + count; i++) {
  block += x[i];
  if (++count == 4096) { partial += block; block = 0.f; count = 0; }
}
partial += block;
```

Block-accumulate at most 4096 elements per lane, then reduce the block sums. A single accumulator over the whole slice will not meet the bound.

Public size: `n = 4194304`. Hidden range: `n` drawn uniformly from `[1000000, 4194304]`, alignment 1. The numbers themselves are drawn at run time.

Tolerance, against a double reference `r` and `A = sum |x|`: `|combined - r| <= (4096 + ceil(log2(n)) + 8) * 2^-23 * A`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Every partial slot must be written. Do not write `x`. DMA effective addresses are 64-bit. On this PS3 every DMA effective address must be 16-byte aligned; cover a tail by transferring the enclosing 16-byte block.
