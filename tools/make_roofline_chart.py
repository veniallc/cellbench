#!/usr/bin/env python3
"""Generate dark-mode PS3 Hardware Roofline & Failure Autopsy card from runs/."""
from __future__ import annotations

import html
import json
import subprocess
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
RUNS = REPO / "runs"
ASSETS = REPO / "assets"

MODELS = [
    ("gemini-4-neon-high-strict", "Gemini 4 Neon", "#38bdf8"),
    ("grok-4.7-high-strict", "Grok 4.7", "#a78bfa"),
    ("kimi-k3.1-pro-strict", "Kimi K3.1 Pro", "#fbbf24"),
    ("nemotron-3-ultra-550b-a55b-strict", "Nemotron 3 Ultra", "#84cc16"),
    ("step-5-preview-strict", "Step-5 Preview", "#fb7185"),
]

ROOF_TASKS = [
    ("T08", "T08 FIR (SP)"),
    ("T05", "T05 DGEMM (DP)"),
    ("T03", "T03 Dot (Mem)"),
    ("T04", "T04 SGEMM (SP)"),
    ("T02", "T02 Sum (Mem)"),
    ("T01", "T01 SAXPY (Mem)"),
    ("T07", "T07 Conv2D (Mem)"),
    ("T13", "T13 N-Body (SP)"),
    ("T12", "T12 Transpose"),
    ("T06", "T06 FFT (SP)"),
]


def load_task(slug: str, task: str) -> tuple[str, float]:
    tdir = RUNS / slug / task
    fin_p = tdir / "final_k1" / "final.json"
    meta_p = tdir / "attempt_01" / "meta.json"
    if not fin_p.exists():
        return "max_tokens", 0.0
    fin = json.loads(fin_p.read_text())
    meta = json.loads(meta_p.read_text()) if meta_p.exists() else {}
    if fin.get("status") == "pass":
        return "pass", float(fin.get("median_roofline_pct") or 0.0)
    fst = fin.get("status", "")
    pst = meta.get("status", "")
    st = fst if fst not in ("", "fail_public") else pst
    return st, 0.0


