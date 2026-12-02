# T07 2-D convolution

Valid 3×3 convolution in `float`. The image is `H × W` at `ea_in[0]`, row-major. `H` is `m`, `W` is `n`. The nine weights are at `ea_in[1]`, row-major. The output has `H - 2` rows of `W - 2` floats at `ea_out[0]`, with each output row padded to a 4-float (16-byte) stride: `stride = ((W - 2) + 3) & ~3`, so `out[i * stride + j]` holds row `i`, column `j` (`0 <= i < H - 2`, `0 <= j < W - 2`). Padding floats `W - 2 <= j < stride` are ignored.

`out[i * stride + j] = sum_{di=0..2} sum_{dj=0..2} w[di*3+dj] * img[(i+di)*W + (j+dj)]`.

Public size: `H = W = 2048`. Hidden: `H` and `W` are drawn independently from `[512, 2048]`, alignment 1. A row may start at an address that is not 16-byte aligned. DMA the enclosing 16-byte block.

Per output element, against a double reference: `|o - r| <= (9 + 4) * 2^-23 * sum |w * p|`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the output rows. Every output element must be written. DMA addresses are 64-bit and 16-byte aligned on this PS3.
