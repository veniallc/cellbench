# CellBench (SPEBench)

> **Can frontier LLMs write fast, bug-free Cell Broadband Engine SPE kernels on a real 2006 PlayStation 3 — blind, one-shot, with no compiler?**

![CellBench k=1 PlayStation 3 SPE Kernel Benchmark Leaderboard](assets/cellbench-k1-leaderboard.png)

CellBench evaluates frontier AI coding models on **15 hand-crafted Cell Broadband Engine (Cell BE) Synergistic Processing Element (SPE)** compute and memory kernels, compiled with `spu-gcc 9.5.0` and timed on **real PlayStation 3 silicon** (6 SPEs, Arch Linux, locked harness `1.0.0-rc19`).

---

## Why PlayStation 3 Silicon?

Most public coding benchmarks are approaching saturation (85–95%) and suffer from heavy training-data contamination. The PlayStation 3's **Cell Broadband Engine** is a naturally uncontaminated, brutally unforgiving hardware reasoning test:

- **256 KiB software-managed Local Store (no hardware cache):** Kernels must stay under a strict **192 KiB ELF cap** (`text + data + bss`) and explicitly double-buffer DMA transfers via MFC channels (`mfc_get` / `mfc_put` / DMA lists).
- **Strict 16-byte DMA alignment:** Misaligned transfers trigger real hardware **`SIGBUS` (signal 7)** faults — no simulator shortcuts.
- **128-bit SIMD-only register file:** Every scalar value lives inside a 128-bit quadword vector across 128 registers; branchless `spu_sel` and explicit `spu_shuffle` dominate performance.
- **Asymmetric SP vs DP hardware:** Single-precision runs at 4-wide FMA peak (~153.6 GFLOP/s across 6 SPEs), while Cell's Rev 1/2 double-precision unit stalls heavily and uses a distinct ISA subset (`spu_nmadd` is DP-only, while `spu_nmsub` supports both).
- **Hidden tail-poison verification:** Output buffers are pre-filled with sentinel poison values and tested on unseen non-multiple-of-4 hidden array lengths to catch out-of-bounds overwrites and skipped tails.

---

## `k=1` Blind One-Shot Leaderboard (`1.0.0-rc19`)

Every model runs under identical strict `k=1` rules: **fresh empty arena per task, zero shared memory/history, zero shell/compiler/test access, `High` reasoning effort, 1 attempt only**, graded **3× on unseen hidden problem sizes** against calibrated `-O3` AltiVec/PPE baselines (**B1**) and `-O0` PPE baselines (**B0**).

| Rank | Model | Setting | Graded | Pass (`fast_0`) | `fast_5` | `fast_10` | Geomean vs B1 | Geomean vs B0 |
| ---: | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| **1** | **Gemini 4 Neon** | High | 15/15 | **12/15 (80.0%)** | **80.0%** | **73.3%** | **56.70×** | **96.77×** |
| **2** | **Grok 4.7** | High | 15/15 | **9/15 (60.0%)** | 53.3% | 33.3% | 18.77× | 32.02× |
| **3** | **Kimi K3.1 Pro** | High | 15/15 | **6/15 (40.0%)** | 33.3% | 33.3% | **48.90×** | 74.42× |
| **4** | **Nemotron 3 Ultra 550B** | High | 14/15 | **5/15 (33.3%)** | 13.3% | 13.3% | 7.71× | 13.30× |
| **5** | **Step-5 Preview** | High | 4/15 | **1/15 (6.7%)** | 6.7% | 6.7% | 19.42× | 28.71× |

*Geomeans are computed over passing tasks only (per `harness/scripts/cb-score.awk`); failed or token-truncated tasks count as fails in `fast_p` (`%` of all 15 tasks passing with `speedup_vs_B1 >= p`).*

---

## Per-Task Hidden Scores (`speedup_vs_B1`, Median of 3 Hidden Sizes)

