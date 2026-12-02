# CellBench Public Feedback — T01 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `3.6451x`

## Build & Static Check Log (first 4,000 chars)
```
size text=11272 data=816 bss=16912 sum=29000
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "schema": "cellbench.result.v1",
  "baseline_ns": {
    "B0": 13258158,
    "B1": 5864586
  },
  "roofline_pct": 25.3968,
  "time_ns_min": 1920965,
  "harness_version": "1.0.0-rc19",
  "reason": "",
  "cv_pct": 0.5112,
  "mode": "public",
  "gflops": 1.083596,
  "task": "T01",
  "speedup_vs_B1": 3.030224,
  "spe_count": 6,
  "gbytes_per_s": 6.501574,
  "status": "pass",
  "speedup_vs_B0": 6.850473,
  "time_ns_max": 1946002,
  "sizes": {
    "n": 1048576,
    "m": 1048576,
    "k": 1048576
  },
  "time_ns_median": 1935364,
  "runs": [
    {
      "kind": "warmup",
      "spe_dec_ticks": [
        425150,
        372616,
        286602,
        529644,
        187880,
        233161
      ],
      "max_err_over_bound": 0.49895017,
      "pass": true,
      "ns": 7091842
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        109399,
        149720,
        148528,
        120279,
        129748,
        148450
      ],
      "max_err_over_bound": 0.49999231,
      "pass": true,
      "ns": 1935364
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        108907,
        149131,
        148928,
        119977,
        129896,
        148551
      ],
      "max_err_over_bound": 0.49986605,
      "pass": true,
      "ns": 1924323
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        110001,
        150738,
        148787,
        120437,
        129781,
        148930
      ],
      "max_err_over_bound": 0.49977751,
      "pass": true,
      "ns": 1946002
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        108855,
        150583,
        149401,
        120056,
        129789,
        149307
      ],
      "max_err_over_bound": 0.49916129,
      "pass": true,
      "ns": 1942907
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        109038,
        148828,
        148642,
        120108,
        130319,
        148258
      ],
      "max_err_over_bound": 0.49998391,
      "pass": true,
      "ns": 1920965
    },
    {
      "kind": "perturbed",
      "spe_dec_ticks": [
        109603,
        149246,
        149262,
        119575,
        129856,
        148886
      ],
      "max_err_over_bound": 0.49974114,
      "pass": true,
      "ns": 1927381
    },
    {
      "kind": "structured",
      "spe_dec_ticks": [
        109808,
        150972,
        149939,
        120703,
        130432,
        149898
      ],
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 1948972
    }
  ]
}
```
### Public size-index 1
```json
{
  "schema": "cellbench.result.v1",
  "baseline_ns": {
    "B0": 39759850,
    "B1": 17300000
  },
  "roofline_pct": 37.3737,
  "time_ns_min": 3931278,
  "harness_version": "1.0.0-rc19",
  "reason": "",
  "cv_pct": 0.2295,
  "mode": "public",
  "gflops": 1.59461,
  "task": "T01",
  "speedup_vs_B1": 4.384797,
  "spe_count": 6,
  "gbytes_per_s": 9.567661,
  "status": "pass",
  "speedup_vs_B0": 10.07739,
  "time_ns_max": 3957344,
  "sizes": {
    "n": 3145728,
    "m": 3145728,
    "k": 3145728
  },
  "time_ns_median": 3945451,
  "runs": [
    {
      "kind": "warmup",
      "spe_dec_ticks": [
        15712041,
        15286078,
        12956212,
        11881662,
        9776770,
        9909210
      ],
      "max_err_over_bound": 0.49987064,
      "pass": true,
      "ns": 197037481
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        309731,
        310238,
        309836,
        309351,
        311216,
        310698
      ],
      "max_err_over_bound": 0.49943614,
      "pass": true,
      "ns": 3953358
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        309086,
        307832,
        307840,
        307433,
        308806,
        309429
      ],
      "max_err_over_bound": 0.49998439,
      "pass": true,
      "ns": 3931278
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        311099,
        309322,
        309527,
        309564,
        310908,
        310922
      ],
      "max_err_over_bound": 0.49999483,
      "pass": true,
      "ns": 3957344
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        309893,
        309832,
        309984,
        309107,
        310405,
        310533
      ],
      "max_err_over_bound": 0.49998389,
      "pass": true,
      "ns": 3942795
    },
    {
      "kind": "timed",
      "spe_dec_ticks": [
        310094,
        309556,
        308590,
        308657,
        310043,
        310722
      ],
      "max_err_over_bound": 0.49999847,
      "pass": true,
      "ns": 3945451
    },
    {
      "kind": "perturbed",
      "spe_dec_ticks": [
        309435,
        310115,
        308584,
        309433,
        310108,
        310105
      ],
      "max_err_over_bound": 0.49956503,
      "pass": true,
      "ns": 3944662
    },
    {
      "kind": "structured",
      "spe_dec_ticks": [
        310453,
        309945,
        309426,
        309558,
        309991,
        310458
      ],
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 3950176
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
