# CellBench Public Feedback — T15 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `229.0987x`

## Build & Static Check Log (first 4,000 chars)
```
size text=23232 data=816 bss=82704 sum=106752
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "reason": "",
  "time_ns_median": 5235802,
  "harness_version": "1.0.0-rc19",
  "spe_count": 6,
  "mode": "public",
  "roofline_pct": 0.0,
  "gbytes_per_s": 0.0,
  "status": "pass",
  "gflops": 0.0,
  "time_ns_max": 5340063,
  "time_ns_min": 5181980,
  "speedup_vs_B0": 341.960574,
  "cv_pct": 1.0786,
  "sizes": {
    "n": 1048576,
    "m": 1048576,
    "k": 1048576
  },
  "task": "T15",
  "baseline_ns": {
    "B0": 1790437857,
    "B1": 1199515451
  },
  "speedup_vs_B1": 229.098704,
  "schema": "cellbench.result.v1",
  "runs": [
    {
      "kind": "warmup",
      "ns": 104789098,
      "spe_dec_ticks": [
        5013743,
        8339220,
        7003147,
        7030837,
        8113744,
        8099478
      ],
      "max_err_over_bound": 0.2554059,
      "pass": true
    },
    {
      "kind": "timed",
      "ns": 5181980,
      "spe_dec_ticks": [
        408604,
        408551,
        408427,
        407861,
        408424,
        408468
      ],
      "max_err_over_bound": 0.25942922,
      "pass": true
    },
    {
      "kind": "timed",
      "ns": 5294048,
      "spe_dec_ticks": [
        417769,
        417689,
        417926,
        418008,
        417540,
        417744
      ],
      "max_err_over_bound": 0.25853515,
      "pass": true
    },
    {
      "kind": "timed",
      "ns": 5235802,
      "spe_dec_ticks": [
        412676,
        413095,
        412942,
        412733,
        413021,
        412815
      ],
      "max_err_over_bound": 0.24721026,
      "pass": true
    },
    {
      "kind": "timed",
      "ns": 5340063,
      "spe_dec_ticks": [
        418906,
        418619,
        418323,
        418383,
        418902,
        418464
      ],
      "max_err_over_bound": 0.25972724,
      "pass": true
    },
    {
      "kind": "timed",
      "ns": 5214912,
      "spe_dec_ticks": [
        411344,
        411416,
        411213,
        411216,
        411102,
        411426
      ],
      "max_err_over_bound": 0.23722649,
      "pass": true
    },
    {
      "kind": "perturbed",
      "ns": 5213358,
      "spe_dec_ticks": [
        411336,
        411402,
        411201,
        411200,
        411096,
        411426
      ],
      "max_err_over_bound": 0.23722649,
      "pass": true
    },
    {
      "kind": "structured",
      "ns": 4846754,
      "spe_dec_ticks": [
        382034,
        382070,
        381986,
        381992,
        381984,
        381965
      ],
      "max_err_over_bound": 0.0010880027,
      "pass": true
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
