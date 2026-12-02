# CellBench Public Feedback — T11 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `fail_correct`

## Build & Static Check Log (first 4,000 chars)
```
size text=13768 data=816 bss=51856 sum=66440
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "status": "fail_correct",
  "gflops": 0.0,
  "reason": "extra",
  "sizes": {
    "n": 16777216,
    "m": 16777216,
    "k": 16777216
  },
  "roofline_pct": 0.0,
  "schema": "cellbench.result.v1",
  "baseline_ns": {
    "B0": 104741867,
    "B1": 85111466
  },
  "speedup_vs_B1": 0.0,
  "time_ns_median": 0,
  "gbytes_per_s": 0.0,
  "time_ns_min": 0,
  "mode": "public",
  "cv_pct": 0.0,
  "speedup_vs_B0": 0.0,
  "time_ns_max": 0,
  "spe_count": 6,
  "harness_version": "1.0.0-rc19",
  "task": "T11",
  "runs": [
    {
      "kind": "warmup",
      "ns": 78804736,
      "spe_dec_ticks": [
        5335797,
        6274572,
        6034602,
        5301269,
        5993621,
        2274022
      ],
      "max_err_over_bound": 1,
      "pass": false
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