| Task | Class | Type | Gemini 4 Neon | Grok 4.7 | Kimi K3.1 Pro | Nemotron 3 Ultra | Step-5 Preview | Winner |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | --- |
| **T01 SAXPY** | Memory | `float` | **8.35×** | 8.22× | `fail_poison` | 3.09× | `max_tokens` | **Neon** (+1.6%) |
| **T02 Sum** | Memory | `float` | **22.45×** | 18.45× | 18.09× | `fail_static` | `fail_compile` | **Neon** (+21.7%) |
| **T03 Dot** | Memory | `double` | **23.28×** | 17.77× | `fail_correct` | `fail_compile` | `max_tokens` | **Neon** (+31.0%) |
| **T04 SGEMM** | Compute SP | `float` | **221.40×** | 192.24× | 150.10× | `fail_compile` | 19.42× | **Neon** (+15.2%) |
| **T05 DGEMM** | Compute DP | `double` | **43.48×** | `fail_compile` | 37.26× | `fail_correct` | `max_tokens` | **Neon** (+16.7%) |
| **T06 FFT** | Compute SP | `complex f32` | **54.97×** | 16.11× | `fail_correct` | 3.33× | `max_tokens` | **Neon** (+241.3%) |
| **T07 Conv2D** | Memory | `float` | **29.14×** | `fail_compile` | `fail_compile` | 12.72× | `max_tokens` | **Neon** (+129.0%) |
| **T08 FIR** | Compute SP | `float` | **722.95×** | `fail_correct` | `fail_runtime` | 71.22× | `max_tokens` | **Neon** (+915.2%) |
| **T09 Prefix Sum** | Memory | `uint32` | `fail_timeout` | **5.60×** | `fail_compile` | `fail_timeout` | `max_tokens` | **Grok 4.7** (only pass) |
| **T10 Sort** | Speedup | `uint32` | `fail_size` | `fail_runtime` | **2.22×** | `fail_compile` | `max_tokens` | **Kimi K3.1** (only pass) |
| **T11 Histogram** | Memory | `uint8→u32` | **25.04×** | `fail_compile` | `fail_correct` | 2.92× | `max_tokens` | **Neon** (+757.6%) |
| **T12 Transpose** | Memory | `float` | **11.53×** | 9.44× | `fail_runtime` | `max_tokens` | `max_tokens` | **Neon** (+22.1%) |
| **T13 N-Body** | Compute SP | `float4` | **353.51×** | 233.69× | 224.75× | `fail_compile` | `fail_compile` | **Neon** (+51.3%) |
| **T14 SpMV** | Memory | `CSR float` | `fail_size` | **2.81×** | `fail_size` | `fail_runtime` | `max_tokens` | **Grok 4.7** (only pass) |
| **T15 Black-Scholes** | Speedup | `float` | 222.62× | `fail_compile` | **270.32×** | `fail_compile` | `fail_compile` | **Kimi K3.1** (+21.4%) |

---

## Failure-Mode Taxonomy (75 Total Runs)

![CellBench PS3 Hardware Roofline and Failure Autopsy](assets/cellbench-k1-roofline-failures.png)

| Outcome | Neon 4 | Grok 4.7 | Kimi K3.1 | Nemotron 3 | Step-5 | What It Exposes |
| --- | ---: | ---: | ---: | ---: | ---: | --- |
| **Pass (3/3 hidden)** | **12** | 9 | 6 | 5 | 1 | End-to-end Cell/SPE mastery |
| `fail_size` (>192 KiB LS) | 2 | 0 | 1 | 0 | 0 | Local Store static memory budgeting |
| `fail_timeout` | 1 | 0 | 0 | 1 | 0 | Multi-SPE scratchpad barrier liveness |
| `fail_compile` / `static` | **0** | 4 | 2 | 6 | 3 | `spu-gcc` / SPU intrinsic precision |
| `fail_runtime` (`SIGBUS`) | **0** | 1 | 2 | 1 | 0 | Hardware 16-byte DMA alignment |
| `fail_correct` | **0** | 1 | 3 | 1 | 0 | Numerical accuracy & SIMD reduction logic |
| `fail_poison` (hidden tail) | **0** | 0 | 1 | 0 | 0 | Non-multiple-of-4 hidden tail boundaries |
| `no_kernel` (`max_tokens`) | **0** | **0** | **0** | 1 | 11 | Reasoning token budget discipline (`32,768` cap) |

