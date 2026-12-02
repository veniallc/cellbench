# CellBench Public Feedback — T12 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `14.6018x`

## Build & Static Check Log (first 4,000 chars)
```
size text=10200 data=816 bss=135696 sum=146712
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "task": "T12",
  "spe_count": 6,
  "baseline_ns": {
    "B0": 539852794,
    "B1": 48096679
  },
  "reason": "",
  "time_ns_min": 3276842,
  "speedup_vs_B0": 163.894862,
  "schema": "cellbench.result.v1",
  "gbytes_per_s": 10.186849,
  "mode": "public",
  "time_ns_median": 3293897,
  "harness_version": "1.0.0-rc19",
  "speedup_vs_B1": 14.601756,
  "time_ns_max": 3307757,
  "sizes": {
    "n": 2048,
    "m": 2048,
    "k": 2048
  },
  "status": "pass",
  "cv_pct": 0.3281,
  "gflops": 1.273356,
  "roofline_pct": 39.7924,
  "runs": [
    {
      "kind": "warmup",
      "max_err_over_bound": 0,
      "ns": 156129875,
      "pass": true,
      "spe_dec_ticks": [
        8548482,
        12200044,
        8190181,
        12425835,
        8043986,
        12038467
      ]
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0,
      "ns": 3307757,
      "pass": true,
      "spe_dec_ticks": [
        257521,
        259345,
        257490,
        258465,
        253205,
        253146
      ]
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0,
      "ns": 3302067,
      "pass": true,
      "spe_dec_ticks": [
        257403,
        258962,
        256898,
        258495,
        253223,
        251932
      ]
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0,
      "ns": 3276842,
      "pass": true,
      "spe_dec_ticks": [
        256731,
        256392,
        255822,
        255683,
        249973,
        250063
      ]
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0,
      "ns": 3288020,
      "pass": true,
      "spe_dec_ticks": [
        257168,
        257781,
        255719,
        256971,
        251634,
        250947
      ]
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0,
      "ns": 3293897,
      "pass": true,
      "spe_dec_ticks": [
        257362,
        258088,
        256610,
        257447,
        252716,
        252598
      ]
    },
    {
      "kind": "perturbed",
      "max_err_over_bound": 0,
      "ns": 3301479,
      "pass": true,
      "spe_dec_ticks": [
        257476,
        258838,
        257261,
        258591,
        252582,
        253161
      ]
    },
    {
      "kind": "structured",
      "max_err_over_bound": 0,
      "ns": 3288421,
      "pass": true,
      "spe_dec_ticks": [
        256214,
        257933,
        257241,
        256811,
        251555,
        251744
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
