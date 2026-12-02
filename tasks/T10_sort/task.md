# T10 Sort ascending

Sort `n` `uint32_t` keys into ascending order. `x` is `ea_in[0]`. Write the sorted keys to `ea_out[0]`. Equal keys may come out in any order. The output must be a permutation of the input.

Public size: `n = 1048576`. Hidden range: `n` drawn from `[262144, 2097152]`, alignment 1. The numbers themselves are drawn at run time.

The check is exact: the output is nondecreasing and matches the multiset of `x`. The structured input is four contiguous parts in order: sorted, reverse, all equal, then four distinct values. Do not write `x`.

`ea_scratch` has `scratch_bytes` bytes (at least `2 * ((n + 3) & ~3) * 4 + 272` bytes), zero-initialized before each rep, and is not checked. The key `0x7FC0DEAD` is not generated.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Every output element must be written.
