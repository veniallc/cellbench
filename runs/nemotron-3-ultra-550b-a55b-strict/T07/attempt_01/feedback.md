# CellBench Public Feedback — T07 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `17.0314x`

## Build & Static Check Log (first 4,000 chars)
```
size text=14672 data=816 bss=49680 sum=65168
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "harness_version": "1.0.0-rc19",
  "speedup_vs_B1": 17.031432,
  "time_ns_max": 3448785,
  "time_ns_median": 3382431,
  "schema": "cellbench.result.v1",
  "gflops": 22.276903,
  "sizes": {
    "n": 2048,
    "m": 2048,
    "k": 2048
  },
  "status": "pass",
  "baseline_ns": {
    "B0": 218715401,
    "B1": 57607644
  },
  "spe_count": 6,
  "cv_pct": 0.8335,
  "gbytes_per_s": 9.910539,
  "time_ns_min": 3371616,
  "mode": "public",
  "task": "T07",
  "roofline_pct": 38.713,
  "reason": "",
  "speedup_vs_B0": 64.662191,
  "runs": [
    {
      "max_err_over_bound": 0.51973068,
      "kind": "warmup",
      "ns": 148648546,
      "spe_dec_ticks": [
        11365190,
        11845208,
        8890904,
        6291900,
        5574725,
        3894050
      ],
      "pass": true
    },
    {
      "max_err_over_bound": 0.55418548,
      "kind": "timed",
      "ns": 3448785,
      "spe_dec_ticks": [
        269310,
        269191,
        268053,
        268292,
        265742,
        262701
      ],
      "pass": true
    },
    {
      "max_err_over_bound": 0.57204662,
      "kind": "timed",
      "ns": 3408747,
      "spe_dec_ticks": [
        267389,
        266608,
        266832,
        266417,
        264583,
        259945
      ],
      "pass": true
    },
    {
      "max_err_over_bound": 0.60095705,
      "kind": "timed",
      "ns": 3371616,
      "spe_dec_ticks": [
        264546,
        263874,
        263457,
        262312,
        260202,
        257139
      ],
      "pass": true
    },
    {
      "max_err_over_bound": 0.68474326,
      "kind": "timed",
      "ns": 3378571,
      "spe_dec_ticks": [
        264985,
        262864,
        265251,
        264118,
        261964,
        258121
      ],
      "pass": true
    },
    {
      "max_err_over_bound": 0.59722563,
      "kind": "timed",
      "ns": 3382431,
      "spe_dec_ticks": [
        265222,
        262535,
        262778,
        263187,
        260459,
        256376
      ],
      "pass": true
    },
    {
      "max_err_over_bound": 0.59722563,
      "kind": "perturbed",
      "ns": 3407206,
      "spe_dec_ticks": [
        267241,
        267223,
        267177,
        266768,
        264546,
        261557
      ],
      "pass": true
    },
    {
      "max_err_over_bound": 0,
      "kind": "structured",
      "ns": 3431178,
      "spe_dec_ticks": [
        269224,
        268615,
        267574,
        267073,
        264382,
        261893
      ],
      "pass": true
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
