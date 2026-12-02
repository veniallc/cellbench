# T13 N-body acceleration

`n` particles. Each is a `float4` `{x, y, z, m}` at `ea_in[0]`. Write `float4` `{ax, ay, az, 0}` at `ea_out[0]`. Softening `eps2 = 0.01`, `G = 1`. Skip `j == i`.

```c
ax = ay = az = 0;
for (j = 0; j < n; j++) if (j != i) {
  dx = x[j] - x[i]; dy = y[j] - y[i]; dz = z[j] - z[i];
  r2 = dx*dx + dy*dy + dz*dz + 0.01;
  s = m[j] / (r2 * sqrt(r2));
  ax += s * dx; ay += s * dy; az += s * dz;
}
```

Public size: `n = 4096`. Hidden range: `n` drawn from `[1024, 8192]`, multiple of 4. The numbers themselves are drawn at run time.

Per component, against a double reference, `|a - r| <= 2^-13 * sum_j |term_j|`. The `w` lane must be `0`. The structured rep is two tight clusters. Do not write the input.

Your kernel runs on `spe_count` SPEs; `spe_index` tells you which one. Partition the particles. Every output particle must be written.
