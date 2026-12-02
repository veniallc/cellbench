# CellBench Public Feedback — T13 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `230.8542x`

## Build & Static Check Log (first 4,000 chars)
```
size text=17152 data=816 bss=152080 sum=170048
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "speedup_vs_B1": 230.854207,
  "schema": "cellbench.result.v1",
  "cv_pct": 0.0272,
  "speedup_vs_B0": 248.441684,
  "roofline_pct": 37.7262,
  "gbytes_per_s": 0.022636,
  "task": "T13",
  "harness_version": "1.0.0-rc19",
  "sizes": {
    "n": 4096,
    "m": 4096,
    "k": 4096
  },
  "reason": "",
  "time_ns_max": 5793809,
  "mode": "public",
  "time_ns_median": 5790501,
  "gflops": 57.947373,
  "baseline_ns": {
    "B0": 1438601817,
    "B1": 1336761516
  },
  "time_ns_min": 5789662,
  "status": "pass",
  "spe_count": 6,
  "runs": [
    {
      "pass": true,
      "spe_dec_ticks": [
        459486,
        458870,
        458792,
        458757,
        458099,
        457951
      ],
      "max_err_over_bound": 0.17511362,
      "ns": 5955075,
      "kind": "warmup"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        457638,
        457776,
        457894,
        457955,
        457345,
        457175
      ],
      "max_err_over_bound": 0.17516125,
      "ns": 5790112,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        457632,
        457856,
        457971,
        457872,
        457340,
        457158
      ],
      "max_err_over_bound": 0.20366715,
      "ns": 5792494,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        457648,
        457843,
        458052,
        457957,
        457498,
        457286
      ],
      "max_err_over_bound": 0.20093972,
      "ns": 5793809,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        457638,
        457760,
        457910,
        457859,
        457180,
        457091
      ],
      "max_err_over_bound": 0.16446288,
      "ns": 5789662,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        457639,
        457829,
        457976,
        457846,
        457317,
        457168
      ],
      "max_err_over_bound": 0.18187235,
      "ns": 5790501,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        457704,
        457833,
        457868,
        458063,
        457355,
        457223
      ],
      "max_err_over_bound": 0.18209585,
      "ns": 5786742,
      "kind": "perturbed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        457674,
        457825,
        457923,
        457912,
        457488,
        457314
      ],
      "max_err_over_bound": 0.064781277,
      "ns": 5788133,
      "kind": "structured"
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
