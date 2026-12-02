# T14 SpMV CSR

`y[i] = sum_{t = rowptr[i]}^{rowptr[i+1]-1} val[t] * x[colidx[t]]`.

`rowptr` is `n + 1` `uint32_t` values at `ea_in[0]`. `n` is the row count. `colidx` is `uint32_t` at `ea_in[1]`. `val` is `float` at `ea_in[2]`. `x` is `n` floats at `ea_in[3]`. Write `n` floats at `ea_out[0]`.

`m` is the allocated entry count per row. The arrays hold `n * m` entries. Trust `rowptr`, not `m`: a row can be shorter. Column indices are in `0 .. n-1`.

Public size: `n = 131072`, `m = 8`. Hidden: `n` drawn from `[32768, 131072]`, `m` drawn from `[1, 32]`. The numbers themselves are drawn at run time.

Per row, against a double reference, `|y - r| <= (nnz_row + 8) * 2^-23 * sum |val * x|`. The structured rep is a band around the diagonal. Do not write the inputs. There is no scratch buffer.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the rows. Every output row must be written.
