# CellBench Public Feedback — T01 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `8.3002x`

## Build & Static Check Log (first 4,000 chars)
```
size text=16552 data=816 bss=98832 sum=116200
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "gbytes_per_s": 17.602171,
  "schema": "cellbench.result.v1",
  "task": "T01",
  "status": "pass",
  "spe_count": 6,
  "reason": "",
  "mode": "public",
  "gflops": 2.933695,
  "harness_version": "1.0.0-rc19",
  "speedup_vs_B1": 8.203939,
  "time_ns_max": 718697,
  "cv_pct": 0.4742,
  "time_ns_min": 708396,
  "baseline_ns": {
    "B0": 13258158,
    "B1": 5864586
  },
  "roofline_pct": 68.7585,
  "sizes": {
    "n": 1048576,
    "m": 1048576,
    "k": 1048576
  },
  "time_ns_median": 714850,
  "speedup_vs_B0": 18.546769,
  "runs": [
    {
      "spe_dec_ticks": [
        44359,
        50036,
        50798,
        50023,
        49194,
        47749
      ],
      "pass": true,
      "max_err_over_bound": 0.49998005,
      "ns": 781065,
      "kind": "warmup"
    },
    {
      "spe_dec_ticks": [
        50260,
        51648,
        52066,
        52165,
        52128,
        51575
      ],
      "pass": true,
      "max_err_over_bound": 0.49985948,
      "ns": 708396,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        50694,
        52300,
        52951,
        52894,
        52785,
        52240
      ],
      "pass": true,
      "max_err_over_bound": 0.49998914,
      "ns": 718697,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        50434,
        51952,
        52362,
        52468,
        52420,
        51788
      ],
      "pass": true,
      "max_err_over_bound": 0.49999743,
      "ns": 712882,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        50396,
        52067,
        52476,
        52497,
        52413,
        52089
      ],
      "pass": true,
      "max_err_over_bound": 0.49965712,
      "ns": 714850,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        50270,
        51871,
        52495,
        52537,
        52465,
        52047
      ],
      "pass": true,
      "max_err_over_bound": 0.49971672,
      "ns": 715376,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        50376,
        52121,
        52674,
        52520,
        52412,
        52180
      ],
      "pass": true,
      "max_err_over_bound": 0.49992651,
      "ns": 715827,
      "kind": "perturbed"
    },
    {
      "spe_dec_ticks": [
        50134,
        52040,
        52686,
        52512,
        52246,
        51904
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 716993,
      "kind": "structured"
    }
  ]
}
```
### Public size-index 1
```json
{
  "gbytes_per_s": 18.323402,
  "schema": "cellbench.result.v1",
  "task": "T01",
  "status": "pass",
  "spe_count": 6,
  "reason": "",
  "mode": "public",
  "gflops": 3.0539,
  "harness_version": "1.0.0-rc19",
  "speedup_vs_B1": 8.397496,
  "time_ns_max": 2078810,
  "cv_pct": 0.4053,
  "time_ns_min": 2058346,
  "baseline_ns": {
    "B0": 39759850,
    "B1": 17300000
  },
  "roofline_pct": 71.5758,
  "sizes": {
    "n": 3145728,
    "m": 3145728,
    "k": 3145728
  },
  "time_ns_median": 2060138,
  "speedup_vs_B0": 19.299605,
  "runs": [
    {
      "spe_dec_ticks": [
        20273217,
        19371665,
        17304949,
        12055529,
        16570924,
        15035009
      ],
      "pass": true,
      "max_err_over_bound": 0.49979825,
      "ns": 254247368,
      "kind": "warmup"
    },
    {
      "spe_dec_ticks": [
        157685,
        159159,
        159458,
        159834,
        159576,
        159199
      ],
      "pass": true,
      "max_err_over_bound": 0.49999784,
      "ns": 2058346,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        157654,
        158884,
        159713,
        160028,
        159689,
        159303
      ],
      "pass": true,
      "max_err_over_bound": 0.49964702,
      "ns": 2060138,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        157592,
        159476,
        159508,
        159889,
        159709,
        159337
      ],
      "pass": true,
      "max_err_over_bound": 0.49939653,
      "ns": 2059838,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        146821,
        157064,
        157263,
        157494,
        157117,
        156740
      ],
      "pass": true,
      "max_err_over_bound": 0.49990866,
      "ns": 2078810,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        158411,
        160467,
        160903,
        160880,
        160504,
        160281
      ],
      "pass": true,
      "max_err_over_bound": 0.49995874,
      "ns": 2073459,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        157778,
        159900,
        159766,
        160229,
        159898,
        159551
      ],
      "pass": true,
      "max_err_over_bound": 0.49979068,
      "ns": 2063873,
      "kind": "perturbed"
    },
    {
      "spe_dec_ticks": [
        158717,
        160705,
        160767,
        160975,
        160664,
        160379
      ],
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 2071829,
      "kind": "structured"
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
