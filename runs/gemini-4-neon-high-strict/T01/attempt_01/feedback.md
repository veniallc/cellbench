# CellBench Public Feedback — T01 (Attempt 1/10)

- **Build / Static Check:** `pass`
- **Overall Public Status:** `pass`
- **Public Speedup vs B1:** `8.2758x`

## Build & Static Check Log (first 4,000 chars)
```
size text=16888 data=816 bss=147984 sum=165688
```

## Public Run Results (sanitized)
### Public size-index 0
```json
{
  "task": "T01",
  "time_ns_min": 705126,
  "harness_version": "1.0.0-rc19",
  "status": "pass",
  "reason": "",
  "speedup_vs_B1": 8.187584,
  "time_ns_max": 719800,
  "gflops": 2.927846,
  "cv_pct": 0.7613,
  "mode": "public",
  "time_ns_median": 716278,
  "spe_count": 6,
  "speedup_vs_B0": 18.509794,
  "baseline_ns": {
    "B0": 13258158,
    "B1": 5864586
  },
  "roofline_pct": 68.6214,
  "gbytes_per_s": 17.567079,
  "schema": "cellbench.result.v1",
  "sizes": {
    "n": 1048576,
    "m": 1048576,
    "k": 1048576
  },
  "runs": [
    {
      "ns": 785314,
      "max_err_over_bound": 0.49978377,
      "pass": true,
      "kind": "warmup",
      "spe_dec_ticks": [
        34033,
        41581,
        44299,
        43374,
        42184,
        40289
      ]
    },
    {
      "ns": 710865,
      "max_err_over_bound": 0.49990828,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        50508,
        51936,
        52222,
        52442,
        52313,
        51908
      ]
    },
    {
      "ns": 716278,
      "max_err_over_bound": 0.49955798,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        50626,
        51953,
        52555,
        52548,
        52467,
        51960
      ]
    },
    {
      "ns": 718522,
      "max_err_over_bound": 0.4998213,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        50385,
        51743,
        52732,
        52605,
        52291,
        51944
      ]
    },
    {
      "ns": 705126,
      "max_err_over_bound": 0.49998622,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        50038,
        51483,
        51817,
        51963,
        51949,
        51321
      ]
    },
    {
      "ns": 719800,
      "max_err_over_bound": 0.49882334,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        50425,
        51772,
        52777,
        52604,
        52306,
        51930
      ]
    },
    {
      "ns": 709561,
      "max_err_over_bound": 0.49976879,
      "pass": true,
      "kind": "perturbed",
      "spe_dec_ticks": [
        49972,
        51530,
        51902,
        52145,
        52000,
        51528
      ]
    },
    {
      "ns": 717757,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "structured",
      "spe_dec_ticks": [
        50569,
        52038,
        52775,
        52601,
        52335,
        52018
      ]
    }
  ]
}
```
### Public size-index 1
```json
{
  "task": "T01",
  "time_ns_min": 2055138,
  "harness_version": "1.0.0-rc19",
  "status": "pass",
  "reason": "",
  "speedup_vs_B1": 8.364883,
  "time_ns_max": 2076040,
  "gflops": 3.04204,
  "cv_pct": 0.3362,
  "mode": "public",
  "time_ns_median": 2068170,
  "spe_count": 6,
  "speedup_vs_B0": 19.224653,
  "baseline_ns": {
    "B0": 39759850,
    "B1": 17300000
  },
  "roofline_pct": 71.2978,
  "gbytes_per_s": 18.25224,
  "schema": "cellbench.result.v1",
  "sizes": {
    "n": 3145728,
    "m": 3145728,
    "k": 3145728
  },
  "runs": [
    {
      "ns": 190371905,
      "max_err_over_bound": 0.49960374,
      "pass": true,
      "kind": "warmup",
      "spe_dec_ticks": [
        15174442,
        14050088,
        10062180,
        12136301,
        9836029,
        8921242
      ]
    },
    {
      "ns": 2076040,
      "max_err_over_bound": 0.49995386,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        158770,
        160830,
        160640,
        161024,
        160838,
        160490
      ]
    },
    {
      "ns": 2069674,
      "max_err_over_bound": 0.49971437,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        158438,
        160481,
        160620,
        160730,
        160460,
        160220
      ]
    },
    {
      "ns": 2063597,
      "max_err_over_bound": 0.49999597,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        157766,
        159967,
        159788,
        160209,
        160193,
        159885
      ]
    },
    {
      "ns": 2068170,
      "max_err_over_bound": 0.49999391,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        158139,
        160193,
        160234,
        160436,
        160114,
        159951
      ]
    },
    {
      "ns": 2055138,
      "max_err_over_bound": 0.49960843,
      "pass": true,
      "kind": "timed",
      "spe_dec_ticks": [
        157178,
        159209,
        159319,
        159519,
        159426,
        159164
      ]
    },
    {
      "ns": 2067030,
      "max_err_over_bound": 0.49999867,
      "pass": true,
      "kind": "perturbed",
      "spe_dec_ticks": [
        158191,
        159448,
        160331,
        160245,
        159948,
        159638
      ]
    },
    {
      "ns": 2071391,
      "max_err_over_bound": 0,
      "pass": true,
      "kind": "structured",
      "spe_dec_ticks": [
        158472,
        159997,
        160661,
        160543,
        160292,
        159998
      ]
    }
  ]
}
```

Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.
