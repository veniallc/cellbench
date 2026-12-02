# CellBench Public Feedback — T14 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `2.9647x`

## Build & Static Check Log (first 4,000 chars)
```
size text=16568 data=816 bss=157328 sum=174712
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "reason": "",
  "mode": "public",
  "harness_version": "1.0.0-rc19",
  "roofline_pct": 9.6562,
  "speedup_vs_B0": 3.502373,
  "schema": "cellbench.result.v1",
  "baseline_ns": {
    "B0": 17827869,
    "B1": 15091165
  },
  "sizes": {
    "n": 131072,
    "m": 8,
    "k": 131072
  },
  "task": "T14",
  "gflops": 0.411996,
  "time_ns_min": 5087745,
  "status": "pass",
  "cv_pct": 0.0231,
  "spe_count": 6,
  "gbytes_per_s": 2.471976,
  "speedup_vs_B1": 2.964734,
  "time_ns_max": 5091078,
  "time_ns_median": 5090225,
  "runs": [
    {
      "pass": true,
      "max_err_over_bound": 0.45347177,
      "spe_dec_ticks": [
        113311,
        105324,
        101189,
        108672,
        150660,
        412202
      ],
      "ns": 5340501,
      "kind": "warmup"
    },
    {
      "pass": true,
      "max_err_over_bound": 0.45097428,
      "spe_dec_ticks": [
        99808,
        99500,
        101936,
        102215,
        101928,
        402164
      ],
      "ns": 5090226,
      "kind": "timed"
    },
    {
      "pass": true,
      "max_err_over_bound": 0.44772273,
      "spe_dec_ticks": [
        99761,
        99206,
        101779,
        101936,
        101744,
        402078
      ],
      "ns": 5091078,
      "kind": "timed"
    },
    {
      "pass": true,
      "max_err_over_bound": 0.44120139,
      "spe_dec_ticks": [
        99657,
        99358,
        101913,
        101892,
        101838,
        402167
      ],
      "ns": 5088872,
      "kind": "timed"
    },
    {
      "pass": true,
      "max_err_over_bound": 0.45379168,
      "spe_dec_ticks": [
        99674,
        99420,
        101949,
        101924,
        101886,
        402151
      ],
      "ns": 5087745,
      "kind": "timed"
    },
    {
      "pass": true,
      "max_err_over_bound": 0.4828599,
      "spe_dec_ticks": [
        99846,
        99373,
        101948,
        101992,
        101912,
        402244
      ],
      "ns": 5090225,
      "kind": "timed"
    },
    {
      "pass": true,
      "max_err_over_bound": 0.4828599,
      "spe_dec_ticks": [
        99764,
        99339,
        101892,
        101923,
        101863,
        402235
      ],
      "ns": 5090977,
      "kind": "perturbed"
    },
    {
      "pass": true,
      "max_err_over_bound": 0,
      "spe_dec_ticks": [
        95633,
        96583,
        97452,
        98128,
        97960,
        96719
      ],
      "ns": 1285727,
      "kind": "structured"
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
