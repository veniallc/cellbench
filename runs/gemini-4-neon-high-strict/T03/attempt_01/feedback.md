# CellBench Public Feedback — T03 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `24.3352x`

## Build & Static Check Log (first 4,000 chars)
```
size text=18352 data=816 bss=98960 sum=118128
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "mode": "public",
  "reason": "",
  "status": "pass",
  "time_ns_max": 1664073,
  "speedup_vs_B0": 26.219648,
  "gbytes_per_s": 20.494786,
  "cv_pct": 0.8641,
  "harness_version": "1.0.0-rc19",
  "gflops": 2.561848,
  "spe_count": 6,
  "time_ns_min": 1624624,
  "speedup_vs_B1": 24.335186,
  "roofline_pct": 80.0578,
  "schema": "cellbench.result.v1",
  "sizes": {
    "n": 2097152,
    "m": 2097152,
    "k": 2097152
  },
  "baseline_ns": {
    "B0": 42927280,
    "B1": 39842005
  },
  "task": "T03",
  "time_ns_median": 1637218,
  "runs": [
    {
      "kind": "warmup",
      "pass": true,
      "max_err_over_bound": 0.0020747458,
      "ns": 58592794,
      "spe_dec_ticks": [
        4205568,
        4659468,
        4002350,
        2724286,
        3790962,
        3965447
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.0013464062,
      "ns": 1637218,
      "spe_dec_ticks": [
        124544,
        125801,
        125583,
        125658,
        125601,
        125230
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.00054690847,
      "ns": 1626741,
      "spe_dec_ticks": [
        124088,
        125121,
        125114,
        125251,
        125025,
        124788
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.00013179039,
      "ns": 1624624,
      "spe_dec_ticks": [
        123763,
        125041,
        124934,
        124998,
        124993,
        124594
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.00032739131,
      "ns": 1642782,
      "spe_dec_ticks": [
        125323,
        126395,
        126429,
        126529,
        126347,
        126104
      ]
    },
    {
      "kind": "timed",
      "pass": true,
      "max_err_over_bound": 0.00049447486,
      "ns": 1664073,
      "spe_dec_ticks": [
        123684,
        125438,
        125246,
        125228,
        125150,
        124826
      ]
    },
    {
      "kind": "perturbed",
      "pass": true,
      "max_err_over_bound": 0.00053653167,
      "ns": 1630939,
      "spe_dec_ticks": [
        124359,
        125553,
        125729,
        125658,
        125440,
        125262
      ]
    },
    {
      "kind": "structured",
      "pass": true,
      "max_err_over_bound": 0,
      "ns": 1634336,
      "spe_dec_ticks": [
        124339,
        125664,
        125744,
        125755,
        125492,
        125340
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
