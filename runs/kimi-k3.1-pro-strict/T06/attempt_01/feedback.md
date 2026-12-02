# CellBench Public Feedback — T06 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `fail_correct`

## Build & Static Check Log (first 4,000 chars)
```
size text=11792 data=816 bss=172560 sum=185168
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "task": "T06",
  "speedup_vs_B0": 0.0,
  "baseline_ns": {
    "B0": 114185063,
    "B1": 84725338
  },
  "time_ns_median": 0,
  "sizes": {
    "n": 1024,
    "m": 1024,
    "k": 1024
  },
  "time_ns_max": 0,
  "speedup_vs_B1": 0.0,
  "reason": "fft l2",
  "roofline_pct": 0.0,
  "mode": "public",
  "schema": "cellbench.result.v1",
  "gflops": 0.0,
  "spe_count": 6,
  "harness_version": "1.0.0-rc19",
  "cv_pct": 0.0,
  "time_ns_min": 0,
  "gbytes_per_s": 0.0,
  "status": "fail_correct",
  "runs": [
    {
      "max_err_over_bound": 230835.11,
      "ns": 7717945,
      "spe_dec_ticks": [
        595236,
        604615,
        586167,
        585690,
        578630,
        601117
      ],
      "pass": false,
      "kind": "warmup"
    }
  ]
}
```
### Public size-index 1
```json
{
  "task": "T06",
  "speedup_vs_B0": 0.0,
  "baseline_ns": {
    "B0": 132607593,
    "B1": 104212544
  },
  "time_ns_median": 0,
  "sizes": {
    "n": 4096,
    "m": 256,
    "k": 4096
  },
  "time_ns_max": 0,
  "speedup_vs_B1": 0.0,
  "reason": "fft l2",
  "roofline_pct": 0.0,
  "mode": "public",
  "schema": "cellbench.result.v1",
  "gflops": 0.0,
  "spe_count": 6,
  "harness_version": "1.0.0-rc19",
  "cv_pct": 0.0,
  "time_ns_min": 0,
  "gbytes_per_s": 0.0,
  "status": "fail_correct",
  "runs": [
    {
      "max_err_over_bound": 196697.52,
      "ns": 12593872,
      "spe_dec_ticks": [
        995561,
        816058,
        817532,
        845903,
        802761,
        735377
      ],
      "pass": false,
      "kind": "warmup"
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
