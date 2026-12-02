# CellBench Public Feedback — T04 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `22.1347x`

## Build & Static Check Log (first 4,000 chars)
```
size text=11000 data=816 bss=74256 sum=86072
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "task": "T04",
  "baseline_ns": {
    "B0": 1059705038,
    "B1": 748149586
  },
  "sizes": {
    "n": 512,
    "m": 512,
    "k": 512
  },
  "time_ns_min": 34559398,
  "speedup_vs_B1": 21.647062,
  "schema": "cellbench.result.v1",
  "reason": "",
  "speedup_vs_B0": 30.66165,
  "gbytes_per_s": 0.091019,
  "status": "pass",
  "roofline_pct": 5.0566,
  "cv_pct": 0.0045,
  "time_ns_median": 34561253,
  "gflops": 7.766948,
  "mode": "public",
  "time_ns_max": 34564210,
  "spe_count": 6,
  "harness_version": "1.0.0-rc19",
  "runs": [
    {
      "kind": "warmup",
      "pass": true,
      "max_err_over_bound": 0.46878281,
      "ns": 34653947,
      "spe_dec_ticks": [
        2755189,
        2754104,
        2722274,
        2722461,
        2722375,
        2722486
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.41881146,
      "ns": 34561729,
      "spe_dec_ticks": [
        2753284,
        2753354,
        2721423,
        2721773,
        2721537,
        2721667
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.42201609,
      "ns": 34561253,
      "spe_dec_ticks": [
        2753276,
        2753318,
        2721468,
        2721758,
        2721519,
        2721725
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.44826014,
      "ns": 34564210,
      "spe_dec_ticks": [
        2753319,
        2753341,
        2721472,
        2721708,
        2721534,
        2721696
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.4339559,
      "ns": 34559398,
      "spe_dec_ticks": [
        2753283,
        2753298,
        2721419,
        2721712,
        2721512,
        2721681
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.42825533,
      "ns": 34561215,
      "spe_dec_ticks": [
        2753270,
        2753369,
        2721447,
        2721708,
        2721504,
        2721682
      ]
    },
    {
      "kind": "perturbed",
      "pass": true,
      "max_err_over_bound": 0.42825533,
      "ns": 34560726,
      "spe_dec_ticks": [
        2753249,
        2753297,
        2721431,
        2721678,
        2721498,
        2721672
      ]
    },
    {
      "kind": "structured",
      "pass": true,
      "max_err_over_bound": 0.48408349,
      "ns": 34561078,
      "spe_dec_ticks": [
        2753280,
        2753306,
        2721452,
        2721684,
        2721518,
        2721718
      ]
    }
  ]
}
```
### Public size-index 1
```json
{
  "task": "T04",
  "baseline_ns": {
    "B0": 8439021141,
    "B1": 6126581905
  },
  "sizes": {
    "n": 1024,
    "m": 1024,
    "k": 1024
  },
  "time_ns_min": 270668220,
  "speedup_vs_B1": 22.633304,
  "schema": "cellbench.result.v1",
  "reason": "",
  "speedup_vs_B0": 31.176101,
  "gbytes_per_s": 0.046485,
  "status": "pass",
  "roofline_pct": 5.165,
  "cv_pct": 0.0052,
  "time_ns_median": 270688797,
  "gflops": 7.933404,
  "mode": "public",
  "time_ns_max": 270711704,
  "spe_count": 6,
  "harness_version": "1.0.0-rc19",
  "runs": [
    {
      "kind": "warmup",
      "pass": true,
      "max_err_over_bound": 0.3844546,
      "ns": 271124612,
      "spe_dec_ticks": [
        21596814,
        21613568,
        21625772,
        21595784,
        21469453,
        21469631
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.37776594,
      "ns": 270711704,
      "spe_dec_ticks": [
        21594097,
        21594525,
        21595525,
        21595178,
        21471058,
        21470614
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.37137922,
      "ns": 270684085,
      "spe_dec_ticks": [
        21594084,
        21594533,
        21596018,
        21595616,
        21471040,
        21470631
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.40471297,
      "ns": 270668220,
      "spe_dec_ticks": [
        21594103,
        21594321,
        21594873,
        21594774,
        21470937,
        21470524
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.37921318,
      "ns": 270691040,
      "spe_dec_ticks": [
        21594158,
        21594197,
        21596280,
        21595894,
        21471051,
        21470633
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.40534721,
      "ns": 270688797,
      "spe_dec_ticks": [
        21594078,
        21594163,
        21596296,
        21595866,
        21471004,
        21470642
      ]
    },
    {
      "kind": "perturbed",
      "pass": true,
      "max_err_over_bound": 0.40534721,
      "ns": 270685815,
      "spe_dec_ticks": [
        21594103,
        21594157,
        21596238,
        21595871,
        21471109,
        21470646
      ]
    },
    {
      "kind": "structured",
      "pass": true,
      "max_err_over_bound": 0.47292545,
      "ns": 270681215,
      "spe_dec_ticks": [
        21594139,
        21594193,
        21595726,
        21595365,
        21470783,
        21470360
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
