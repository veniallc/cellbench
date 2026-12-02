# CellBench Public Feedback — T08 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `fail_correct`

## Build & Static Check Log (first 4,000 chars)
```
size text=17824 data=816 bss=121232 sum=139872
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "mode": "public",
  "speedup_vs_B1": 0.0,
  "time_ns_max": 0,
  "harness_version": "1.0.0-rc19",
  "reason": "fir",
  "status": "fail_correct",
  "cv_pct": 0.0,
  "roofline_pct": 0.0,
  "baseline_ns": {
    "B0": 1751943321,
    "B1": 1312271429
  },
  "sizes": {
    "n": 2097152,
    "m": 2097152,
    "k": 2097152
  },
  "gflops": 0.0,
  "schema": "cellbench.result.v1",
  "task": "T08",
  "time_ns_median": 0,
  "spe_count": 6,
  "gbytes_per_s": 0.0,
  "time_ns_min": 0,
  "speedup_vs_B0": 0.0,
  "runs": [
    {
      "ns": 2967243,
      "pass": false,
      "max_err_over_bound": 108390.58,
      "kind": "warmup",
      "spe_dec_ticks": [
        205845,
        217841,
        205064,
        217851,
        218404,
        218393
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
