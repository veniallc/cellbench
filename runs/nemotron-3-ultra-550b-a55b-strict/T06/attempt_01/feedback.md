# CellBench Public Feedback — T06 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `3.3755x`

## Build & Static Check Log (first 4,000 chars)
```
size text=11904 data=816 bss=115216 sum=127936
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "mode": "public",
  "status": "pass",
  "cv_pct": 0.0032,
  "sizes": {
    "n": 1024,
    "m": 1024,
    "k": 1024
  },
  "time_ns_max": 25637230,
  "baseline_ns": {
    "B0": 114185063,
    "B1": 84725338
  },
  "gflops": 2.045117,
  "time_ns_min": 25635062,
  "schema": "cellbench.result.v1",
  "spe_count": 6,
  "speedup_vs_B0": 4.454075,
  "time_ns_median": 25636091,
  "speedup_vs_B1": 3.304924,
  "task": "T06",
  "harness_version": "1.0.0-rc19",
  "gbytes_per_s": 0.654437,
  "roofline_pct": 2.5564,
  "reason": "",
  "runs": [
    {
      "pass": true,
      "kind": "warmup",
      "ns": 29191654,
      "max_err_over_bound": 0.16062131,
      "spe_dec_ticks": [
        2300879,
        2070909,
        2082084,
        2078010,
        2057606,
        2317895
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 25636091,
      "max_err_over_bound": 0.16223868,
      "spe_dec_ticks": [
        2040986,
        2041161,
        2041250,
        2040953,
        2029332,
        2029192
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 25636203,
      "max_err_over_bound": 0.16243673,
      "spe_dec_ticks": [
        2041020,
        2041071,
        2041167,
        2040955,
        2029350,
        2029159
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 25635075,
      "max_err_over_bound": 0.16379913,
      "spe_dec_ticks": [
        2040970,
        2041138,
        2041207,
        2040949,
        2029356,
        2029168
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 25635062,
      "max_err_over_bound": 0.16403272,
      "spe_dec_ticks": [
        2041007,
        2041162,
        2041210,
        2041013,
        2029317,
        2029146
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 25637230,
      "max_err_over_bound": 0.16313454,
      "spe_dec_ticks": [
        2041036,
        2041153,
        2041266,
        2040978,
        2029329,
        2029147
      ]
    },
    {
      "pass": true,
      "kind": "perturbed",
      "ns": 25635477,
      "max_err_over_bound": 0.16313454,
      "spe_dec_ticks": [
        2041014,
        2041074,
        2041202,
        2040955,
        2029306,
        2029213
      ]
    },
    {
      "pass": true,
      "kind": "structured",
      "ns": 25637933,
      "max_err_over_bound": 0.14831991,
      "spe_dec_ticks": [
        2041098,
        2041122,
        2041214,
        2041002,
        2029340,
        2029127
      ]
    }
  ]
}
```
### Public size-index 1
```json
{
  "mode": "public",
  "status": "pass",
  "cv_pct": 0.0941,
  "sizes": {
    "n": 4096,
    "m": 256,
    "k": 4096
  },
  "time_ns_max": 30298647,
  "baseline_ns": {
    "B0": 132607593,
    "B1": 104212544
  },
  "gflops": 2.081347,
  "time_ns_min": 30226128,
  "schema": "cellbench.result.v1",
  "spe_count": 6,
  "speedup_vs_B0": 4.386941,
  "time_ns_median": 30227807,
  "speedup_vs_B1": 3.447572,
  "task": "T06",
  "harness_version": "1.0.0-rc19",
  "gbytes_per_s": 0.555026,
  "roofline_pct": 2.1681,
  "reason": "",
  "runs": [
    {
      "pass": true,
      "kind": "warmup",
      "ns": 30357544,
      "max_err_over_bound": 0.15778091,
      "spe_dec_ticks": [
        2407494,
        2405918,
        2406512,
        2409412,
        2350496,
        2351608
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 30227519,
      "max_err_over_bound": 0.1581638,
      "spe_dec_ticks": [
        2407579,
        2406943,
        2407488,
        2407076,
        2352683,
        2352228
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 30226128,
      "max_err_over_bound": 0.15708118,
      "spe_dec_ticks": [
        2407475,
        2406873,
        2407603,
        2407164,
        2352577,
        2352149
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 30227807,
      "max_err_over_bound": 0.15921313,
      "spe_dec_ticks": [
        2407260,
        2406680,
        2407719,
        2407283,
        2352658,
        2352240
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 30298647,
      "max_err_over_bound": 0.15924355,
      "spe_dec_ticks": [
        2411457,
        2410858,
        2410323,
        2413550,
        2358112,
        2357602
      ]
    },
    {
      "pass": true,
      "kind": "timed",
      "ns": 30228584,
      "max_err_over_bound": 0.15796547,
      "spe_dec_ticks": [
        2407634,
        2407007,
        2407465,
        2407027,
        2352616,
        2352241
      ]
    },
    {
      "pass": true,
      "kind": "perturbed",
      "ns": 30228107,
      "max_err_over_bound": 0.15796547,
      "spe_dec_ticks": [
        2407572,
        2406963,
        2407525,
        2407116,
        2352500,
        2352071
      ]
    },
    {
      "pass": true,
      "kind": "structured",
      "ns": 30230652,
      "max_err_over_bound": 0.14110585,
      "spe_dec_ticks": [
        2407818,
        2407259,
        2407442,
        2407066,
        2352615,
        2352219
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
