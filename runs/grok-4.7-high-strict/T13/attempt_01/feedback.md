# CellBench Public Feedback — T13 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `239.3163x`

## Build & Static Check Log (first 4,000 chars)
```
size text=11720 data=816 bss=60560 sum=73096
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "harness_version": "1.0.0-rc19",
  "speedup_vs_B0": 257.548458,
  "schema": "cellbench.result.v1",
  "reason": "",
  "baseline_ns": {
    "B0": 1438601817,
    "B1": 1336761516
  },
  "mode": "public",
  "task": "T13",
  "sizes": {
    "n": 4096,
    "m": 4096,
    "k": 4096
  },
  "cv_pct": 0.0329,
  "spe_count": 6,
  "gflops": 60.071468,
  "time_ns_min": 5585476,
  "time_ns_max": 5590389,
  "roofline_pct": 39.109,
  "time_ns_median": 5585752,
  "gbytes_per_s": 0.023465,
  "speedup_vs_B1": 239.316303,
  "status": "pass",
  "runs": [
    {
      "ns": 5707406,
      "max_err_over_bound": 0.040451779,
      "kind": "warmup",
      "spe_dec_ticks": [
        444057,
        447567,
        442732,
        442537,
        443753,
        443263
      ],
      "pass": true
    },
    {
      "ns": 5585714,
      "max_err_over_bound": 0.036827508,
      "kind": "timed",
      "spe_dec_ticks": [
        441143,
        441454,
        441471,
        441472,
        441475,
        441439
      ],
      "pass": true
    },
    {
      "ns": 5585752,
      "max_err_over_bound": 0.031333926,
      "kind": "timed",
      "spe_dec_ticks": [
        441185,
        441494,
        441487,
        441462,
        441499,
        441440
      ],
      "pass": true
    },
    {
      "ns": 5586930,
      "max_err_over_bound": 0.036511525,
      "kind": "timed",
      "spe_dec_ticks": [
        441136,
        441436,
        441492,
        441434,
        441419,
        441434
      ],
      "pass": true
    },
    {
      "ns": 5585476,
      "max_err_over_bound": 0.034512444,
      "kind": "timed",
      "spe_dec_ticks": [
        441130,
        441491,
        441469,
        441465,
        441437,
        441521
      ],
      "pass": true
    },
    {
      "ns": 5590389,
      "max_err_over_bound": 0.032906761,
      "kind": "timed",
      "spe_dec_ticks": [
        441167,
        441517,
        441596,
        441491,
        441510,
        441526
      ],
      "pass": true
    },
    {
      "ns": 5583797,
      "max_err_over_bound": 0.033377586,
      "kind": "perturbed",
      "spe_dec_ticks": [
        441107,
        441287,
        441275,
        441313,
        441275,
        441290
      ],
      "pass": true
    },
    {
      "ns": 5585890,
      "max_err_over_bound": 0.015752908,
      "kind": "structured",
      "spe_dec_ticks": [
        441151,
        441487,
        441546,
        441451,
        441480,
        441531
      ],
      "pass": true
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
