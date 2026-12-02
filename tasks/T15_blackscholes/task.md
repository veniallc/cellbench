# T15 Black-Scholes call and put

For each option `i` in `0 .. n-1`, `S` is `ea_in[0]`, `K` is `ea_in[1]`, `T` is `ea_in[2]`. Write the call at `ea_out[0]` and the put at `ea_out[1]`. All five arrays are `float`. The rate `r` is `fparam[0]` and the volatility `sigma` is `fparam[1]`. Both are drawn again every rep. Do not hardcode them.

```c
d1 = (log(S / K) + (r + 0.5 * sigma * sigma) * T) / (sigma * sqrt(T));
d2 = d1 - sigma * sqrt(T);
df = exp(-r * T);
C = S * normcdf(d1) - K * df * normcdf(d2);
P = K * df * normcdf(-d2) - S * normcdf(-d1);
```

`normcdf(x) = 0.5 * (1 + erf(x / sqrt(2)))`. If `T <= 0` or `sigma <= 0` or `S <= 0` or `K <= 0`, write `0` for both.

Public size: `n = 1048576`. Hidden range: `n` drawn from `[262144, 1048576]`, alignment 1. The numbers themselves are drawn at run time.

Per output, `|o - ref| <= 1e-4 * max(1, |ref|)`, with `ref` from the same formula in double. The structured rep is a deep in-the-money and out-of-the-money mix. Do not write `S`, `K`, or `T`.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the options. Every call and every put must be written.