def build_svg() -> str:
    W, H = 1600, 940

    # Tally failures across all 75 runs
    counts = {
        "pass": 0,
        "compile": 0,
        "max_tokens": 0,
        "correct": 0,
        "sigbus": 0,
        "size": 0,
        "timeout": 0,
        "poison": 0,
    }
    roof_data: dict[tuple[str, str], float] = {}
    for slug, _, _ in MODELS:
        for i in range(1, 16):
            tid = f"T{i:02d}"
            st, rf = load_task(slug, tid)
            roof_data[(slug, tid)] = rf
            if st == "pass":
                counts["pass"] += 1
            elif st in ("fail_compile", "fail_static"):
                counts["compile"] += 1
            elif st == "max_tokens":
                counts["max_tokens"] += 1
            elif st == "fail_correct":
                counts["correct"] += 1
            elif st == "fail_runtime":
                counts["sigbus"] += 1
            elif st == "fail_size":
                counts["size"] += 1
            elif st == "fail_timeout":
                counts["timeout"] += 1
            elif st == "fail_poison":
                counts["poison"] += 1

    parts: list[str] = []
    parts.append(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">')
    parts.append(
        """<defs>
  <linearGradient id="bgGrad" x1="0" y1="0" x2="1" y2="1">
    <stop offset="0%" stop-color="#090d16"/>
    <stop offset="100%" stop-color="#111827"/>
  </linearGradient>
  <style>
    text { font-family: "Inter", "DejaVu Sans", "Liberation Sans", sans-serif; }
    .mono { font-family: "JetBrains Mono", "DejaVu Sans Mono", monospace; }
  </style>
</defs>"""
    )
    parts.append(f'<rect width="{W}" height="{H}" fill="url(#bgGrad)"/>')

    # Header
    parts.append(
        '<text x="48" y="64" fill="#f8fafc" font-size="34" font-weight="800" letter-spacing="-0.5">'
        'CellBench v1.0 · PS3 Hardware Roofline &amp; Failure Autopsy</text>'
    )
    parts.append(
        '<rect x="1316" y="34" width="236" height="36" rx="18" fill="#1e293b" stroke="#a78bfa" stroke-opacity="0.55"/>'
    )
    parts.append(
        '<text x="1434" y="57" text-anchor="middle" fill="#a78bfa" font-size="14" font-weight="700" class="mono">'
        '75 REAL-SILICON RUNS</text>'
    )
    parts.append(
        '<text x="48" y="96" fill="#94a3b8" font-size="16" font-weight="500">'
        'How close blind one-shot LLMs get to theoretical 2006 PlayStation 3 silicon limits — and the exact hardware traps that kill failing kernels</text>'
    )

    # LEFT PANEL: Roofline Utilization (%)
    lx, ly, lw, lh = 48, 124, 830, 690
    parts.append(
        f'<rect x="{lx}" y="{ly}" width="{lw}" height="{lh}" rx="16" fill="#0f172a" stroke="#1e293b" stroke-width="1.5"/>'
    )
    parts.append(
        f'<text x="{lx+28}" y="{ly+40}" fill="#e2e8f0" font-size="19" font-weight="700">PS3 Hardware Roofline Utilization (%) · Passing Kernels</text>'
    )
    parts.append(
        f'<text x="{lx+28}" y="{ly+64}" fill="#64748b" font-size="13">Fraction of theoretical 6-SPE compute FLOP/s or XDR DRAM bandwidth reached on unseen hidden sizes</text>'
    )

    # Legend
    leg_x = lx + 28
    leg_y = ly + 92
    for name, col, dx in [
        ("Neon 4", "#38bdf8", 0),
        ("Grok 4.7", "#a78bfa", 120),
        ("Kimi K3.1", "#fbbf24", 245),
        ("Nemotron 3", "#84cc16", 380),
        ("Step-5", "#fb7185", 525),
    ]:
        parts.append(f'<rect x="{leg_x+dx}" y="{leg_y-11}" width="12" height="12" rx="3" fill="{col}"/>')
        parts.append(f'<text x="{leg_x+dx+18}" y="{leg_y}" fill="#cbd5e1" font-size="13" font-weight="600">{name}</text>')

    bar_x = lx + 186
    bar_w_max = 560
    y0 = ly + 122
    step = 54
    for pct in (0, 25, 50, 75, 100):
        gx = bar_x + int(bar_w_max * pct / 100.0)
        parts.append(f'<line x1="{gx}" y1="{y0-8}" x2="{gx}" y2="{y0 + len(ROOF_TASKS)*step - 10}" stroke="#1e293b" stroke-dasharray="4 4"/>')
        parts.append(f'<text x="{gx}" y="{y0 + len(ROOF_TASKS)*step + 10}" text-anchor="middle" fill="#64748b" font-size="12" class="mono">{pct}%</text>')

    for idx, (tid, tlabel) in enumerate(ROOF_TASKS):
        ty = y0 + idx * step
        if idx % 2 == 0:
            parts.append(f'<rect x="{lx+16}" y="{ty-6}" width="{lw-32}" height="{step-4}" rx="6" fill="#131c2e" fill-opacity="0.5"/>')
        parts.append(f'<text x="{lx+28}" y="{ty+22}" fill="#e2e8f0" font-size="13.5" font-weight="700">{html.escape(tlabel)}</text>')
        # Draw passing models stacked tightly as slim bars
        passing = [(name, col, roof_data[(slug, tid)]) for slug, name, col in MODELS if roof_data[(slug, tid)] > 0]
        passing.sort(key=lambda x: -x[2])
        n_p = len(passing)
        bh = 10 if n_p >= 3 else (14 if n_p == 2 else 18)
        gap = 2
        total_h = n_p * bh + max(0, n_p - 1) * gap
        sy = ty + (step - 12 - total_h) // 2 + 2
        for pi, (mname, col, rf) in enumerate(passing):
            by = sy + pi * (bh + gap)
            fw = max(6, int(bar_w_max * min(rf, 100.0) / 100.0))
            parts.append(f'<rect x="{bar_x}" y="{by}" width="{fw}" height="{bh}" rx="3" fill="{col}"/>')
            if pi == 0:
                parts.append(
                    f'<text x="{bar_x + fw + 8}" y="{by + bh - 1}" fill="{col}" font-size="12.5" font-weight="800" class="mono">{rf:.1f}%</text>'
                )

    # RIGHT PANEL: Failure Autopsy across 75 runs
    rx, ry0, rw, rh = 902, 124, 650, 690
    parts.append(
        f'<rect x="{rx}" y="{ry0}" width="{rw}" height="{rh}" rx="16" fill="#0f172a" stroke="#1e293b" stroke-width="1.5"/>'
    )
    parts.append(
        f'<text x="{rx+26}" y="{ry0+40}" fill="#e2e8f0" font-size="19" font-weight="700">Where 42 Failing Runs Died (Out of 75 Total)</text>'
    )
    parts.append(
        f'<text x="{rx+26}" y="{ry0+64}" fill="#64748b" font-size="13">33 passed all 3 hidden sizes · 42 failed on real Cell/SPE hardware &amp; budget constraints</text>'
    )

    fail_rows = [
        ("SPU Compile / Static Reject", counts["compile"], "#f43f5e", "e.g. Grok calling DP-only spu_nmadd on vec_float4; Nemotron inventing spu_st"),
        ("32K Reasoning Cap Exceeded", counts["max_tokens"], "#64748b", "Step-5 (11/15) & Nemotron T12 burned 32,768 tokens without writing kernel.c"),
        ("Wrong Output (fail_correct)", counts["correct"], "#fb923c", "Kimi T11 4-lane reduction overflow; Nemotron T05 passed public, failed hidden"),
        ("Hardware SIGBUS (Signal 7)", counts["sigbus"], "#fb7185", "Misaligned <16B MFC DMA transfers on real PS3 silicon (Grok T10, Kimi T08/12, Nemo T14)"),
        ("192 KiB Local Store Cap", counts["size"], "#f59e0b", "Neon missed T14 SpMV by literally 200 bytes (196,808 B) & T10 by 1.6 KiB"),
        ("Multi-SPE Barrier Timeout", counts["timeout"], "#c084fc", "Neon T09 & Nemotron T09 (passed public, hung on hidden rep 2)"),
        ("Hidden Tail-Poison Catch", counts["poison"], "#ef4444", "Kimi T01 SAXPY passed public multiples-of-4, caught on unseen hidden tail"),
    ]

    fy0 = ry0 + 96
    fstep = 79
    max_c = 16
    fbar_w = 590
    for idx, (label, cnt, col, desc) in enumerate(fail_rows):
        y = fy0 + idx * fstep
        parts.append(f'<text x="{rx+26}" y="{y+14}" fill="#f8fafc" font-size="15" font-weight="700">{html.escape(label)}</text>')
        parts.append(
            f'<text x="{rx+rw-26}" y="{y+14}" text-anchor="end" fill="{col}" font-size="16" font-weight="800" class="mono">{cnt} / 75</text>'
        )
        # bar
        parts.append(f'<rect x="{rx+26}" y="{y+24}" width="{fbar_w}" height="14" rx="4" fill="#1e293b"/>')
        fw = max(10, int(fbar_w * cnt / max_c))
        parts.append(f'<rect x="{rx+26}" y="{y+24}" width="{fw}" height="14" rx="4" fill="{col}"/>')
        parts.append(f'<text x="{rx+26}" y="{y+56}" fill="#94a3b8" font-size="12">{html.escape(desc)}</text>')

    # Footer
    fy = 838
    parts.append(
        f'<rect x="48" y="{fy}" width="{W-96}" height="68" rx="14" fill="#0f172a" stroke="#1e293b" stroke-width="1.5"/>'
    )
    chips = [
        ("BEST SILICON EFFICIENCY", "93.2% SP Roofline (FIR) · 88.6% DP Roofline (DGEMM)", "#38bdf8", 76),
        ("CLOSEST MISS", "200 Bytes Over 192 KiB LS Cap (Neon T14 SpMV)", "#f59e0b", 650),
        ("BENCHMARK", "CellBench v1.0 · github.com/veniallc/cellbench", "#a78bfa", 1120),
    ]
    for title, val, col, cx in chips:
        parts.append(
            f'<text x="{cx}" y="{fy+25}" fill="#64748b" font-size="11" font-weight="700" letter-spacing="0.8">{html.escape(title)}</text>'
        )
        parts.append(
            f'<text x="{cx}" y="{fy+49}" fill="{col}" font-size="14.5" font-weight="700" class="mono">{html.escape(val)}</text>'
        )

    parts.append("</svg>")
    return "\n".join(parts) + "\n"


def main() -> None:
    ASSETS.mkdir(parents=True, exist_ok=True)
    svg_path = ASSETS / "cellbench-k1-roofline-failures.svg"
    png_path = ASSETS / "cellbench-k1-roofline-failures.png"
    svg_path.write_text(build_svg(), encoding="utf-8")
    subprocess.run(["rsvg-convert", "-z", "2", "-o", str(png_path), str(svg_path)], check=True)
    print(f"wrote {png_path} ({png_path.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
