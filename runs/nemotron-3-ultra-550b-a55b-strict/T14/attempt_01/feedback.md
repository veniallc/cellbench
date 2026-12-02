# CellBench Public Feedback — T14 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `fail_runtime`

## Build & Static Check Log (first 4,000 chars)
```
kernel.c: In function 'cb_kernel':
kernel.c:11:14: warning: unused variable 'm' [-Wunused-variable]
   11 |     uint64_t m = c->m;
      |              ^
size text=11320 data=816 bss=16912 sum=29048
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
