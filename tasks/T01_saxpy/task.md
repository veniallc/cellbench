# T01 SAXPY

Compute `out[i] = a * x[i] + y[i]` for `i` in `0 .. n-1`. `a` is `fparam[0]`, drawn again every rep from the same distribution as the inputs. Do not hardcode it. `x` is `ea_in[0]`, `y` is `ea_in[1]`, `out` is `ea_out[0]`. All three are `n` little-element arrays of `float`, 128-byte aligned at element 0. `n` may be any integer in the hidden range, so handle a tail.

```c
for (uint64_t i = 0; i < n; i++)
  out[i] = a * x[i] + y[i];
```

Public sizes: `n = 1048576` and `n = 3145728`. Hidden range: `n` drawn uniformly from `[1000000, 3145728]`, alignment 1. The numbers themselves are drawn at run time.

Tolerance, per element, against a double reference `r`: `|out - r| <= 2 * 2^-23 * (|a*x| + |y|)`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Every output element must be written. Do not write the input arrays. DMA effective addresses in the control block are full 64-bit values; pass them straight to `mfc_get` / `mfc_put`.

On this PS3, every DMA effective address must be 16-byte aligned, including transfers of 1, 2, 4 or 8 bytes. A misaligned DMA raises SIGBUS in the harness. Cover an unaligned element by transferring the enclosing 16-byte block. Buffers are padded so that tail block is mapped.
