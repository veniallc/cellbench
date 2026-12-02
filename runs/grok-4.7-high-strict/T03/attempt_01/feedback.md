# CellBench Public Feedback — T03 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `14.8558x`

## Build & Static Check Log (first 4,000 chars)
```
size text=14640 data=816 bss=71952 sum=87408
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "roofline_pct": 48.8725,
  "harness_version": "1.0.0-rc19",
  "sizes": {
    "n": 2097152,
    "m": 2097152,
    "k": 2097152
  },
  "spe_count": 6,
  "time_ns_max": 2842181,
  "speedup_vs_B1": 14.855788,
  "gflops": 1.56392,
  "reason": "",
  "speedup_vs_B0": 16.006187,
  "task": "T03",
  "gbytes_per_s": 12.511356,
  "schema": "cellbench.result.v1",
  "cv_pct": 2.8359,
  "baseline_ns": {
    "B0": 42927280,
    "B1": 39842005
  },
  "time_ns_min": 2671642,
  "status": "pass",
  "time_ns_median": 2681918,
  "mode": "public",
  "runs": [
    {
      "spe_dec_ticks": [
        457708,
        692134,
        132885,
        143385,
        230418,
        368333
      ],
      "ns": 8815927,
      "kind": "warmup",
      "pass": true,
      "max_err_over_bound": 3.1514899e-05
    },
    {
      "spe_dec_ticks": [
        108410,
        209246,
        208494,
        166415,
        208804,
        208705
      ],
      "ns": 2681918,
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.00050512095
    },
    {
      "spe_dec_ticks": [
        107710,
        209159,
        208821,
        165292,
        208505,
        208514
      ],
      "ns": 2680326,
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.00064177982
    },
    {
      "spe_dec_ticks": [
        122841,
        222166,
        221908,
        178750,
        221965,
        221860
      ],
      "ns": 2842181,
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 1.3182053e-05
    },
    {
      "spe_dec_ticks": [
        108483,
        208568,
        208421,
        165450,
        208135,
        208473
      ],
      "ns": 2671642,
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.00023914456
    },
    {
      "spe_dec_ticks": [
        113448,
        221209,
        220962,
        178029,
        220776,
        221210
      ],
      "ns": 2830438,
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.00013871477
    },
    {
      "spe_dec_ticks": [
        108395,
        208687,
        209014,
        165536,
        208592,
        208529
      ],
      "ns": 2677093,
      "kind": "perturbed",
      "pass": true,
      "max_err_over_bound": 0.00014938292
    },
    {
      "spe_dec_ticks": [
        107963,
        208711,
        208906,
        165485,
        208786,
        208580
      ],
      "ns": 2716265,
      "kind": "structured",
      "pass": true,
      "max_err_over_bound": 0
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
