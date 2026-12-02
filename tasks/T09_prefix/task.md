# T09 Inclusive prefix sum

`out[i] = sum_{j=0}^{i} x[j]` for `i` in `0 .. n-1`, wrapping modulo 2^32. `x` and `out` are `uint32_t`. `x` is `ea_in[0]`. `out` is `ea_out[0]`.

```c
uint32_t s = 0;
for (uint64_t i = 0; i < n; i++) { s += x[i]; out[i] = s; }
```

Public size: `n = 4194304`. Hidden range: `n` drawn from `[1000000, 4194304]`, alignment 1. The numbers themselves are drawn at run time.

The result is exact. Every output element must be written. Do not write `x`.

`ea_scratch` has 256 bytes, shared by all SPEs and zero-initialized before each rep. It is not checked. A correct kernel may use it to publish a per-SPE total and a ready flag.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the array.
