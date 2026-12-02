# CellBench Public Feedback — T11 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `2.9253x`

## Build & Static Check Log (first 4,000 chars)
```
size text=14936 data=816 bss=34320 sum=50072
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "reason": "",
  "spe_count": 6,
  "harness_version": "1.0.0-rc19",
  "status": "pass",
  "time_ns_median": 29094887,
  "speedup_vs_B0": 3.600009,
  "gflops": 0.576638,
  "time_ns_min": 29094086,
  "mode": "public",
  "task": "T11",
  "speedup_vs_B1": 2.925307,
  "roofline_pct": 2.2525,
  "schema": "cellbench.result.v1",
  "baseline_ns": {
    "B0": 104741867,
    "B1": 85111466
  },
  "gbytes_per_s": 0.576638,
  "cv_pct": 0.0018,
  "time_ns_max": 29095526,
  "sizes": {
    "n": 16777216,
    "m": 16777216,
    "k": 16777216
  },
  "runs": [
    {
      "spe_dec_ticks": [
        2318275,
        2318432,
        2317919,
        2317829,
        2317835,
        2317816
      ],
      "ns": 29318284,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "warmup"
    },
    {
      "spe_dec_ticks": [
        2316799,
        2316993,
        2317033,
        2317021,
        2317005,
        2317017
      ],
      "ns": 29094887,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        2316799,
        2317010,
        2317027,
        2317018,
        2317008,
        2317022
      ],
      "ns": 29094086,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        2316798,
        2317001,
        2317029,
        2317023,
        2317006,
        2317020
      ],
      "ns": 29094536,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        2316800,
        2316994,
        2317031,
        2317030,
        2317023,
        2317028
      ],
      "ns": 29095526,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        2316799,
        2316998,
        2317035,
        2317028,
        2317011,
        2317007
      ],
      "ns": 29095313,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "timed"
    },
    {
      "spe_dec_ticks": [
        2316795,
        2316998,
        2317021,
        2317028,
        2317018,
        2317015
      ],
      "ns": 29093170,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "perturbed"
    },
    {
      "spe_dec_ticks": [
        2316802,
        2316992,
        2317030,
        2317027,
        2317013,
        2317023
      ],
      "ns": 29095464,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "structured"
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
