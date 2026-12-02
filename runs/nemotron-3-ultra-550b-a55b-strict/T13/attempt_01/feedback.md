# CellBench Public Feedback — T13 (Attempt 1/10)

- **Build / Static Check:** `fail_compile`
- **Overall Public Status:** `fail_compile`

## Build & Static Check Log (first 4,000 chars)
```
kernel.c: In function 'cb_kernel':
kernel.c:80:21: note: use '-flax-vector-conversions' to permit conversions between vectors with differing element types or numbers of subparts
   80 |                     mask[k] = spu_splats((int)m);
      |                     ^~~~
In file included from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_intrinsics.h:81,
                 from kernel.c:1:
kernel.c:80:31: error: incompatible types when assigning to type '__vector(4) unsigned int' from type '__vector(4) int'
   80 |                     mask[k] = spu_splats((int)m);
      |                               ^~~~~~~~~~
kernel.c:96:38: warning: implicit declaration of function 'spu_rsqrt'; did you mean 'spu_rsqrte'? [-Wimplicit-function-declaration]
   96 |                     vector float r = spu_rsqrt(r2);
      |                                      ^~~~~~~~~
      |                                      spu_rsqrte
kernel.c:96:38: error: incompatible types when initializing type '__vector(4) float' using type 'int'
kernel.c:108:21: error: parameter list does not match a valid signature for spu_andc()
  108 |                     contrib_x = spu_andc(contrib_x, mask[k]);
      |                     ^~~~~~~~~
kernel.c:109:21: error: parameter list does not match a valid signature for spu_andc()
  109 |                     contrib_y = spu_andc(contrib_y, mask[k]);
      |                     ^~~~~~~~~
kernel.c:110:21: error: parameter list does not match a valid signature for spu_andc()
  110 |                     contrib_z = spu_andc(contrib_z, mask[k]);
      |                     ^~~~~~~~~
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
