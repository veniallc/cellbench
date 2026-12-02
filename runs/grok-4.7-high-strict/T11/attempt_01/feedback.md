# CellBench Public Feedback — T11 (Attempt 1/10)

- **Build / Static Check:** `fail_compile`
- **Overall Public Status:** `fail_compile`

## Build & Static Check Log (first 4,000 chars)
```
kernel.c: In function 'cb_kernel':
kernel.c:149:87: error: macro "mfc_get" passed 7 arguments, but takes just 6
  149 |       mfc_get(buf[nslot], nea & ~15ull, (nlen + nskip + 15u) & ~15u, nslot, 0u, 0u, 0u);
      |                                                                                       ^
In file included from kernel.c:3:
/opt/cellbench/toolchain/lib/gcc/spu/9.5.0/include/spu_mfcio.h:195: note: macro "mfc_get" defined here
  195 | #define mfc_get(  ls,ea,size,tag,tid,rid) spu_mfcdma64(ls,mfc_ea2h(ea),mfc_ea2l(ea),size,tag,MFC_CMD_WORD(tid,rid,MFC_GET_CMD))
      | 
kernel.c:149:7: error: 'mfc_get' undeclared (first use in this function)
  149 |       mfc_get(buf[nslot], nea & ~15ull, (nlen + nskip + 15u) & ~15u, nslot, 0u, 0u, 0u);
      |       ^~~~~~~
kernel.c:149:7: note: each undeclared identifier is reported only once for each function it appears in
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
