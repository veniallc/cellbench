# CellBench Public Feedback — T13 (Attempt 1/10)

- **Build / Static Check:** `fail_compile`
- **Overall Public Status:** `fail_compile`

## Build & Static Check Log (first 4,000 chars)
```
In file included from kernel.c:24:
kernel.c: In function 'store_out':
kernel.c:84:17: warning: passing argument 1 of 'spu_mfcdma64' discards 'const' qualifier from pointer target type [-Wdiscarded-qualifiers]
   84 |         mfc_put(src, ea, bytes, tag, 0, 0);
      |                 ^~~
In file included from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_intrinsics.h:81,
                 from kernel.c:23:
/opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_internals.h:400:29: note: expected 'volatile void *' but argument is of type 'const void *'
  400 | spu_mfcdma64(volatile void *ls, unsigned int eahi, unsigned int ealow, unsigned int size, unsigned int tagid, unsigned int cmd)
      |              ~~~~~~~~~~~~~~~^~
kernel.c: In function 'cb_kernel':
kernel.c:182:23: warning: implicit declaration of function 'spu_rsqrta'; did you mean 'spu_rsqrte'? [-Wimplicit-function-declaration]
  182 |                 ee  = spu_rsqrta(r2);                /* ~8 bit estimate   */
      |                       ^~~~~~~~~~
      |                       spu_rsqrte
kernel.c:182:23: error: incompatible types when assigning to type '__vector(4) float' from type 'int'
kernel.c:202:39: warning: implicit declaration of function 'sqrtf' [-Wimplicit-function-declaration]
  202 |                 float sg = mm / (rr * sqrtf(rr));
      |                                       ^~~~~
kernel.c:202:39: warning: incompatible implicit declaration of built-in function 'sqrtf'
kernel.c:28:1: note: include '<math.h>' or provide a declaration of 'sqrtf'
   27 | #include "cb_kernel.h"
  +++ |+#include <math.h>
   28 |
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
