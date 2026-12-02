# CellBench Public Feedback — T04 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `341.3053x`

## Build & Static Check Log (first 4,000 chars)
```
size text=21920 data=816 bss=160912 sum=183648
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "reason": "",
  "cv_pct": 0.0626,
  "task": "T04",
  "roofline_pct": 77.0637,
  "status": "pass",
  "speedup_vs_B1": 329.905408,
  "time_ns_min": 2264712,
  "speedup_vs_B0": 467.289469,
  "gflops": 118.369789,
  "spe_count": 6,
  "gbytes_per_s": 1.387146,
  "mode": "public",
  "time_ns_max": 2268923,
  "baseline_ns": {
    "B0": 1059705038,
    "B1": 748149586
  },
  "schema": "cellbench.result.v1",
  "harness_version": "1.0.0-rc19",
  "time_ns_median": 2267770,
  "sizes": {
    "n": 512,
    "m": 512,
    "k": 512
  },
  "runs": [
    {
      "ns": 2413471,
      "kind": "warmup",
      "max_err_over_bound": 0.42931603,
      "pass": true,
      "spe_dec_ticks": [
        175100,
        173903,
        173849,
        173779,
        173807,
        173845
      ]
    },
    {
      "ns": 2268923,
      "kind": "timed",
      "max_err_over_bound": 0.45573009,
      "pass": true,
      "spe_dec_ticks": [
        173266,
        175210,
        175864,
        176647,
        176673,
        176552
      ]
    },
    {
      "ns": 2267770,
      "kind": "timed",
      "max_err_over_bound": 0.43160709,
      "pass": true,
      "spe_dec_ticks": [
        173169,
        175108,
        176344,
        176617,
        176433,
        176469
      ]
    },
    {
      "ns": 2268032,
      "kind": "timed",
      "max_err_over_bound": 0.44786252,
      "pass": true,
      "spe_dec_ticks": [
        173219,
        175162,
        175750,
        176582,
        176719,
        176361
      ]
    },
    {
      "ns": 2267481,
      "kind": "timed",
      "max_err_over_bound": 0.42534512,
      "pass": true,
      "spe_dec_ticks": [
        173255,
        175126,
        175963,
        176586,
        176546,
        176435
      ]
    },
    {
      "ns": 2264712,
      "kind": "timed",
      "max_err_over_bound": 0.41596334,
      "pass": true,
      "spe_dec_ticks": [
        173273,
        175096,
        176112,
        176546,
        176661,
        176371
      ]
    },
    {
      "ns": 2267995,
      "kind": "perturbed",
      "max_err_over_bound": 0.41596334,
      "pass": true,
      "spe_dec_ticks": [
        173180,
        175097,
        176147,
        176525,
        176462,
        176433
      ]
    },
    {
      "ns": 2266679,
      "kind": "structured",
      "max_err_over_bound": 0.49056946,
      "pass": true,
      "spe_dec_ticks": [
        173234,
        175172,
        175987,
        176604,
        176585,
        176263
      ]
    }
  ]
}
```
### Public size-index 1
```json
{
  "reason": "",
  "cv_pct": 0.0059,
  "task": "T04",
  "roofline_pct": 80.5781,
  "status": "pass",
  "speedup_vs_B1": 353.09902,
  "time_ns_min": 17350226,
  "speedup_vs_B0": 486.373992,
  "gflops": 123.767932,
  "spe_count": 6,
  "gbytes_per_s": 0.725203,
  "mode": "public",
  "time_ns_max": 17352756,
  "baseline_ns": {
    "B0": 8439021141,
    "B1": 6126581905
  },
  "schema": "cellbench.result.v1",
  "harness_version": "1.0.0-rc19",
  "time_ns_median": 17350889,
  "sizes": {
    "n": 1024,
    "m": 1024,
    "k": 1024
  },
  "runs": [
    {
      "ns": 17490426,
      "kind": "warmup",
      "max_err_over_bound": 0.37827069,
      "pass": true,
      "spe_dec_ticks": [
        1378218,
        1377261,
        1377239,
        1377348,
        1377249,
        1377446
      ]
    },
    {
      "ns": 17350889,
      "kind": "timed",
      "max_err_over_bound": 0.36961046,
      "pass": true,
      "spe_dec_ticks": [
        1377446,
        1379127,
        1379947,
        1380277,
        1380102,
        1380239
      ]
    },
    {
      "ns": 17350326,
      "kind": "timed",
      "max_err_over_bound": 0.37530909,
      "pass": true,
      "spe_dec_ticks": [
        1377136,
        1379103,
        1379800,
        1380129,
        1380078,
        1380188
      ]
    },
    {
      "ns": 17352193,
      "kind": "timed",
      "max_err_over_bound": 0.37657214,
      "pass": true,
      "spe_dec_ticks": [
        1377243,
        1379104,
        1379781,
        1380252,
        1380173,
        1380237
      ]
    },
    {
      "ns": 17350226,
      "kind": "timed",
      "max_err_over_bound": 0.3813683,
      "pass": true,
      "spe_dec_ticks": [
        1376973,
        1379025,
        1379832,
        1380230,
        1380084,
        1380170
      ]
    },
    {
      "ns": 17352756,
      "kind": "timed",
      "max_err_over_bound": 0.39115528,
      "pass": true,
      "spe_dec_ticks": [
        1377248,
        1379069,
        1379829,
        1380272,
        1380098,
        1380272
      ]
    },
    {
      "ns": 17351315,
      "kind": "perturbed",
      "max_err_over_bound": 0.39115528,
      "pass": true,
      "spe_dec_ticks": [
        1377398,
        1378941,
        1380068,
        1380171,
        1380111,
        1380224
      ]
    },
    {
      "ns": 17350752,
      "kind": "structured",
      "max_err_over_bound": 0.48234876,
      "pass": true,
      "spe_dec_ticks": [
        1377337,
        1379078,
        1379812,
        1380249,
        1380104,
        1380233
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
