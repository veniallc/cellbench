# CellBench Public Feedback — T12 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `fail_runtime`

## Build & Static Check Log (first 4,000 chars)
```
In file included from kernel.c:2:
kernel.c: In function 'put_tile':
kernel.c:31:21: warning: passing argument 1 of 'spu_mfcdma64' discards 'const' qualifier from pointer target type [-Wdiscarded-qualifiers]
   31 |         mfc_put(src + col * rows, ea, bytes, 1, 0, 0);
      |                 ~~~~^~~~~~~~~~~~
In file included from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_intrinsics.h:81,
                 from /opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_mfcio.h:25,
                 from kernel.c:2:
/opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_internals.h:400:29: note: expected 'volatile void *' but argument is of type 'const float *'
  400 | spu_mfcdma64(volatile void *ls, unsigned int eahi, unsigned int ealow, unsigned int size, unsigned int tagid, unsigned int cmd)
      |              ~~~~~~~~~~~~~~~^~
size text=4888 data=816 bss=173328 sum=179032
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "reason": "signal 7",
  "status": "fail_runtime",
  "schema": "cellbench.result.v1"
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
