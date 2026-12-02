# CellBench Public Feedback — T04 (Attempt 1/10)

- **Build / Static Check:** `fail_compile`
- **Overall Public Status:** `fail_compile`

## Build & Static Check Log (first 4,000 chars)
```
kernel.c: In function 'transpose_A':
kernel.c:43:31: warning: implicit declaration of function 'vec_mergeh' [-Wimplicit-function-declaration]
   43 |             vector float t0 = vec_mergeh(r0, r2);
      |                               ^~~~~~~~~~
kernel.c:43:31: error: incompatible types when initializing type '__vector(4) float' using type 'int'
kernel.c:44:31: error: incompatible types when initializing type '__vector(4) float' using type 'int'
   44 |             vector float t1 = vec_mergeh(r1, r3);
      |                               ^~~~~~~~~~
kernel.c:45:31: warning: implicit declaration of function 'vec_mergel' [-Wimplicit-function-declaration]
   45 |             vector float t2 = vec_mergel(r0, r2);
      |                               ^~~~~~~~~~
kernel.c:45:31: error: incompatible types when initializing type '__vector(4) float' using type 'int'
kernel.c:46:31: error: incompatible types when initializing type '__vector(4) float' using type 'int'
   46 |             vector float t3 = vec_mergel(r1, r3);
      |                               ^~~~~~~~~~
kernel.c:48:31: error: incompatible types when initializing type '__vector(4) float' using type 'int'
   48 |             vector float c0 = vec_mergeh(t0, t1);
      |                               ^~~~~~~~~~
kernel.c:49:31: error: incompatible types when initializing type '__vector(4) float' using type 'int'
   49 |             vector float c1 = vec_mergel(t0, t1);
      |                               ^~~~~~~~~~
kernel.c:50:31: error: incompatible types when initializing type '__vector(4) float' using type 'int'
   50 |             vector float c2 = vec_mergeh(t2, t3);
      |                               ^~~~~~~~~~
kernel.c:51:31: error: incompatible types when initializing type '__vector(4) float' using type 'int'
   51 |             vector float c3 = vec_mergel(t2, t3);
      |                               ^~~~~~~~~~
In file included from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_intrinsics.h:81,
                 from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_mfcio.h:25,
                 from kernel.c:1:
kernel.c: In function 'gemm_microkernel':
kernel.c:86:31: warning: implicit declaration of function 'spu_splat'; did you mean 'spu_splats'? [-Wimplicit-function-declaration]
   86 |                 c0 = spu_madd(spu_splat(a_c0, 0), b_r0, c0);
      |                               ^~~~~~~~~
kernel.c:86:17: error: parameter list does not match a valid signature for spu_madd()
   86 |                 c0 = spu_madd(spu_splat(a_c0, 0), b_r0, c0);
      |                 ^~
kernel.c:87:17: error: parameter list does not match a valid signature for spu_madd()
   87 |                 c0 = spu_madd(spu_splat(a_c1, 0), b_r1, c0);
      |                 ^~
kernel.c:88:17: error: parameter list does not match a valid signature for spu_madd()
   88 |                 c0 = spu_madd(spu_splat(a_c2, 0), b_r2, c0);
      |                 ^~
kernel.c:89:17: error: parameter list does not match a valid signature for spu_madd()
   89 |                 c0 = spu_madd(spu_splat(a_c3, 0), b_r3, c0);
      |                 ^~
kernel.c:91:17: error: parameter list does not match a valid signature for spu_madd()
   91 |                 c1 = spu_madd(spu_splat(a_c0, 1), b_r0, c1);
      |                 ^~
kernel.c:92:17: error: parameter list does not match a valid signature for spu_madd()
   92 |                 c1 = spu_madd(spu_splat(a_c1, 1), b_r1, c1);
      |                 ^~
kernel.c:93:17: error: parameter list does not match a valid signature for spu_madd()
   93 |                 c1 = spu_madd(spu_splat(a_c2, 1), b_r2, c1);
      |                 ^~
kernel.c:94:17: error: parameter list does not match a valid signature for spu_madd()
   94 |                 c1 = spu_madd(spu_splat(a_c3, 1), b_r3, c1);
      |                 ^~
kernel.c:96:17: error: parameter list does not match a valid signature for spu_madd()
   96 |                 c2 = sp
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
