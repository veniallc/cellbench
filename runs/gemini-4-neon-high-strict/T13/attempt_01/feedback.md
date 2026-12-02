# CellBench Public Feedback — T13 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `352.5711x`

## Build & Static Check Log (first 4,000 chars)
```
size text=20560 data=816 bss=136208 sum=157584
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "reason": "",
  "status": "pass",
  "mode": "public",
  "cv_pct": 0.0278,
  "speedup_vs_B0": 379.431549,
  "gflops": 88.499889,
  "harness_version": "1.0.0-rc19",
  "task": "T13",
  "sizes": {
    "n": 4096,
    "m": 4096,
    "k": 4096
  },
  "speedup_vs_B1": 352.571147,
  "roofline_pct": 57.6171,
  "time_ns_min": 3790050,
  "gbytes_per_s": 0.03457,
  "time_ns_max": 3793095,
  "time_ns_median": 3791466,
  "schema": "cellbench.result.v1",
  "baseline_ns": {
    "B0": 1438601817,
    "B1": 1336761516
  },
  "spe_count": 6,
  "runs": [
    {
      "max_err_over_bound": 0.10242882,
      "spe_dec_ticks": [
        300046,
        299138,
        299192,
        299100,
        297374,
        297276
      ],
      "pass": true,
      "kind": "warmup",
      "ns": 3935401
    },
    {
      "max_err_over_bound": 0.094318206,
      "spe_dec_ticks": [
        298251,
        298255,
        298230,
        298284,
        296501,
        296499
      ],
      "pass": true,
      "kind": "timed",
      "ns": 3792481
    },
    {
      "max_err_over_bound": 0.096614133,
      "spe_dec_ticks": [
        298236,
        298267,
        298249,
        298258,
        296545,
        296503
      ],
      "pass": true,
      "kind": "timed",
      "ns": 3791466
    },
    {
      "max_err_over_bound": 0.097173597,
      "spe_dec_ticks": [
        298257,
        298270,
        298250,
        298271,
        296530,
        296523
      ],
      "pass": true,
      "kind": "timed",
      "ns": 3793095
    },
    {
      "max_err_over_bound": 0.091658265,
      "spe_dec_ticks": [
        298260,
        298257,
        298254,
        298249,
        296513,
        296512
      ],
      "pass": true,
      "kind": "timed",
      "ns": 3790050
    },
    {
      "max_err_over_bound": 0.094688139,
      "spe_dec_ticks": [
        298242,
        298247,
        298240,
        298256,
        296524,
        296509
      ],
      "pass": true,
      "kind": "timed",
      "ns": 3791228
    },
    {
      "max_err_over_bound": 0.09436284,
      "spe_dec_ticks": [
        298244,
        298251,
        298244,
        298300,
        296527,
        296498
      ],
      "pass": true,
      "kind": "perturbed",
      "ns": 3791316
    },
    {
      "max_err_over_bound": 0.026161182,
      "spe_dec_ticks": [
        298248,
        298259,
        298247,
        298276,
        296525,
        296507
      ],
      "pass": true,
      "kind": "structured",
      "ns": 3826541
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
