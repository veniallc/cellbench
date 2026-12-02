# T11 Histogram

Count how many times each byte value occurs. `x` is `n` bytes at `ea_in[0]`. Each SPE writes 256 `uint32_t` counts at `ea_out[0] + spe_index * 1024`. The harness poisons all 6 slots and sums `spe_count`.

```c
uint32_t hist[256] = {0};
for (uint64_t i = 0; i < n; i++) hist[x[i]]++;
```

Public size: `n = 16777216`. Hidden range: `n` drawn from `[4000000, 16777216]`, alignment 1. The numbers themselves are drawn at run time.

The summed histogram must be exact. The structured rep is a single repeated byte. Do not write `x`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the bytes. Every byte must be counted by one SPE.
