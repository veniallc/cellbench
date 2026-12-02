# CellBench Public Feedback — T08 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `68.5841x`

## Build & Static Check Log (first 4,000 chars)
```
size text=12064 data=816 bss=19728 sum=32608
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "sizes": {
    "n": 2097152,
    "m": 2097152,
    "k": 2097152
  },
  "harness_version": "1.0.0-rc19",
  "status": "pass",
  "schema": "cellbench.result.v1",
  "mode": "public",
  "cv_pct": 0.2744,
  "time_ns_min": 19129448,
  "speedup_vs_B0": 91.563002,
  "gflops": 14.029424,
  "task": "T08",
  "roofline_pct": 9.1337,
  "reason": "",
  "spe_count": 6,
  "baseline_ns": {
    "B0": 1751943321,
    "B1": 1312271429
  },
  "time_ns_max": 19263609,
  "gbytes_per_s": 0.876866,
  "time_ns_median": 19133747,
  "speedup_vs_B1": 68.584132,
  "runs": [
    {
      "kind": "warmup",
      "spe_dec_ticks": [
        1464199,
        1523457,
        1485357,
        1490516,
        1523369,
        1523917
      ],
      "max_err_over_bound": 0.19493131,
      "pass": true,
      "ns": 19365952
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        1463289,
        1532045,
        1484717,
        1490375,
        1532641,
        1533333
      ],
      "max_err_over_bound": 0.25356902,
      "pass": true,
      "ns": 19263609
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        1463026,
        1522372,
        1484460,
        1489907,
        1522551,
        1522244
      ],
      "max_err_over_bound": 0.23862659,
      "pass": true,
      "ns": 19135564
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        1462641,
        1522203,
        1484177,
        1489808,
        1522565,
        1522225
      ],
      "max_err_over_bound": 0.25827174,
      "pass": true,
      "ns": 19130476
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        1462801,
        1522269,
        1484309,
        1489619,
        1522917,
        1522702
      ],
      "max_err_over_bound": 0.22755836,
      "pass": true,
      "ns": 19133747
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        1462840,
        1521990,
        1484231,
        1489705,
        1522373,
        1522060
      ],
      "max_err_over_bound": 0.28196003,
      "pass": true,
      "ns": 19129448
    },
    {
      "kind": "perturbed",
      "spe_dec_ticks": [
        1462991,
        1521898,
        1484399,
        1489786,
        1522521,
        1522179
      ],
      "max_err_over_bound": 0.28196003,
      "pass": true,
      "ns": 19131755
    },
    {
      "kind": "structured",
      "spe_dec_ticks": [
        1462737,
        1521805,
        1484286,
        1489644,
        1522306,
        1522018
      ],
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 19127293
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
