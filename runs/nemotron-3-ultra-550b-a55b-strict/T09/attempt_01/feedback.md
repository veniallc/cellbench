# CellBench Public Feedback — T09 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `2.3942x`

## Build & Static Check Log (first 4,000 chars)
```
size text=14720 data=816 bss=33296 sum=48832
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "spe_count": 6,
  "cv_pct": 0.5767,
  "sizes": {
    "n": 4194304,
    "m": 4194304,
    "k": 4194304
  },
  "baseline_ns": {
    "B0": 29427067,
    "B1": 25728295
  },
  "roofline_pct": 12.1974,
  "task": "T09",
  "mode": "public",
  "reason": "",
  "time_ns_max": 10809611,
  "gbytes_per_s": 3.12254,
  "speedup_vs_B1": 2.394248,
  "schema": "cellbench.result.v1",
  "time_ns_min": 10627782,
  "gflops": 0.390318,
  "status": "pass",
  "time_ns_median": 10745877,
  "speedup_vs_B0": 2.738452,
  "harness_version": "1.0.0-rc19",
  "runs": [
    {
      "max_err_over_bound": 0,
      "kind": "warmup",
      "spe_dec_ticks": [
        12257153,
        15044519,
        15051855,
        13429690,
        11502559,
        14240227
      ],
      "ns": 189028358,
      "pass": true
    },
    {
      "max_err_over_bound": 0,
      "kind": "timed",
      "spe_dec_ticks": [
        715488,
        852939,
        852493,
        750533,
        757672,
        847510
      ],
      "ns": 10745877,
      "pass": true
    },
    {
      "max_err_over_bound": 0,
      "kind": "timed",
      "spe_dec_ticks": [
        711387,
        840788,
        843703,
        746965,
        753303,
        839001
      ],
      "ns": 10627782,
      "pass": true
    },
    {
      "max_err_over_bound": 0,
      "kind": "timed",
      "spe_dec_ticks": [
        716579,
        858013,
        850733,
        750246,
        758078,
        849379
      ],
      "ns": 10809611,
      "pass": true
    },
    {
      "max_err_over_bound": 0,
      "kind": "timed",
      "spe_dec_ticks": [
        718481,
        855703,
        844753,
        755361,
        761104,
        847002
      ],
      "ns": 10779398,
      "pass": true
    },
    {
      "max_err_over_bound": 0,
      "kind": "timed",
      "spe_dec_ticks": [
        717247,
        851294,
        843937,
        753323,
        760545,
        839069
      ],
      "ns": 10727005,
      "pass": true
    },
    {
      "max_err_over_bound": 0,
      "kind": "perturbed",
      "spe_dec_ticks": [
        715204,
        859824,
        852282,
        750049,
        757876,
        854584
      ],
      "ns": 10834310,
      "pass": true
    },
    {
      "max_err_over_bound": 0,
      "kind": "structured",
      "spe_dec_ticks": [
        712539,
        854119,
        842961,
        747894,
        754760,
        848873
      ],
      "ns": 10761378,
      "pass": true
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
