# CellBench Public Feedback — T11 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `26.2666x`

## Build & Static Check Log (first 4,000 chars)
```
size text=16936 data=816 bss=168464 sum=186216
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "gbytes_per_s": 5.177693,
  "time_ns_median": 3240288,
  "speedup_vs_B1": 26.266636,
  "task": "T11",
  "spe_count": 6,
  "status": "pass",
  "baseline_ns": {
    "B0": 104741867,
    "B1": 85111466
  },
  "reason": "",
  "time_ns_min": 3234536,
  "harness_version": "1.0.0-rc19",
  "mode": "public",
  "gflops": 5.177693,
  "sizes": {
    "n": 16777216,
    "m": 16777216,
    "k": 16777216
  },
  "schema": "cellbench.result.v1",
  "roofline_pct": 20.2254,
  "cv_pct": 0.2724,
  "time_ns_max": 3259523,
  "speedup_vs_B0": 32.324863,
  "runs": [
    {
      "kind": "warmup",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 7878145,
      "spe_dec_ticks": [
        598433,
        619019,
        543413,
        287737,
        354651,
        261999
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 3259523,
      "spe_dec_ticks": [
        253634,
        253981,
        253753,
        253836,
        253841,
        253647
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 3234536,
      "spe_dec_ticks": [
        253474,
        253213,
        253639,
        253825,
        253858,
        254041
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 3244837,
      "spe_dec_ticks": [
        253576,
        254178,
        253540,
        253857,
        253879,
        254116
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 3237067,
      "spe_dec_ticks": [
        253507,
        253783,
        253723,
        253372,
        253400,
        253950
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 3240288,
      "spe_dec_ticks": [
        253735,
        253302,
        253842,
        254034,
        254333,
        253864
      ]
    },
    {
      "kind": "perturbed",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 3240627,
      "spe_dec_ticks": [
        253745,
        253289,
        253845,
        254038,
        254345,
        253859
      ]
    },
    {
      "kind": "structured",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 843121,
      "spe_dec_ticks": [
        61860,
        62663,
        62622,
        62630,
        62546,
        62362
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
