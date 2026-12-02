# CellBench Public Feedback — T05 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `49.3502x`

## Build & Static Check Log (first 4,000 chars)
```
size text=23416 data=816 bss=166928 sum=191160
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "time_ns_median": 27095025,
  "roofline_pct": 90.2294,
  "harness_version": "1.0.0-rc19",
  "task": "T05",
  "cv_pct": 0.027,
  "gflops": 9.907186,
  "mode": "public",
  "speedup_vs_B0": 61.735318,
  "reason": "",
  "baseline_ns": {
    "B0": 1672719975,
    "B1": 1337146152
  },
  "gbytes_per_s": 0.2322,
  "status": "pass",
  "time_ns_min": 27077105,
  "schema": "cellbench.result.v1",
  "spe_count": 6,
  "speedup_vs_B1": 49.350246,
  "sizes": {
    "n": 512,
    "m": 512,
    "k": 512
  },
  "time_ns_max": 27096529,
  "runs": [
    {
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 27215965,
      "kind": "warmup",
      "spe_dec_ticks": [
        2159325,
        2162781,
        2134576,
        2134410,
        2133495,
        2134256
      ]
    },
    {
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 27094273,
      "kind": "timed",
      "spe_dec_ticks": [
        2156300,
        2157626,
        2134736,
        2135007,
        2135162,
        2134789
      ]
    },
    {
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 27096529,
      "kind": "timed",
      "spe_dec_ticks": [
        2156363,
        2157731,
        2134762,
        2134957,
        2135029,
        2134821
      ]
    },
    {
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 27095314,
      "kind": "timed",
      "spe_dec_ticks": [
        2156328,
        2157758,
        2134954,
        2135070,
        2135049,
        2134840
      ]
    },
    {
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 27077105,
      "kind": "timed",
      "spe_dec_ticks": [
        2156144,
        2156203,
        2132901,
        2133560,
        2134040,
        2133955
      ]
    },
    {
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 27095025,
      "kind": "timed",
      "spe_dec_ticks": [
        2156318,
        2157691,
        2134855,
        2135087,
        2135119,
        2134903
      ]
    },
    {
      "max_err_over_bound": 0,
      "pass": true,
      "ns": 27096315,
      "kind": "perturbed",
      "spe_dec_ticks": [
        2156296,
        2157620,
        2134778,
        2134943,
        2135052,
        2134822
      ]
    },
    {
      "max_err_over_bound": 0.0098534018,
      "pass": true,
      "ns": 27096190,
      "kind": "structured",
      "spe_dec_ticks": [
        2156282,
        2157675,
        2134700,
        2134907,
        2135014,
        2134736
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
