# CellBench Public Feedback — T10 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `2.1266x`

## Build & Static Check Log (first 4,000 chars)
```
kernel.c:104:13: warning: 'radix_block' defined but not used [-Wunused-function]
  104 | static void radix_block(uint32_t count) {
      |             ^~~~~~~~~~~
size text=26728 data=816 bss=124688 sum=152232
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "gflops": 0.252994,
  "mode": "public",
  "time_ns_median": 82893458,
  "time_ns_min": 82861379,
  "task": "T10",
  "gbytes_per_s": 0.0,
  "sizes": {
    "n": 1048576,
    "m": 1048576,
    "k": 1048576
  },
  "time_ns_max": 82935163,
  "spe_count": 6,
  "harness_version": "1.0.0-rc19",
  "roofline_pct": 0.0,
  "schema": "cellbench.result.v1",
  "reason": "",
  "baseline_ns": {
    "B0": 471801416,
    "B1": 176284863
  },
  "cv_pct": 0.0318,
  "speedup_vs_B0": 5.69166,
  "speedup_vs_B1": 2.126644,
  "status": "pass",
  "runs": [
    {
      "spe_dec_ticks": [
        6595753,
        6617793,
        6612735,
        6610252,
        6609991,
        6607304
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "kind": "warmup",
      "ns": 83042331
    },
    {
      "spe_dec_ticks": [
        6583002,
        6610425,
        6609939,
        6608021,
        6609066,
        6608670
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 82897807
    },
    {
      "spe_dec_ticks": [
        6582573,
        6605941,
        6608240,
        6606956,
        6605386,
        6606022
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 82866566
    },
    {
      "spe_dec_ticks": [
        6582148,
        6608149,
        6608500,
        6606000,
        6605686,
        6606364
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 82893458
    },
    {
      "spe_dec_ticks": [
        6585113,
        6612224,
        6611637,
        6610154,
        6610854,
        6607954
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 82935163
    },
    {
      "spe_dec_ticks": [
        6582470,
        6607674,
        6607117,
        6605977,
        6607096,
        6605876
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "kind": "timed",
      "ns": 82861379
    },
    {
      "spe_dec_ticks": [
        6582927,
        6606745,
        6607116,
        6605749,
        6606219,
        6604910
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "kind": "perturbed",
      "ns": 82851892
    },
    {
      "spe_dec_ticks": [
        4807103,
        4832837,
        4832347,
        4832094,
        4830152,
        4831866
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "kind": "structured",
      "ns": 60626854
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
