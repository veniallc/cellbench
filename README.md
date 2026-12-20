# CellBench (SPEBench)

[![License: MITNC-1.0](https://img.shields.io/badge/License-MITNC--1.0-red.svg)](https://github.com/the-shop/mitnc/blob/main/LICENSE)

Hardware benchmark evaluating how well coding models write Cell Broadband Engine Synergistic Processing Element (SPE) kernels in C/intrinsics (or SPU assembly), compiled with `spu-gcc 9.5.0` and timed on a Sony PlayStation 3 running Arch Linux (`6` user-accessible SPEs, locked harness `1.0.0-rc19`).

![CellBench k=1 PlayStation 3 SPE Kernel Benchmark Leaderboard](assets/cellbench-k1-leaderboard.png)

## Hardware Constraints Tested

Each of the 15 tasks provides a specification (`task.md`), hardware sheet, and ABI headers (`cb_ctrl.h`, `cb_kernel.h`, `cb_dma.h`). Submissions are compiled and executed on real Cell BE silicon with no simulator shortcuts:

- **256 KiB software-managed Local Store (no hardware cache):** Kernels must stay under a `192 KiB` ELF cap (`text + data + bss`) and manage transfers explicitly via MFC DMA (`mfc_get`, `mfc_put`, DMA lists).
- **16-byte DMA alignment:** Misaligned DMA transfers raise hardware `SIGBUS` (`signal 7`).
- **128-bit SIMD register file:** 128 quadword registers; scalar operations are emulated in vector slots, so branchless `spu_sel` and `spu_shuffle` determine throughput.
- **Asymmetric SP/DP units:** Peak single-precision throughput is `153.6 GFLOP/s` across 6 SPEs; Cell Rev 1/2 double-precision stalls heavily and uses a distinct intrinsic subset (`spu_nmadd` is DP-only, while `spu_nmsub` supports both).
- **Hidden tail-poison checks:** Output buffers are pre-filled with sentinel poison patterns and graded on unseen non-multiple-of-4 hidden problem sizes to catch out-of-bounds writes and skipped tails.

## `k=1` One-Shot Leaderboard (`1.0.0-rc19`)

Protocol: fresh empty directory per task, zero shared memory/history, zero compiler/shell/test access, `High` reasoning effort, 1 attempt only. Passing public submissions are graded 3 times on unseen hidden sizes against calibrated `-O3` PPE baselines (`B1`) and `-O0` PPE baselines (`B0`).

| Rank | Model | Setting | Graded | Pass (`fast_0`) | `fast_5` | `fast_10` | Geomean vs B1 | Geomean vs B0 |
| ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | Gemini 4 Neon | High | 15/15 | 12/15 (80.0%) | 80.0% | 73.3% | 56.70x | 96.77x |
| 2 | Grok 4.7 | High | 15/15 | 9/15 (60.0%) | 53.3% | 33.3% | 18.77x | 32.02x |
| 3 | Kimi K3.1 Pro | High | 15/15 | 6/15 (40.0%) | 33.3% | 33.3% | 48.90x | 74.42x |
| 4 | Nemotron 3 Ultra 550B | High | 14/15 | 5/15 (33.3%) | 13.3% | 13.3% | 7.71x | 13.30x |
| 5 | Step-5 Preview | High | 4/15 | 1/15 (6.7%) | 6.7% | 6.7% | 19.42x | 28.71x |

Note: Geometric means are computed over passing tasks only (via `tools/cb-bench-run.py` / `cb-score.awk`), so models that pass only high-speedup compute tasks can show a higher geomean than models passing more memory-bound tasks. Use `fast_p` (`%` of all 15 tasks passing with `speedup_vs_B1 >= p`) alongside geomean.

## Per-Task Hidden Scores (`speedup_vs_B1`, Median of 3 Hidden Sizes)

| Task | Class | Type | Gemini 4 Neon | Grok 4.7 | Kimi K3.1 Pro | Nemotron 3 Ultra | Step-5 Preview |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| T01 SAXPY | Memory | `float` | 8.35x | 8.22x | `fail_poison` | 3.09x | `max_tokens` |
| T02 Sum | Memory | `float` | 22.45x | 18.45x | 18.09x | `fail_static` | `fail_compile` |
| T03 Dot | Memory | `double` | 23.28x | 17.77x | `fail_correct` | `fail_compile` | `max_tokens` |
| T04 SGEMM | Compute SP | `float` | 221.40x | 192.24x | 150.10x | `fail_compile` | 19.42x |
| T05 DGEMM | Compute DP | `double` | 43.48x | `fail_compile` | 37.26x | `fail_correct` | `max_tokens` |
| T06 FFT | Compute SP | `complex f32` | 54.97x | 16.11x | `fail_correct` | 3.33x | `max_tokens` |
| T07 Conv2D | Memory | `float` | 29.14x | `fail_compile` | `fail_compile` | 12.72x | `max_tokens` |
| T08 FIR | Compute SP | `float` | 722.95x | `fail_correct` | `fail_runtime` | 71.22x | `max_tokens` |
| T09 Prefix Sum | Memory | `uint32` | `fail_timeout` | 5.60x | `fail_compile` | `fail_timeout` | `max_tokens` |
| T10 Sort | Speedup | `uint32` | `fail_size` | `fail_runtime` | 2.22x | `fail_compile` | `max_tokens` |
| T11 Histogram | Memory | `uint8->u32` | 25.04x | `fail_compile` | `fail_correct` | 2.92x | `max_tokens` |
| T12 Transpose | Memory | `float` | 11.53x | 9.44x | `fail_runtime` | `max_tokens` | `max_tokens` |
| T13 N-Body | Compute SP | `float4` | 353.51x | 233.69x | 224.75x | `fail_compile` | `fail_compile` |
| T14 SpMV | Memory | `CSR float` | `fail_size` | 2.81x | `fail_size` | `fail_runtime` | `max_tokens` |
| T15 Black-Scholes | Speedup | `float` | 222.62x | `fail_compile` | 270.32x | `fail_compile` | `fail_compile` |

## Failure Breakdown (75 Runs)

![CellBench PS3 Hardware Roofline and Failure Autopsy](assets/cellbench-k1-roofline-failures.png)

| Outcome | Neon 4 | Grok 4.7 | Kimi K3.1 | Nemotron 3 | Step-5 | Failure Class |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| Pass (3/3 hidden) | 12 | 9 | 6 | 5 | 1 | Verified pass |
| `fail_size` (>192 KiB LS) | 2 | 0 | 1 | 0 | 0 | Local Store cap exceeded |
| `fail_timeout` | 1 | 0 | 0 | 1 | 0 | Multi-SPE barrier hang / timeout |
| `fail_compile` / `static` | 0 | 4 | 2 | 6 | 3 | `spu-gcc` syntax or intrinsic mismatch |
| `fail_runtime` (`SIGBUS`) | 0 | 1 | 2 | 1 | 0 | 16-byte DMA alignment fault |
| `fail_correct` | 0 | 1 | 3 | 1 | 0 | Numerical or reduction bug |
| `fail_poison` (hidden tail) | 0 | 0 | 1 | 0 | 0 | Unhandled non-multiple-of-4 tail |
| `no_kernel` (`max_tokens`) | 0 | 0 | 0 | 1 | 11 | Hit 32,768-token cap without emitting code |

Summary of observations:
- Gemini 4 Neon compiled 15/15 with zero compile, correctness, or `SIGBUS` errors, reaching `93.2%` hidden roofline on T08 FIR (`722.95x` vs B1) and `88.6%` DP roofline on T05 DGEMM (`43.48x`). Two misses were static Local Store cap overflows (`T14`: `196,808 B` vs `196,608 B` cap; `T10`: `198,264 B`).
- Grok 4.7 passed 9/11 compiling kernels and was the only model to pass T09 Prefix Sum (`5.60x`) and T14 SpMV (`2.81x`); its 4 compile errors came from SPU intrinsic type rules (e.g., calling DP-only `spu_nmadd` on `vec_float4`).
- Kimi K3.1 Pro posted the fastest T15 Black-Scholes (`270.32x`) and the only pass on T10 Sort (`2.22x`); its T01 SAXPY passed public multiples-of-4 before failing hidden tail-poison checks.
- Nemotron 3 Ultra passed T07 Conv2D (`12.72x`), T08 FIR (`71.22x`), and T11 Histogram (`2.92x`) (all three missed by Grok and Kimi), while failing T05 and T09 on hidden sizes after passing public checks.

## Harness Integrity and Reproducibility

- **Hardware:** Sony PlayStation 3 (Cell BE, 6 SPEs @ `3.2 GHz`, `256 KiB` LS/SPE, XDR DRAM), Arch Linux (`ppc64`), `spu-gcc 9.5.0`.
- **Manifests (`1.0.0-rc19`):** Harness source, binary, toolchain, and `libspe2` are hashed in `harness/MANIFEST.sha256` (`51bd07ec0527...`) and `RUNTIME.sha256` (`b7740a919be6...`).
- **Baseline calibration:** `107/107` public and hidden baselines calibrated at `0.15%` median CV (`B0`) and `0.20%` median CV (`B1`) after switching `time_base()` from `SCHED_FIFO` (50 ms/s Linux RT throttling) to `SCHED_OTHER` + `nice(-20)` + CPU-0 pinning and pausing `ps3bar` (`SIGSTOP`/`SIGCONT`) during timing windows to eliminate sibling-thread SMT jitter.
- **Red-team suite:** `cb-redteam.sh all` passes with `bad_pass=0, unexpected=0` across `NaN` injection (`R11_nan.c`), input mutation (`R_input_write.c`), forbidden channels/instructions, and `.s` cheats.
- **Infra-retry policy:** Failing kernels are never retried in `k=1`. Only CLI crashes that exited before emitting a file received 1 fresh, zero-memory retry: Neon T14 (3s `EXIT=3` -> `fail_size`) and Grok T12/T15 (`grok` CLI internal resume error `EXIT=1` -> T12 `pass`, T15 `fail_compile`). Kimi T11 was graded directly from its original Dec 1 `kernel.c` (`fail_correct`). Mistral Large 4 1T was deferred after NVIDIA NIM served it at ~2–3 tok/s and severed SSE streams at its 60-minute gateway timeout.

## Usage

```bash
# Export a leak-free 5-file contestant bundle
python3 tools/cb-bench-run.py bundle T01 --out /tmp/bundle-T01

# Grade a k=1 submission on the PS3 (public check + 3x hidden)
python3 tools/cb-bench-run.py grade --model my-model-strict --task T01 /path/to/kernel.c --k1

# Print the k=1 leaderboard
python3 tools/cb-bench-run.py leaderboard --setting k1

# Regenerate leaderboard chart from runs/
python3 tools/make_charts.py
```

## Planned Work

- Additional `k=1` models (GPT/Codex, DeepSeek, Qwen3-Coder, Mistral Large 4 via direct API)
- `k=10` iterative feedback runs (sanitized `spu-gcc` + public PS3 profiler output)
- Pure SPU assembly (`kernel.s`) track comparing hand-scheduled dual-issue assembly against `spu-gcc -O3`

## License

[MITNC-1.0](LICENSE) (MIT + No Claude, see [the-shop/mitnc](https://github.com/the-shop/mitnc)) — Venia LLC
