#!/usr/bin/env python3
"""Generate dark-mode publication charts for CellBench k=1 directly from runs/."""
from __future__ import annotations

import html
import json
import math
import subprocess
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
RUNS = REPO / "runs"
ASSETS = REPO / "assets"

MODELS = [
    ("gemini-4-neon-high-strict", "Gemini 4 Neon", "High", "#38bdf8"),
    ("grok-4.7-high-strict", "Grok 4.7", "High", "#a78bfa"),
    ("kimi-k3.1-pro-strict", "Kimi K3.1 Pro", "High", "#fbbf24"),
    ("nemotron-3-ultra-550b-a55b-strict", "Nemotron 3 Ultra", "550B · High", "#84cc16"),
    ("step-5-preview-strict", "Step-5 Preview", "High", "#fb7185"),
]

TASKS = [
    ("T01", "SAXPY"),
    ("T02", "Sum"),
    ("T03", "Dot"),
    ("T04", "SGEMM"),
    ("T05", "DGEMM"),
    ("T06", "FFT"),
    ("T07", "Conv2D"),
    ("T08", "FIR"),
    ("T09", "Prefix Sum"),
    ("T10", "Sort"),
    ("T11", "Histogram"),
    ("T12", "Transpose"),
    ("T13", "N-Body"),
    ("T14", "SpMV"),
    ("T15", "Black-Scholes"),
]


def load_cell(slug: str, task: str) -> dict:
    tdir = RUNS / slug / task
    fin_p = tdir / "final_k1" / "final.json"
    meta_p = tdir / "attempt_01" / "meta.json"
    if not fin_p.exists():
        return {"pass": False, "code": "TOK", "b1": 0.0, "b0": 0.0, "roof": 0.0}
    fin = json.loads(fin_p.read_text())
    meta = json.loads(meta_p.read_text()) if meta_p.exists() else {}
    fst = fin.get("status", "")
    pst = meta.get("status", "")
    if fst == "pass":
        return {
            "pass": True,
            "code": "PASS",
            "b1": float(fin.get("median_speedup_b1") or 0.0),
            "b0": float(fin.get("median_speedup_b0") or 0.0),
            "roof": float(fin.get("median_roofline_pct") or 0.0),
        }
    st = fst if fst not in ("", "fail_public") else pst
    code_map = {
        "fail_size": "SIZE",
        "fail_compile": "COMP",
        "fail_static": "COMP",
        "fail_runtime": "BUS",
        "fail_correct": "CORR",
        "fail_timeout": "TIME",
        "fail_poison": "POIS",
    }
    return {"pass": False, "code": code_map.get(st, "FAIL"), "b1": 0.0, "b0": 0.0, "roof": 0.0}


def fmt_speed(v: float) -> str:
    if v >= 100:
        return f"{v:.0f}x"
    if v >= 10:
        return f"{v:.1f}x"
    return f"{v:.2f}x"


def geomean(vals: list[float]) -> float:
    pos = [v for v in vals if v > 0]
    if not pos:
        return 0.0
    return math.exp(sum(math.log(v) for v in pos) / len(pos))


