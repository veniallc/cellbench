# CellBench Public Feedback — T04 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `245.4894x`

## Build & Static Check Log (first 4,000 chars)
```
kernel.c: In function 'cb_kernel':
kernel.c:108:10: warning: iteration 1073741823 invokes undefined behavior [-Waggressive-loop-optimizations]
  108 |         p[i] = 0.0f;
      |          ^
kernel.c:107:5: note: within this loop
  107 |     for (; i < n; i++)
      |     ^~~
size text=21128 data=816 bss=84496 sum=106440
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "sizes": {
    "n": 512,
    "m": 512,
    "k": 512
  },
  "reason": "",
  "schema": "cellbench.result.v1",
  "roofline_pct": 57.6053,
  "spe_count": 6,
  "gbytes_per_s": 1.036895,
  "speedup_vs_B0": 349.299916,
  "task": "T04",
  "mode": "public",
  "cv_pct": 0.2396,
  "gflops": 88.48168,
  "time_ns_median": 3033797,
  "time_ns_max": 3049311,
  "status": "pass",
  "time_ns_min": 3028759,
  "speedup_vs_B1": 246.605025,
  "baseline_ns": {
    "B0": 1059705038,
    "B1": 748149586
  },
  "harness_version": "1.0.0-rc19",
  "runs": [
    {
      "max_err_over_bound": 0.45978219,
      "pass": true,
      "kind": "warmup",
      "spe_dec_ticks": [
        229585,
        237451,
        233574,
        235472,
        234879,
        232498
      ],
      "ns": 3155338
    },
    {
      "max_err_over_bound": 0.42467852,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        225032,
        232621,
        233810,
        235244,
        237462,
        237784
      ],
      "ns": 3031579
    },
    {
      "max_err_over_bound": 0.41681406,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        224316,
        232890,
        233259,
        235449,
        237461,
        237681
      ],
      "ns": 3028759
    },
    {
      "max_err_over_bound": 0.44559211,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        225222,
        235179,
        234735,
        235513,
        237870,
        237885
      ],
      "ns": 3033797
    },
    {
      "max_err_over_bound": 0.42287031,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        224431,
        236626,
        234569,
        237336,
        239163,
        239006
      ],
      "ns": 3049311
    },
    {
      "max_err_over_bound": 0.43860054,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        224460,
        235750,
        233520,
        236473,
        238446,
        238434
      ],
      "ns": 3039511
    },
    {
      "max_err_over_bound": 0.43860054,
      "pass": true,
      "kind": "perturbed",
      "spe_dec_ticks": [
        224862,
        235692,
        234938,
        237606,
        239219,
        239369
      ],
      "ns": 3050476
    },
    {
      "max_err_over_bound": 0.48910069,
      "pass": true,
      "kind": "structured",
      "spe_dec_ticks": [
        224868,
        232316,
        233509,
        235179,
        237090,
        237644
      ],
      "ns": 3027707
    }
  ]
}
```
### Public size-index 1
```json
{
  "sizes": {
    "n": 1024,
    "m": 1024,
    "k": 1024
  },
  "reason": "",
  "schema": "cellbench.result.v1",
  "roofline_pct": 55.7678,
  "spe_count": 6,
  "gbytes_per_s": 0.501911,
  "speedup_vs_B0": 336.617979,
  "task": "T04",
  "mode": "public",
  "cv_pct": 0.4783,
  "gflops": 85.659414,
  "time_ns_median": 25070025,
  "time_ns_max": 25267381,
  "status": "pass",
  "time_ns_min": 24925438,
  "speedup_vs_B1": 244.378771,
  "baseline_ns": {
    "B0": 8439021141,
    "B1": 6126581905
  },
  "harness_version": "1.0.0-rc19",
  "runs": [
    {
      "max_err_over_bound": 0.39200948,
      "pass": true,
      "kind": "warmup",
      "spe_dec_ticks": [
        1870918,
        1960833,
        1961284,
        1891411,
        1945943,
        1848410
      ],
      "ns": 24713509
    },
    {
      "max_err_over_bound": 0.3690044,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        1978259,
        1982225,
        1984344,
        1984781,
        1982174,
        1982959
      ],
      "ns": 24925438
    },
    {
      "max_err_over_bound": 0.40351383,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        2008315,
        2009269,
        2009690,
        2009760,
        2007654,
        2008109
      ],
      "ns": 25267381
    },
    {
      "max_err_over_bound": 0.36667092,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        2000536,
        2001645,
        2002256,
        2002482,
        1999964,
        2000577
      ],
      "ns": 25149787
    },
    {
      "max_err_over_bound": 0.38941626,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        1987698,
        1988420,
        1989823,
        1989866,
        1987019,
        1987952
      ],
      "ns": 24990614
    },
    {
      "max_err_over_bound": 0.38010372,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        1994038,
        1994023,
        1995716,
        1996195,
        1993128,
        1993696
      ],
      "ns": 25070025
    },
    {
      "max_err_over_bound": 0.38010372,
      "pass": true,
      "kind": "perturbed",
      "spe_dec_ticks": [
        2009008,
        2008777,
        2009790,
        2009964,
        2007662,
        2008202
      ],
      "ns": 25242055
    },
    {
      "max_err_over_bound": 0.46656633,
      "pass": true,
      "kind": "structured",
      "spe_dec_ticks": [
        1991041,
        1991418,
        1993101,
        1993528,
        1990164,
        1991748
      ],
      "ns": 25037155
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
