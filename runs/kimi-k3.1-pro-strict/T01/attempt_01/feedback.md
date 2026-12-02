# CellBench Public Feedback — T01 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `6.2365x`

## Build & Static Check Log (first 4,000 chars)
```
size text=16408 data=816 bss=98832 sum=116056
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "speedup_vs_B1": 4.657864,
  "reason": "",
  "speedup_vs_B0": 10.530103,
  "gflops": 1.665633,
  "gbytes_per_s": 9.993799,
  "spe_count": 6,
  "mode": "public",
  "time_ns_max": 1269260,
  "roofline_pct": 39.0383,
  "time_ns_median": 1259072,
  "task": "T01",
  "harness_version": "1.0.0-rc19",
  "sizes": {
    "n": 1048576,
    "m": 1048576,
    "k": 1048576
  },
  "cv_pct": 0.5429,
  "baseline_ns": {
    "B0": 13258158,
    "B1": 5864586
  },
  "schema": "cellbench.result.v1",
  "time_ns_min": 1248884,
  "status": "pass",
  "runs": [
    {
      "pass": true,
      "spe_dec_ticks": [
        32546,
        88591,
        89694,
        90216,
        89206,
        87168
      ],
      "ns": 1327970,
      "max_err_over_bound": 0.49929393,
      "kind": "warmup"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        43460,
        96261,
        96480,
        96414,
        95858,
        95576
      ],
      "ns": 1264574,
      "max_err_over_bound": 0.49974142,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        42231,
        94105,
        94323,
        94585,
        92836,
        92439
      ],
      "ns": 1259072,
      "max_err_over_bound": 0.49998984,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        41808,
        92575,
        93200,
        92366,
        92752,
        92133
      ],
      "ns": 1248884,
      "max_err_over_bound": 0.49997607,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        44427,
        96253,
        96523,
        96858,
        96600,
        96024
      ],
      "ns": 1269260,
      "max_err_over_bound": 0.49933767,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        43392,
        95267,
        95206,
        96043,
        96091,
        95172
      ],
      "ns": 1258308,
      "max_err_over_bound": 0.4996256,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        43354,
        95150,
        96355,
        95741,
        95796,
        95171
      ],
      "ns": 1263509,
      "max_err_over_bound": 0.49923734,
      "kind": "perturbed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        43126,
        95310,
        96439,
        96328,
        96243,
        95877
      ],
      "ns": 1264060,
      "max_err_over_bound": 0,
      "kind": "structured"
    }
  ]
}
```
### Public size-index 1
```json
{
  "speedup_vs_B1": 8.350106,
  "reason": "",
  "speedup_vs_B0": 19.190691,
  "gflops": 3.036666,
  "gbytes_per_s": 18.219997,
  "spe_count": 6,
  "mode": "public",
  "time_ns_max": 2074211,
  "roofline_pct": 71.1719,
  "time_ns_median": 2071830,
  "task": "T01",
  "harness_version": "1.0.0-rc19",
  "sizes": {
    "n": 3145728,
    "m": 3145728,
    "k": 3145728
  },
  "cv_pct": 0.2616,
  "baseline_ns": {
    "B0": 39759850,
    "B1": 17300000
  },
  "schema": "cellbench.result.v1",
  "time_ns_min": 2059975,
  "status": "pass",
  "runs": [
    {
      "pass": true,
      "spe_dec_ticks": [
        9118945,
        8239518,
        10634038,
        10573520,
        11136335,
        7530858
      ],
      "ns": 141279812,
      "max_err_over_bound": 0.49993044,
      "kind": "warmup"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        158764,
        160075,
        160880,
        160781,
        160633,
        160388
      ],
      "ns": 2072845,
      "max_err_over_bound": 0.49999966,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        158165,
        160859,
        160717,
        160751,
        160542,
        160379
      ],
      "ns": 2074211,
      "max_err_over_bound": 0.49977038,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        158888,
        160582,
        160881,
        161064,
        160959,
        160699
      ],
      "ns": 2071830,
      "max_err_over_bound": 0.4996946,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        157845,
        159292,
        159948,
        159957,
        159853,
        159446
      ],
      "ns": 2059975,
      "max_err_over_bound": 0.49999505,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        158010,
        159701,
        160254,
        160543,
        160138,
        159828
      ],
      "ns": 2065100,
      "max_err_over_bound": 0.49999737,
      "kind": "timed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        157932,
        159987,
        160062,
        160140,
        159874,
        159594
      ],
      "ns": 2063196,
      "max_err_over_bound": 0.49979736,
      "kind": "perturbed"
    },
    {
      "pass": true,
      "spe_dec_ticks": [
        158457,
        160476,
        160438,
        160785,
        160472,
        160215
      ],
      "ns": 2071428,
      "max_err_over_bound": 0,
      "kind": "structured"
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
