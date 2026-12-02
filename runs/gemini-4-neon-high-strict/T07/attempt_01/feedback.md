# CellBench Public Feedback — T07 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `32.2288x`

## Build & Static Check Log (first 4,000 chars)
```
size text=17328 data=816 bss=165648 sum=183792
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "time_ns_min": 1777093,
  "schema": "cellbench.result.v1",
  "baseline_ns": {
    "B0": 218715401,
    "B1": 57607644
  },
  "speedup_vs_B0": 122.361278,
  "status": "pass",
  "time_ns_max": 1799523,
  "task": "T07",
  "sizes": {
    "n": 2048,
    "m": 2048,
    "k": 2048
  },
  "spe_count": 6,
  "harness_version": "1.0.0-rc19",
  "roofline_pct": 73.2573,
  "reason": "",
  "speedup_vs_B1": 32.228846,
  "cv_pct": 0.4306,
  "gbytes_per_s": 18.753869,
  "gflops": 42.154933,
  "mode": "public",
  "time_ns_median": 1787456,
  "runs": [
    {
      "max_err_over_bound": 0.59688072,
      "pass": true,
      "ns": 30502519,
      "spe_dec_ticks": [
        2077346,
        2073986,
        647648,
        1491417,
        2421474,
        689884
      ],
      "kind": "warmup"
    },
    {
      "max_err_over_bound": 0.51467021,
      "pass": true,
      "ns": 1799523,
      "spe_dec_ticks": [
        138419,
        138623,
        139109,
        138983,
        139470,
        138882
      ],
      "kind": "timed"
    },
    {
      "max_err_over_bound": 0.62944421,
      "pass": true,
      "ns": 1791604,
      "spe_dec_ticks": [
        137287,
        138399,
        138384,
        138412,
        138570,
        138162
      ],
      "kind": "timed"
    },
    {
      "max_err_over_bound": 0.57756601,
      "pass": true,
      "ns": 1777093,
      "spe_dec_ticks": [
        136326,
        137083,
        137429,
        137533,
        137590,
        137339
      ],
      "kind": "timed"
    },
    {
      "max_err_over_bound": 0.65302709,
      "pass": true,
      "ns": 1787456,
      "spe_dec_ticks": [
        137288,
        137295,
        138102,
        137929,
        137930,
        137632
      ],
      "kind": "timed"
    },
    {
      "max_err_over_bound": 0.59472197,
      "pass": true,
      "ns": 1782343,
      "spe_dec_ticks": [
        137081,
        137418,
        137739,
        137747,
        137352,
        137064
      ],
      "kind": "timed"
    },
    {
      "max_err_over_bound": 0.59472197,
      "pass": true,
      "ns": 1794812,
      "spe_dec_ticks": [
        137902,
        138081,
        138686,
        138659,
        138822,
        138514
      ],
      "kind": "perturbed"
    },
    {
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 1783923,
      "spe_dec_ticks": [
        136892,
        137167,
        137309,
        138056,
        137653,
        137305
      ],
      "kind": "structured"
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
