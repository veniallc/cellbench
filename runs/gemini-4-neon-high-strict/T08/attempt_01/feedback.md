# CellBench Public Feedback — T08 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `710.1874x`

## Build & Static Check Log (first 4,000 chars)
```
size text=25960 data=816 bss=66448 sum=93224
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "spe_count": 6,
  "status": "pass",
  "gflops": 145.274419,
  "harness_version": "1.0.0-rc19",
  "schema": "cellbench.result.v1",
  "time_ns_max": 1849035,
  "cv_pct": 0.0377,
  "baseline_ns": {
    "B0": 1751943321,
    "B1": 1312271429
  },
  "time_ns_median": 1847782,
  "reason": "",
  "speedup_vs_B0": 948.133124,
  "roofline_pct": 94.5797,
  "sizes": {
    "n": 2097152,
    "m": 2097152,
    "k": 2097152
  },
  "speedup_vs_B1": 710.187365,
  "task": "T08",
  "time_ns_min": 1847206,
  "mode": "public",
  "gbytes_per_s": 9.079926,
  "runs": [
    {
      "max_err_over_bound": 0.59371705,
      "ns": 2036266,
      "pass": true,
      "kind": "warmup",
      "spe_dec_ticks": [
        144778,
        143792,
        143773,
        143797,
        143738,
        143821
      ]
    },
    {
      "max_err_over_bound": 0.56157748,
      "ns": 1847243,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        142942,
        142948,
        142964,
        142931,
        142927,
        142980
      ]
    },
    {
      "max_err_over_bound": 0.52554536,
      "ns": 1849035,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        142941,
        142943,
        142972,
        142925,
        142930,
        143021
      ]
    },
    {
      "max_err_over_bound": 0.52110107,
      "ns": 1847206,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        142942,
        142939,
        142964,
        142933,
        142926,
        143029
      ]
    },
    {
      "max_err_over_bound": 0.61385731,
      "ns": 1848359,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        142943,
        142941,
        142964,
        142932,
        142927,
        143006
      ]
    },
    {
      "max_err_over_bound": 0.50787382,
      "ns": 1847782,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        142943,
        142939,
        142970,
        142930,
        142932,
        143008
      ]
    },
    {
      "max_err_over_bound": 0.50787382,
      "ns": 1848583,
      "pass": true,
      "kind": "perturbed",
      "spe_dec_ticks": [
        142949,
        142942,
        142967,
        142931,
        142924,
        143008
      ]
    },
    {
      "max_err_over_bound": 0,
      "ns": 1847482,
      "pass": true,
      "kind": "structured",
      "spe_dec_ticks": [
        142953,
        142941,
        142971,
        142932,
        142924,
        143034
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
