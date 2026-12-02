# CellBench Public Feedback — T12 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `10.1685x`

## Build & Static Check Log (first 4,000 chars)
```
size text=18216 data=816 bss=134672 sum=153704
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "spe_count": 6,
  "baseline_ns": {
    "B0": 539852794,
    "B1": 48096679
  },
  "cv_pct": 0.5039,
  "speedup_vs_B0": 114.1347,
  "task": "T12",
  "status": "pass",
  "sizes": {
    "n": 2048,
    "m": 2048,
    "k": 2048
  },
  "roofline_pct": 27.711,
  "time_ns_median": 4729962,
  "gflops": 0.886752,
  "time_ns_max": 4741805,
  "mode": "public",
  "time_ns_min": 4689624,
  "schema": "cellbench.result.v1",
  "harness_version": "1.0.0-rc19",
  "reason": "",
  "speedup_vs_B1": 10.168513,
  "gbytes_per_s": 7.094017,
  "runs": [
    {
      "spe_dec_ticks": [
        5727732,
        5713349,
        6526709,
        4269361,
        4527574,
        3824292
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 81982531,
      "kind": "warmup"
    },
    {
      "spe_dec_ticks": [
        323877,
        350872,
        369579,
        341622,
        338935,
        342120
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 4689624,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        317962,
        346870,
        373786,
        344466,
        345578,
        338147
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 4741203,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        318136,
        346226,
        373997,
        344610,
        345137,
        348616
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 4741805,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        317110,
        351732,
        372892,
        338183,
        349122,
        339514
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 4729962,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        320113,
        344641,
        366173,
        335037,
        347553,
        338028
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 4690162,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        335676,
        356746,
        383676,
        341693,
        353241,
        345229
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 4864060,
      "kind": "perturbed"
    },
    {
      "spe_dec_ticks": [
        329565,
        338551,
        363864,
        337010,
        338507,
        332274
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 4614072,
      "kind": "structured"
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