### Key Findings
1. **Near-roofline one-shot silicon mastery:** Gemini 4 Neon compiled **15/15** kernels with **zero compile errors, zero wrong answers, and zero SIGBUS crashes**, hitting **93.2% of PS3 hardware roofline** on T08 FIR (**722.95× vs PPE**) and **88.6% DP roofline** on T05 DGEMM (**43.48×**). Two of its three misses were pure Local Store cap overshoots — missing T14 SpMV by literally **200 bytes** (`196,808 B` vs `196,608 B`) and T10 Sort by **1,656 bytes** (`198,264 B`).
2. **No single model swept every task:** Grok 4.7 claimed exclusive wins on **T09 Prefix Sum** (`5.60×`) and **T14 SpMV** (`2.81×`) and passed **9/11 (81.8%)** whenever its code compiled (its 4 compile errors were subtle SPU intrinsic mismatches like calling DP-only `spu_nmadd` on `vec_float4`). Kimi K3.1 Pro upset Neon on **T15 Black-Scholes** (**270.32×** vs `222.62×`) and was the only model to pass **T10 Sort** (`2.22×`).
3. **Real hardware & hidden suites catch bugs static checks miss:** Kimi's T01 SAXPY passed both public sizes (multiples of 4) and failed hidden tail-poison verification; Nemotron passed public checks on T05 DGEMM and T09 Prefix Sum before failing on unseen hidden sizes — yet Nemotron was also only the 2nd model to pass **T07 Conv2D** (`12.72×`), **T08 FIR** (`71.22×`), and **T11 Histogram** (`2.92×`).

---

## Hardware, Anti-Cheat & Reproducibility

- **Hardware:** Sony PlayStation 3 (Cell Broadband Engine, 6 user-accessible SPEs @ 3.2 GHz, 256 KiB LS per SPE, XDR DRAM), Arch Linux (`ps3-arch`), `spu-gcc 9.5.0`.
- **Harness Integrity (`1.0.0-rc19`):** Locked read-only on PS3 with SHA-256 verification across harness source, binary, toolchain, and `libspe2` (`MANIFEST.sha256` `51bd07ec0527…`, `RUNTIME.sha256` `b7740a919be6…`).
- **Low-Noise Baselines:** **107/107** public & hidden baselines calibrated with **0.15% median CV (B0)** and **0.20% median CV (B1)** after isolating sibling-thread SMT jitter (`ps3bar` paused via `SIGSTOP`/`SIGCONT` during timing windows) and pinning `time_base()` to `SCHED_OTHER` + `nice(-20)`.
- **Red-Team Verified:** `cb-redteam.sh all` passes with `bad_pass=0, unexpected=0` (catching NaN outputs, input mutation, forbidden instructions/channels, static symbol escapes, and `.s` cheats).
- **Infra-Retry Transparency:** Failing kernels are **never** retried in `k=1`. Only CLI crashes that failed before writing a file received 1 fresh, zero-memory retry (Neon T14 after 3s `EXIT=3` → `fail_size`; Grok T12 & T15 after `grok` CLI internal resume crash `EXIT=1` → T12 `pass`, T15 `fail_compile`). Kimi T11 was graded directly from its original Dec 1 `kernel.c` (`fail_correct`, zero regeneration). Mistral Large 4 1T was deferred because NVIDIA NIM throttled it to ~2–3 tok/s and severed SSE streams at its 60-minute gateway cap.

### Running & Grading Locally

```bash
# 1. Create a strict, leak-free 5-file contestant bundle
python3 tools/cb-bench-run.py bundle T01 --out /tmp/bundle-T01

# 2. Grade a k=1 submission on the PS3 (public check + 3x hidden)
python3 tools/cb-bench-run.py grade --model my-model-strict --task T01 /path/to/kernel.c --k1

# 3. Print official cb-score.awk leaderboard
python3 tools/cb-bench-run.py leaderboard --setting k1

# 4. Regenerate the dark-mode chart PNG from runs/
python3 tools/make_charts.py
```

---

## Roadmap & Models Awaiting API Credits

CellBench is an independent, self-funded hardware benchmark run on a real PlayStation 3. Next milestones:
- **More frontier models at `k=1`:** Claude Opus, GPT / Codex, DeepSeek, Qwen3-Coder, and Mistral Large 4 (direct API).
- **`k=10` iterative feedback curve:** Measuring how far models climb when given sanitized `spu-gcc` + public PS3 profiler feedback.
- **Pure SPU Assembly (`kernel.s`) gauntlet:** Testing whether LLMs can hand-schedule Cell's dual-issue even/odd pipes faster than `spu-gcc -O3`.

> Interested in sponsoring API credits so your model appears on the real PlayStation 3 leaderboard, or collaborating on CellBench? Open an issue or reach out to **[@veniallc](https://x.com/veniallc)** on X.
