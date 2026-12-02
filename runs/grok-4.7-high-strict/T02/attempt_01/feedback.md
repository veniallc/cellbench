# CellBench Public Feedback — T02 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `15.7603x`

## Build & Static Check Log (first 4,000 chars)
```
size text=11472 data=816 bss=33424 sum=45712
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "speedup_vs_B0": 24.788706,
  "cv_pct": 0.1762,
  "harness_version": "1.0.0-rc19",
  "mode": "public",
  "time_ns_min": 1303872,
  "time_ns_max": 1310915,
  "schema": "cellbench.result.v1",
  "gbytes_per_s": 12.831336,
  "task": "T02",
  "status": "pass",
  "spe_count": 6,
  "reason": "",
  "roofline_pct": 50.1224,
  "gflops": 3.207834,
  "baseline_ns": {
    "B0": 32411704,
    "B1": 20606842
  },
  "sizes": {
    "n": 4194304,
    "m": 4194304,
    "k": 4194304
  },
  "speedup_vs_B1": 15.760262,
  "time_ns_median": 1307519,
  "runs": [
    {
      "pass": true,
      "max_err_over_bound": 7.3141306e-06,
      "kind": "warmup",
      "ns": 54972869,
      "spe_dec_ticks": [
        4164622,
        4176569,
        4360528,
        182615,
        181089,
        364641
      ]
    },
    {
      "pass": true,
      "max_err_over_bound": 1.1227046e-05,
      "kind": "timed",
      "ns": 1308759,
      "spe_dec_ticks": [
        54725,
        99907,
        99787,
        56797,
        99570,
        99041
      ]
    },
    {
      "pass": true,
      "max_err_over_bound": 5.1085728e-06,
      "kind": "timed",
      "ns": 1307043,
      "spe_dec_ticks": [
        54729,
        99709,
        99607,
        56213,
        99368,
        99165
      ]
    },
    {
      "pass": true,
      "max_err_over_bound": 9.7009043e-06,
      "kind": "timed",
      "ns": 1303872,
      "spe_dec_ticks": [
        55050,
        99476,
        99722,
        56709,
        99539,
        99165
      ]
    },
    {
      "pass": true,
      "max_err_over_bound": 6.9710363e-06,
      "kind": "timed",
      "ns": 1307519,
      "spe_dec_ticks": [
        54766,
        99596,
        99962,
        57037,
        99610,
        99214
      ]
    },
    {
      "pass": true,
      "max_err_over_bound": 1.7296045e-06,
      "kind": "timed",
      "ns": 1310915,
      "spe_dec_ticks": [
        55434,
        99934,
        100024,
        56977,
        99632,
        99512
      ]
    },
    {
      "pass": true,
      "max_err_over_bound": 1.6906221e-06,
      "kind": "perturbed",
      "ns": 1321579,
      "spe_dec_ticks": [
        55033,
        100790,
        100799,
        56564,
        100425,
        100179
      ]
    },
    {
      "pass": true,
      "max_err_over_bound": 0.00096286493,
      "kind": "structured",
      "ns": 1310564,
      "spe_dec_ticks": [
        55612,
        99993,
        99877,
        57134,
        99723,
        99388
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
