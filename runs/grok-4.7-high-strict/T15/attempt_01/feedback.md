# CellBench Public Feedback — T15 (Attempt 1/10)

- **Build / Static Check:** `fail_compile`
- **Overall Public Status:** `fail_compile`

## Build & Static Check Log (first 4,000 chars)
```
In file included from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_intrinsics.h:81,
                 from kernel.c:1:
kernel.c: In function 'vrecip':
kernel.c:71:28: error: incompatible type for argument 1 of '__builtin_spu_nmadd'
   71 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |                            ^
      |                            |
      |                            __vector(4) float
kernel.c:71:28: note: expected '__vector(2) double' but argument is of type '__vector(4) float'
kernel.c:71:31: error: incompatible type for argument 2 of '__builtin_spu_nmadd'
   71 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |                               ^
      |                               |
      |                               __vector(4) float
kernel.c:71:31: note: expected '__vector(2) double' but argument is of type '__vector(4) float'
kernel.c:71:34: error: incompatible type for argument 3 of '__builtin_spu_nmadd'
   71 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |                                  ^~~
      |                                  |
      |                                  __vector(4) float
kernel.c:71:34: note: expected '__vector(2) double' but argument is of type '__vector(4) float'
kernel.c:71:7: error: too many arguments to function '__builtin_spu_mul'
   71 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |       ^~~~~~~
kernel.c:71:5: error: void value not ignored as it ought to be
   71 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |     ^
In file included from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_intrinsics.h:81,
                 from kernel.c:1:
kernel.c:72:28: error: incompatible type for argument 1 of '__builtin_spu_nmadd'
   72 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |                            ^
      |                            |
      |                            __vector(4) float
kernel.c:72:28: note: expected '__vector(2) double' but argument is of type '__vector(4) float'
kernel.c:72:31: error: incompatible type for argument 2 of '__builtin_spu_nmadd'
   72 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |                               ^
      |                               |
      |                               __vector(4) float
kernel.c:72:31: note: expected '__vector(2) double' but argument is of type '__vector(4) float'
kernel.c:72:34: error: incompatible type for argument 3 of '__builtin_spu_nmadd'
   72 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |                                  ^~~
      |                                  |
      |                                  __vector(4) float
kernel.c:72:34: note: expected '__vector(2) double' but argument is of type '__vector(4) float'
kernel.c:72:7: error: too many arguments to function '__builtin_spu_mul'
   72 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |       ^~~~~~~
kernel.c:72:5: error: void value not ignored as it ought to be
   72 |   y = spu_mul(y, spu_nmadd(x, y, two));
      |     ^
In file included from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_intrinsics.h:81,
                 from kernel.c:1:
kernel.c: In function 'vsqrt':
kernel.c:82:28: error: incompatible type for argument 1 of '__builtin_spu_nmadd'
   82 |   y = spu_mul(y, spu_nmadd(hx, y2, th));
      |                            ^~
      |                            |
      |                            __vector(4) float
kernel.c:82:28: note: expected '__vector(2) double' but argument is of type '__vector(4) float'
kernel.c:82:32: error: incompatible type for argument 2 of '__builtin_spu_nmadd'
   82 |   y = spu_mul(y, spu_nmadd(hx, y2, th));
      |                                ^~
      |                                |
      |                                __vector(4) float
kernel.c:82:32: note: expected '__vector(2) double' but argument is of type '__vector(4) float'
kernel.c:82:36: error: incompatible type for argument 3 of '__builtin_spu_nmadd'
   82 |   y = spu_mul(y, spu_nmadd(hx, y2, th)
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
