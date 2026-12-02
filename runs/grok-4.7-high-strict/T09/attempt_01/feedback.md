# CellBench Public Feedback — T09 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `5.7354x`

## Build & Static Check Log (first 4,000 chars)
```
size text=20432 data=816 bss=83216 sum=104464
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "sizes": {
    "n": 4194304,
    "m": 4194304,
    "k": 4194304
  },
  "status": "pass",
  "time_ns_median": 4485877,
  "time_ns_min": 4481228,
  "schema": "cellbench.result.v1",
  "speedup_vs_B1": 5.735399,
  "task": "T09",
  "time_ns_max": 4493108,
  "baseline_ns": {
    "B0": 29427067,
    "B1": 25728295
  },
  "roofline_pct": 29.2188,
  "mode": "public",
  "spe_count": 6,
  "gflops": 0.935002,
  "harness_version": "1.0.0-rc19",
  "speedup_vs_B0": 6.559936,
  "gbytes_per_s": 7.480016,
  "reason": "",
  "cv_pct": 0.0951,
  "runs": [
    {
      "pass": true,
      "spe_dec_ticks": [
        3607741,
        5143972,
        5047305,
        5210880,
        5190394,
        5449036
      ],
      "max_err_over_bound": 0,
      "kind": "warmup",
      "ns": 68679035
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        174900,
        345245,
        346481,
        347207,
        353636,
        350642
      ],
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 4485877
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        174633,
        345010,
        347358,
        347089,
        353430,
        350148
      ],
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 4481228
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        174867,
        345489,
        346840,
        346918,
        353731,
        351488
      ],
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 4484599
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        175431,
        346224,
        348321,
        348007,
        354180,
        351214
      ],
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 4493108
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        174582,
        347205,
        347988,
        347606,
        354136,
        351185
      ],
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 4490677
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        174253,
        344688,
        346018,
        347198,
        353469,
        351168
      ],
      "max_err_over_bound": 0,
      "kind": "perturbed",
      "ns": 4483559
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        175243,
        345952,
        347029,
        347000,
        353343,
        350509
      ],
      "max_err_over_bound": 0,
      "kind": "structured",
      "ns": 4481491
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