def build_svg() -> str:
    W, H = 1600, 940
    # Collect data
    grid: dict[tuple[str, str], dict] = {}
    stats: list[dict] = []
    for slug, name, sub, color in MODELS:
        passes = 0
        b1s: list[float] = []
        b0s: list[float] = []
        fast5 = 0
        fast10 = 0
        for tid, _ in TASKS:
            c = load_cell(slug, tid)
            grid[(slug, tid)] = c
            if c["pass"]:
                passes += 1
                b1s.append(c["b1"])
                b0s.append(c["b0"])
                if c["b1"] >= 5.0:
                    fast5 += 1
                if c["b1"] >= 10.0:
                    fast10 += 1
        stats.append(
            {
                "slug": slug,
                "name": name,
                "sub": sub,
                "color": color,
                "passes": passes,
                "pct": 100.0 * passes / 15.0,
                "gm_b1": geomean(b1s),
                "gm_b0": geomean(b0s),
                "fast5": 100.0 * fast5 / 15.0,
                "fast10": 100.0 * fast10 / 15.0,
            }
        )

    # Best b1 per task
    winners: dict[str, str] = {}
    for tid, _ in TASKS:
        best_slug = ""
        best_v = 0.0
        for slug, *_ in MODELS:
            c = grid[(slug, tid)]
            if c["pass"] and c["b1"] > best_v:
                best_v = c["b1"]
                best_slug = slug
        winners[tid] = best_slug

    parts: list[str] = []
    parts.append(
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">'
    )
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

    # Background
    parts.append(f'<rect width="{W}" height="{H}" fill="url(#bgGrad)"/>')

    # Header
    parts.append(
        '<text x="48" y="64" fill="#f8fafc" font-size="34" font-weight="800" letter-spacing="-0.5">'
        'CellBench v1.0 · PlayStation 3 SPE Kernel Benchmark</text>'
    )
    parts.append(
        '<rect x="1324" y="34" width="228" height="36" rx="18" fill="#1e293b" stroke="#38bdf8" stroke-opacity="0.55"/>'
    )
    parts.append(
        '<text x="1438" y="57" text-anchor="middle" fill="#38bdf8" font-size="14" font-weight="700" class="mono">'
        'k=1 BLIND ONE-SHOT</text>'
    )
    parts.append(
        '<text x="48" y="96" fill="#94a3b8" font-size="16" font-weight="500">'
        '5 Frontier LLMs · 15 Cell Broadband Engine Tasks · Real 2006 PS3 Hardware (6 SPEs · spu-gcc 9.5.0 · 192 KiB Local Store Cap · Harness 1.0.0-rc19)</text>'
    )

    # LEFT PANEL: Ranked Pass Rate + Geomean Cards
    lx, ly, lw, lh = 48, 124, 710, 690
    parts.append(
        f'<rect x="{lx}" y="{ly}" width="{lw}" height="{lh}" rx="16" fill="#0f172a" stroke="#1e293b" stroke-width="1.5"/>'
    )
    parts.append(
        f'<text x="{lx+28}" y="{ly+40}" fill="#e2e8f0" font-size="19" font-weight="700">One-Shot Pass Rate &amp; Speedup vs Optimized PPE (B1)</text>'
    )
    parts.append(
        f'<text x="{lx+28}" y="{ly+64}" fill="#64748b" font-size="13">Blind attempt 1 (no compiler, no PS3 feedback) · Graded 3x on unseen hidden sizes</text>'
    )

    # Vertical gridlines for bar chart
    bar_x = lx + 28
    bar_w_max = 500
    for pct in (0, 20, 40, 60, 80, 100):
        gx = bar_x + int(bar_w_max * pct / 100.0)
        parts.append(
            f'<line x1="{gx}" y1="{ly+88}" x2="{gx}" y2="{ly+548}" stroke="#1e293b" stroke-dasharray="4 4"/>'
        )
        parts.append(
            f'<text x="{gx}" y="{ly+568}" text-anchor="middle" fill="#64748b" font-size="12" class="mono">{pct}%</text>'
        )

    row_y0 = ly + 112
    row_step = 88
    for idx, s in enumerate(stats):
        ry = row_y0 + idx * row_step
        # Model title + rank
        parts.append(
            f'<text x="{bar_x}" y="{ry}" fill="#f8fafc" font-size="18" font-weight="700">'
            f'#{idx+1}  {html.escape(s["name"])}</text>'
        )
        parts.append(
            f'<text x="{bar_x + 232}" y="{ry}" fill="#64748b" font-size="13" font-weight="600">{html.escape(s["sub"])}</text>'
        )
        # Geomean pill on right of card
        pill_x = lx + lw - 156
        parts.append(
            f'<rect x="{pill_x}" y="{ry - 16}" width="132" height="50" rx="10" fill="#131c31" stroke="{s["color"]}" stroke-opacity="0.45"/>'
        )
        parts.append(
            f'<text x="{pill_x + 66}" y="{ry + 6}" text-anchor="middle" fill="{s["color"]}" font-size="18" font-weight="800" class="mono">{s["gm_b1"]:.2f}x</text>'
        )
        parts.append(
            f'<text x="{pill_x + 66}" y="{ry + 24}" text-anchor="middle" fill="#94a3b8" font-size="11">geomean vs B1</text>'
        )

        # Bar track
        by = ry + 12
        bh = 26
        parts.append(
            f'<rect x="{bar_x}" y="{by}" width="{bar_w_max}" height="{bh}" rx="6" fill="#1e293b"/>'
        )
        fill_w = max(8, int(bar_w_max * s["pct"] / 100.0))
        parts.append(
            f'<rect x="{bar_x}" y="{by}" width="{fill_w}" height="{bh}" rx="6" fill="{s["color"]}"/>'
        )
        # Label inside or right of bar
        lbl = f'{s["passes"]}/15  ({s["pct"]:.1f}%)'
        if fill_w >= 145:
            parts.append(
                f'<text x="{bar_x + fill_w - 10}" y="{by + 18}" text-anchor="end" fill="#090d16" font-size="13" font-weight="800" class="mono">{lbl}</text>'
            )
        else:
            parts.append(
                f'<text x="{bar_x + fill_w + 10}" y="{by + 18}" fill="#e2e8f0" font-size="13" font-weight="700" class="mono">{lbl}</text>'
            )

    # Key findings box inside bottom of left panel
    ky = ly + 586
    parts.append(
        f'<rect x="{lx+20}" y="{ky}" width="{lw-40}" height="86" rx="10" fill="#131c31" stroke="#24314a"/>'
    )
    parts.append(
        f'<text x="{lx+36}" y="{ky+26}" fill="#38bdf8" font-size="13" font-weight="700">STANDOUT REAL-SILICON FINDINGS</text>'
    )
    parts.append(
        f'<text x="{lx+36}" y="{ky+48}" fill="#cbd5e1" font-size="13">'
        '• Gemini 4 Neon hit 723x vs PPE (93.2% roofline) on FIR with 0 compile/logic bugs; missed T14 by 200 B.</text>'
    )
    parts.append(
        f'<text x="{lx+36}" y="{ky+69}" fill="#cbd5e1" font-size="13">'
        '• Grok swept T09 &amp; T14; Kimi won Black-Scholes (270.3x) &amp; Sort; Nemotron passed T07/T08/T11.</text>'
    )

    # RIGHT PANEL: 15-Task Heatmap Matrix
    rx, ry0, rw, rh = 782, 124, 770, 690
    parts.append(
        f'<rect x="{rx}" y="{ry0}" width="{rw}" height="{rh}" rx="16" fill="#0f172a" stroke="#1e293b" stroke-width="1.5"/>'
    )
    parts.append(
        f'<text x="{rx+24}" y="{ry0+40}" fill="#e2e8f0" font-size="19" font-weight="700">Per-Task Matrix (T01–T15 · Hidden Median vs B1)</text>'
    )
    parts.append(
        f'<text x="{rx+24}" y="{ry0+64}" fill="#64748b" font-size="13">Highlighted = task winner · Failure codes: SIZE (&gt;192K), COMP, BUS (SIGBUS), CORR, TIME, POIS, TOK</text>'
    )

    col_names = ["Neon", "Grok", "Kimi", "Nemo", "Step5"]
    col_colors = [m[3] for m in MODELS]
    col_x0 = rx + 218
    col_w = 104
    col_gap = 4

    for ci, (cname, ccol) in enumerate(zip(col_names, col_colors)):
        cx = col_x0 + ci * (col_w + col_gap) + col_w // 2
        parts.append(
            f'<text x="{cx}" y="{ry0+94}" text-anchor="middle" fill="{ccol}" font-size="14" font-weight="800">{cname}</text>'
        )

    fail_style = {
        "SIZE": ("#3b2509", "#f59e0b"),
        "COMP": ("#2b1620", "#f43f5e"),
        "BUS": ("#331526", "#fb7185"),
        "CORR": ("#2e1a12", "#fb923c"),
        "TIME": ("#281b3d", "#c084fc"),
        "POIS": ("#361919", "#ef4444"),
        "TOK": ("#172033", "#64748b"),
    }

    tr_y0 = ry0 + 108
    tr_h = 37
    for ti, (tid, tname) in enumerate(TASKS):
        y = tr_y0 + ti * tr_h
        if ti % 2 == 0:
            parts.append(
                f'<rect x="{rx+14}" y="{y-2}" width="{rw-28}" height="{tr_h-2}" rx="6" fill="#131c2e" fill-opacity="0.55"/>'
            )
        parts.append(
            f'<text x="{rx+24}" y="{y+21}" fill="#94a3b8" font-size="13" font-weight="700" class="mono">{tid}</text>'
        )
        parts.append(
            f'<text x="{rx+66}" y="{y+21}" fill="#e2e8f0" font-size="13.5" font-weight="600">{html.escape(tname)}</text>'
        )
        for ci, (slug, _, _, mcol) in enumerate(MODELS):
            c = grid[(slug, tid)]
            cx = col_x0 + ci * (col_w + col_gap)
            is_win = winners[tid] == slug and c["pass"]
            if c["pass"]:
                bg = "#10322b" if not is_win else "#143d4f"
                stroke = "#34d399" if not is_win else mcol
                sw = "1.0" if not is_win else "2.0"
                txt_col = "#6ee7b7" if not is_win else "#f8fafc"
                lbl = fmt_speed(c["b1"])
                parts.append(
                    f'<rect x="{cx}" y="{y+2}" width="{col_w-4}" height="{tr_h-9}" rx="6" fill="{bg}" stroke="{stroke}" stroke-width="{sw}"/>'
                )
                parts.append(
                    f'<text x="{cx + (col_w-4)//2}" y="{y+21}" text-anchor="middle" fill="{txt_col}" font-size="13" font-weight="800" class="mono">{lbl}</text>'
                )
            else:
                bg, txt_col = fail_style.get(c["code"], ("#1e293b", "#94a3b8"))
                parts.append(
                    f'<rect x="{cx}" y="{y+2}" width="{col_w-4}" height="{tr_h-9}" rx="6" fill="{bg}"/>'
                )
                parts.append(
                    f'<text x="{cx + (col_w-4)//2}" y="{y+21}" text-anchor="middle" fill="{txt_col}" font-size="11.5" font-weight="700" class="mono">{c["code"]}</text>'
                )

    # Bottom footer strip
    fy = 838
    parts.append(
        f'<rect x="48" y="{fy}" width="{W-96}" height="68" rx="14" fill="#0f172a" stroke="#1e293b" stroke-width="1.5"/>'
    )
    chips = [
        ("PEAK SPEEDUP", "722.95x vs PPE (93.2% Roofline)", "#38bdf8", 76),
        ("BASELINE NOISE", "0.15% Median CV (107/107 Calibrated)", "#34d399", 470),
        ("SILICON & CONTACT", "PS3 6x SPE · github.com/veniallc/cellbench", "#a78bfa", 910),
    ]
    for title, val, col, cx in chips:
        parts.append(
            f'<text x="{cx}" y="{fy+25}" fill="#64748b" font-size="11" font-weight="700" letter-spacing="0.8">{html.escape(title)}</text>'
        )
        parts.append(
            f'<text x="{cx}" y="{fy+49}" fill="{col}" font-size="15.5" font-weight="700" class="mono">{html.escape(val)}</text>'
        )

    parts.append("</svg>")
    return "\n".join(parts) + "\n"


def main() -> None:
    ASSETS.mkdir(parents=True, exist_ok=True)
    svg_path = ASSETS / "cellbench-k1-leaderboard.svg"
    png_path = ASSETS / "cellbench-k1-leaderboard.png"
    svg_path.write_text(build_svg(), encoding="utf-8")
    subprocess.run(
        ["rsvg-convert", "-z", "2", "-o", str(png_path), str(svg_path)],
        check=True,
    )
    print(f"wrote {svg_path} and {png_path} ({png_path.stat().st_size} bytes)")


if __name__ == "__main__":
    main()
