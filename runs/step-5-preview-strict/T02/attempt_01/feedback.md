# CellBench Public Feedback — T02 (Attempt 1/10)

- **Build / Static Check:** `fail_compile`
- **Overall Public Status:** `fail_compile`

## Build & Static Check Log (first 4,000 chars)
```
kernel.c: In function 'cb_kernel':
kernel.c:93:9: error: unknown type name 'size_t'
   93 |         size_t size;
      |         ^~~~~~
kernel.c:31:1: note: 'size_t' is defined in header '<stddef.h>'; did you forget to '#include <stddef.h>'?
   30 | #include <spu_mfcio.h>
  +++ |+#include <stddef.h>
   31 | 
kernel.c:105:18: error: 'size_t' undeclared (first use in this function)
  105 |         size = ((size_t)off + ((size_t)cnt << 2) + 15u) & ~(size_t)15u;
      |                  ^~~~~~
kernel.c:105:18: note: 'size_t' is defined in header '<stddef.h>'; did you forget to '#include <stddef.h>'?
kernel.c:105:18: note: each undeclared identifier is reported only once for each function it appears in
kernel.c:105:25: error: expected ')' before 'off'
  105 |         size = ((size_t)off + ((size_t)cnt << 2) + 15u) & ~(size_t)15u;
      |                ~        ^~~
      |                         )
kernel.c:105:68: error: expected ';' before numeric constant
  105 |         size = ((size_t)off + ((size_t)cnt << 2) + 15u) & ~(size_t)15u;
      |                                                                    ^~~
      |                                                                    ;
In file included from kernel.c:30:
kernel.c:126:49: error: expected ')' before 'noff'
  126 |                         (unsigned int)(((size_t)noff + ((size_t)ncnt << 2)
      |                                        ~        ^~~~
kernel.c:127:59: error: expected ')' before numeric constant
  127 |                                         + 15u) & ~(size_t)15u), TAG1, 0, 0);
      |                                                           ^~~
kernel.c:126:39: note: to match this '('
  126 |                         (unsigned int)(((size_t)noff + ((size_t)ncnt << 2)
      |                                       ^
kernel.c:140:46: error: expected ')' before 'cnt'
  140 |                                      (size_t)cnt << 2);
      |                                              ^~~
      |                                              )
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
