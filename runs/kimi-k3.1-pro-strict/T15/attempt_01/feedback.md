# CellBench Public Feedback — T15 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `284.5555x`

## Build & Static Check Log (first 4,000 chars)
```
size text=19856 data=816 bss=98832 sum=119504
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "cv_pct": 0.0414,
  "status": "pass",
  "time_ns_max": 4219599,
  "time_ns_median": 4215401,
  "baseline_ns": {
    "B0": 1790437857,
    "B1": 1199515451
  },
  "roofline_pct": 0.0,
  "speedup_vs_B1": 284.555479,
  "task": "T15",
  "reason": "",
  "spe_count": 6,
  "mode": "public",
  "gflops": 0.0,
  "sizes": {
    "n": 1048576,
    "m": 1048576,
    "k": 1048576
  },
  "time_ns_min": 4214674,
  "speedup_vs_B0": 424.737257,
  "schema": "cellbench.result.v1",
  "harness_version": "1.0.0-rc19",
  "gbytes_per_s": 0.0,
  "runs": [
    {
      "kind": "warmup",
      "max_err_over_bound": 0.291558,
      "spe_dec_ticks": [
        333542,
        356510,
        337382,
        340757,
        336010,
        370708
      ],
      "pass": true,
      "ns": 4879160
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0.18741086,
      "spe_dec_ticks": [
        327255,
        331310,
        332021,
        332093,
        332092,
        332133
      ],
      "pass": true,
      "ns": 4219599
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0.23021424,
      "spe_dec_ticks": [
        327321,
        331255,
        331992,
        332078,
        332091,
        332138
      ],
      "pass": true,
      "ns": 4215401
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0.19889407,
      "spe_dec_ticks": [
        327255,
        331308,
        332014,
        332104,
        332105,
        332143
      ],
      "pass": true,
      "ns": 4214674
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0.27835369,
      "spe_dec_ticks": [
        327290,
        331288,
        331992,
        332018,
        332016,
        332058
      ],
      "pass": true,
      "ns": 4215338
    },
    {
      "kind": "timed",
      "max_err_over_bound": 0.45577075,
      "spe_dec_ticks": [
        327311,
        331320,
        331936,
        332073,
        332071,
        332152
      ],
      "pass": true,
      "ns": 4216203
    },
    {
      "kind": "perturbed",
      "max_err_over_bound": 0.45577075,
      "spe_dec_ticks": [
        327191,
        331304,
        331999,
        332096,
        332110,
        332162
      ],
      "pass": true,
      "ns": 4213859
    },
    {
      "kind": "structured",
      "max_err_over_bound": 0.090860449,
      "spe_dec_ticks": [
        327251,
        331268,
        331989,
        332069,
        332073,
        332140
      ],
      "pass": true,
      "ns": 4215050
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
