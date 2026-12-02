# CellBench Public Feedback — T03 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `fail_correct`

## Build & Static Check Log (first 4,000 chars)
```
size text=12208 data=816 bss=66064 sum=79088
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "task": "T03",
  "gflops": 0.0,
  "baseline_ns": {
    "B0": 42927280,
    "B1": 39842005
  },
  "mode": "public",
  "status": "fail_correct",
  "speedup_vs_B1": 0.0,
  "speedup_vs_B0": 0.0,
  "time_ns_max": 0,
  "time_ns_min": 0,
  "cv_pct": 0.0,
  "reason": "dot correctness",
  "harness_version": "1.0.0-rc19",
  "gbytes_per_s": 0.0,
  "spe_count": 6,
  "roofline_pct": 0.0,
  "sizes": {
    "n": 2097152,
    "m": 2097152,
    "k": 2097152
  },
  "time_ns_median": 0,
  "schema": "cellbench.result.v1",
  "runs": [
    {
      "ns": 128009085,
      "kind": "warmup",
      "spe_dec_ticks": [
        7610450,
        9189646,
        9240075,
        9934176,
        10056921,
        8748041
      ],
      "max_err_over_bound": 510720860.0,
      "pass": false
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
