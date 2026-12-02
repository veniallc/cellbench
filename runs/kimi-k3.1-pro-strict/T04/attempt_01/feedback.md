# CellBench Public Feedback — T04 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `226.0655x`

## Build & Static Check Log (first 4,000 chars)
```
size text=19072 data=816 bss=164368 sum=184256
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "roofline_pct": 51.2514,
  "gbytes_per_s": 0.922525,
  "sizes": {
    "n": 512,
    "m": 512,
    "k": 512
  },
  "reason": "",
  "schema": "cellbench.result.v1",
  "harness_version": "1.0.0-rc19",
  "spe_count": 6,
  "baseline_ns": {
    "B0": 1059705038,
    "B1": 748149586
  },
  "speedup_vs_B0": 310.771961,
  "cv_pct": 0.4553,
  "time_ns_min": 3397544,
  "speedup_vs_B1": 219.404368,
  "task": "T04",
  "status": "pass",
  "time_ns_median": 3409912,
  "time_ns_max": 3435527,
  "gflops": 78.722107,
  "mode": "public",
  "runs": [
    {
      "spe_dec_ticks": [
        258012,
        264333,
        252284,
        251214,
        251179,
        249995
      ],
      "kind": "warmup",
      "ns": 3470012,
      "max_err_over_bound": 0.44273689,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        261708,
        269516,
        256162,
        259960,
        260677,
        264050
      ],
      "kind": "timed",
      "ns": 3433045,
      "max_err_over_bound": 0.45487346,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        262567,
        267019,
        258550,
        258786,
        261423,
        263776
      ],
      "kind": "timed",
      "ns": 3403346,
      "max_err_over_bound": 0.42178765,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        262419,
        266590,
        258287,
        259644,
        264343,
        264425
      ],
      "kind": "timed",
      "ns": 3397544,
      "max_err_over_bound": 0.42463394,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        259405,
        267443,
        257338,
        258638,
        259070,
        260797
      ],
      "kind": "timed",
      "ns": 3409912,
      "max_err_over_bound": 0.46948893,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        263188,
        269726,
        259067,
        260706,
        261137,
        263580
      ],
      "kind": "timed",
      "ns": 3435527,
      "max_err_over_bound": 0.41762297,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        261634,
        266431,
        258095,
        259463,
        264424,
        264518
      ],
      "kind": "perturbed",
      "ns": 3394637,
      "max_err_over_bound": 0.41762297,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        260225,
        272465,
        256685,
        260005,
        268267,
        268411
      ],
      "kind": "structured",
      "ns": 3472393,
      "max_err_over_bound": 0.49152532,
      "pass": true
    }
  ]
}
```
### Public size-index 1
```json
{
  "roofline_pct": 53.155,
  "gbytes_per_s": 0.478395,
  "sizes": {
    "n": 1024,
    "m": 1024,
    "k": 1024
  },
  "reason": "",
  "schema": "cellbench.result.v1",
  "harness_version": "1.0.0-rc19",
  "spe_count": 6,
  "baseline_ns": {
    "B0": 8439021141,
    "B1": 6126581905
  },
  "speedup_vs_B0": 320.846428,
  "cv_pct": 0.2147,
  "time_ns_min": 26299085,
  "speedup_vs_B1": 232.928901,
  "task": "T04",
  "status": "pass",
  "time_ns_median": 26302369,
  "time_ns_max": 26443208,
  "gflops": 81.646016,
  "mode": "public",
  "runs": [
    {
      "spe_dec_ticks": [
        2087629,
        2091836,
        2085695,
        2086539,
        2060780,
        2060570
      ],
      "kind": "warmup",
      "ns": 26321955,
      "max_err_over_bound": 0.36945805,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        2090598,
        2091792,
        2093912,
        2095023,
        2072503,
        2072799
      ],
      "kind": "timed",
      "ns": 26307368,
      "max_err_over_bound": 0.374526,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        2090358,
        2090847,
        2093428,
        2094418,
        2067945,
        2070446
      ],
      "kind": "timed",
      "ns": 26299085,
      "max_err_over_bound": 0.38424078,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        2089998,
        2092477,
        2094045,
        2094730,
        2068690,
        2070202
      ],
      "kind": "timed",
      "ns": 26302369,
      "max_err_over_bound": 0.42294938,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        2101817,
        2102631,
        2104634,
        2105795,
        2089364,
        2090273
      ],
      "kind": "timed",
      "ns": 26443208,
      "max_err_over_bound": 0.393529,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        2089878,
        2090431,
        2093491,
        2094479,
        2067669,
        2068857
      ],
      "kind": "timed",
      "ns": 26299436,
      "max_err_over_bound": 0.38739937,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        2091304,
        2092318,
        2094633,
        2095764,
        2069630,
        2070970
      ],
      "kind": "perturbed",
      "ns": 26317494,
      "max_err_over_bound": 0.38739937,
      "pass": true
    },
    {
      "spe_dec_ticks": [
        2089991,
        2091343,
        2093222,
        2094162,
        2068638,
        2070078
      ],
      "kind": "structured",
      "ns": 26298784,
      "max_err_over_bound": 0.46263843,
      "pass": true
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
