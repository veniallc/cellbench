#!/usr/bin/env python3
"""CellBench manual evaluation runner (v1.0.0-rc19).

Manual / file-based benchmark pipeline so every model (e.g. Grok 4.7 High,
Gemini 4 Neon High) goes through the exact same isolated bundle, sanitized
public feedback loop (k=1 or k=10), 3x hidden final grading, and cb-score.awk
leaderboard. Never invokes any AI CLI or model API.

Commands:
  bundle       Export a leak-free contestant bundle + PROMPT.md for a task
  grade        Grade a .c/.s submission (public check, --k1, or --final 3x hidden)
  leaderboard  Print the cb-score.awk summary and per-task comparison table
"""
from __future__ import annotations

import argparse
import base64
import datetime as dt
import getpass
import glob
import hashlib
import json
import math
import os
import pty
import re
import select
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_RUNS_DIR = REPO_ROOT / "runs"
DEFAULT_BUNDLES_DIR = REPO_ROOT / "bundles"
PASS_FILE = Path.home() / ".config" / "cellbench" / "phone.pass"

TASKS_ORDER = [f"T{i:02d}" for i in range(1, 16)]

# Strict allowlist of files that may ever enter a contestant bundle.
ALLOWED_SHARED_FILES = [
    ("hardware_sheet.md", REPO_ROOT / "agent" / "hardware_sheet.md"),
    ("cb_ctrl.h", REPO_ROOT / "harness" / "include" / "cb_ctrl.h"),
    ("cb_kernel.h", REPO_ROOT / "harness" / "spu" / "include" / "cb_kernel.h"),
    ("cb_dma.h", REPO_ROOT / "harness" / "spu" / "include" / "cb_dma.h"),
]

# Fields allowed in sanitized public feedback JSON shown to a contestant model.
SAFE_TOP_KEYS = {
    "schema",
    "harness_version",
    "task",
    "mode",
    "spe_count",
    "sizes",
    "status",
    "reason",
    "time_ns_median",
    "time_ns_min",
    "time_ns_max",
    "cv_pct",
    "baseline_ns",
    "speedup_vs_B1",
    "speedup_vs_B0",
    "gflops",
    "gbytes_per_s",
    "roofline_pct",
}
SAFE_RUN_KEYS = {"kind", "ns", "pass", "max_err_over_bound", "spe_dec_ticks"}


def die(msg: str, code: int = 1) -> None:
    sys.stderr.write(f"error: {msg}\n")
    sys.exit(code)


def normalize_task(task: str) -> str:
    t = task.strip().upper()
    if re.fullmatch(r"T\d{1,2}", t):
        t = f"T{int(t[1:]):02d}"
    if t not in TASKS_ORDER:
        die(f"unknown task '{task}' (expected T01..T15)")
    return t


def task_dir(task_id: str) -> Path:
    matches = sorted((REPO_ROOT / "tasks").glob(f"{task_id}_*"))
    if not matches:
        die(f"task directory not found for {task_id} under {REPO_ROOT / 'tasks'}")
    return matches[0]


def task_public_count(task_id: str) -> int:
    tj = task_dir(task_id) / "task.json"
    if not tj.is_file():
        return 1
    data = json.loads(tj.read_text(encoding="utf-8"))
    pubs = data.get("public_sizes", [0])
    return max(1, len(pubs))


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def strip_code_fences(text: str) -> str:
    """If pasted from chat with ```c ... ``` fences, extract the code block."""
    s = text.strip()
    m = re.match(r"^```[a-zA-Z0-9_+-]*\s*\n(.*?)\n```\s*$", s, flags=re.DOTALL)
    if m:
        return m.group(1) + "\n"
    return text if text.endswith("\n") else text + "\n"


def sanitize_public_json(raw: dict[str, Any]) -> dict[str, Any]:
    """Strip seeds, cache paths, and internal hashes before showing to model."""
    out: dict[str, Any] = {}
    for k in SAFE_TOP_KEYS:
        if k in raw:
            out[k] = raw[k]
    if "runs" in raw and isinstance(raw["runs"], list):
        clean_runs = []
        for r in raw["runs"]:
            if isinstance(r, dict):
                clean_runs.append({k: r[k] for k in SAFE_RUN_KEYS if k in r})
        out["runs"] = clean_runs
    return out


# ---------------------------------------------------------------------------
# PS3 SSH transport (pure stdlib: supports direct SSH or phone-hop with PTY)
# ---------------------------------------------------------------------------


class PS3Session:
    """Manages an SSH connection to the PS3 (either direct or via phone hop)."""

    def __init__(self) -> None:
        self.direct = os.environ.get("CB_DIRECT_SSH", "").strip()
        self.phone = os.environ.get("CB_PHONE", "user@ps3-hop-host").strip()
        self.ps3_key = os.environ.get("CB_PS3_KEY", "/var/jb/var/mobile/.ssh/id_ed25519").strip()
        self.ps3_port = os.environ.get("CB_PS3_PORT", "8022").strip()
        self.ps3_host = os.environ.get("CB_PS3_HOST", "root@127.0.0.1").strip()
        self._tmpdir: str | None = None
        self._sock: str | None = None
        self._master_pid: int | None = None
        self._master_fd: int | None = None

    def _get_password(self) -> str:
        pw = os.environ.get("CB_PHONE_PASS")
        if pw is not None:
            return pw
        if PASS_FILE.is_file():
            return PASS_FILE.read_text(encoding="utf-8").strip()
        return getpass.getpass(f"SSH password for {self.phone}: ")

    def _ps3_inner_cmd(self) -> str:
        return (
            f"ssh -i {self.ps3_key} -p {self.ps3_port} "
            "-o BatchMode=yes -o StrictHostKeyChecking=yes -o ConnectTimeout=20 "
            "-o ServerAliveInterval=30 -o ServerAliveCountMax=6 "
            f"{self.ps3_host}"
        )

    def __enter__(self) -> "PS3Session":
        if self.direct:
            return self
        self._tmpdir = tempfile.mkdtemp(prefix="cb-ssh-")
        self._sock = os.path.join(self._tmpdir, "cm.sock")
        pw = self._get_password()

        pid, fd = pty.fork()
        if pid == 0:
            os.execvp(
                "ssh",
                [
                    "ssh",
                    "-N",
                    "-o", "ControlMaster=yes",
                    "-o", f"ControlPath={self._sock}",
                    "-o", "ControlPersist=no",
                    "-o", "StrictHostKeyChecking=accept-new",
                    "-o", "ConnectTimeout=20",
                    "-o", "PreferredAuthentications=password",
                    "-o", "PubkeyAuthentication=no",
                    self.phone,
                ],
            )
        self._master_pid = pid
        self._master_fd = fd

        buf = b""
        sent_pw = False
        deadline = time.monotonic() + 30.0
        while time.monotonic() < deadline:
            if not sent_pw:
                r, _, _ = select.select([fd], [], [], 0.2)
                if r:
                    try:
                        chunk = os.read(fd, 4096)
                    except OSError:
                        chunk = b""
                    if chunk:
                        buf += chunk
                        if re.search(rb"password:", buf, re.IGNORECASE):
                            os.write(fd, (pw + "\n").encode("utf-8"))
                            sent_pw = True
            else:
                chk = subprocess.run(
                    ["ssh", "-o", f"ControlPath={self._sock}", "-o", "ControlMaster=no", "-O", "check", self.phone],
                    capture_output=True,
                )
                if chk.returncode == 0:
                    return self
                # Drain PTY to avoid blocking ssh
                r, _, _ = select.select([fd], [], [], 0.1)
                if r:
                    try:
                        os.read(fd, 4096)
                    except OSError:
                        pass
        self.__exit__(None, None, None)
        die("failed to establish SSH control master to phone hop (check CB_PHONE / CB_PHONE_PASS)")
        return self

    def __exit__(self, exc_type: Any, exc: Any, tb: Any) -> None:
        if self._sock:
            subprocess.run(
                ["ssh", "-o", f"ControlPath={self._sock}", "-o", "ControlMaster=no", "-O", "exit", self.phone],
                capture_output=True,
            )
        if self._master_fd is not None:
            try:
                os.close(self._master_fd)
            except OSError:
                pass
            self._master_fd = None
        if self._master_pid is not None:
            try:
                os.waitpid(self._master_pid, os.WNOHANG)
            except ChildProcessError:
                pass
            self._master_pid = None
        if self._tmpdir:
            shutil.rmtree(self._tmpdir, ignore_errors=True)
            self._tmpdir = None
            self._sock = None

    def run_ps3(self, script: str, timeout: int = 960) -> subprocess.CompletedProcess[bytes]:
        blob = base64.b64encode(script.encode("utf-8")).decode("ascii")
        ps3_sh = f"echo {blob} | base64 -d | sh"
        if self.direct:
            cmd = ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=20", self.direct, ps3_sh]
        else:
            remote = f"{self._ps3_inner_cmd()} '{ps3_sh}'"
            cmd = [
                "ssh",
                "-o", f"ControlPath={self._sock}",
                "-o", "ControlMaster=no",
                "-o", "ConnectTimeout=20",
                self.phone,
                remote,
            ]
        return subprocess.run(cmd, capture_output=True, timeout=timeout)

    def push_file(self, data: bytes, remote_path: str) -> None:
        b64 = base64.b64encode(data).decode("ascii")
        remote_dir = os.path.dirname(remote_path)
        script = (
            f"set -eu\n"
            f"mkdir -p '{remote_dir}'\n"
            f"cat << 'CB_EOF' | base64 -d > '{remote_path}'\n"
            f"{b64}\n"
            f"CB_EOF\n"
        )
        res = self.run_ps3(script, timeout=60)
        if res.returncode != 0:
            die(f"failed to upload {remote_path}: {res.stderr.decode('utf-8', 'replace')}")

    def fetch_file(self, remote_path: str) -> bytes | None:
        script = f"[ -f '{remote_path}' ] && base64 '{remote_path}' || exit 44\n"
        res = self.run_ps3(script, timeout=60)
        if res.returncode == 44:
            return None
        if res.returncode != 0:
            die(f"failed to fetch {remote_path}: {res.stderr.decode('utf-8', 'replace')}")
        return base64.b64decode(res.stdout)


# ---------------------------------------------------------------------------
# Subcommand 1: bundle
# ---------------------------------------------------------------------------


def build_prompt_md(task_id: str, files: list[tuple[str, str]]) -> str:
    parts = [
        f"# CellBench Contestant Task: {task_id}\n",
        "You are writing a high-performance Cell Broadband Engine SPU kernel for the PS3 (6 SPEs, Arch Linux, `spu-gcc 9.5.0`, `-O3 -std=gnu11 -Wall`).\n",
        "## Rules\n"
        "- Implement `int cb_kernel(const cb_ctrl_t *c)` in a single C file (`kernel.c`) or SPU assembly file (`kernel.s`). Return `0` on success.\n"
        "- Do **not** define `main`.\n"
        "- Your compiled ELF (`text + data + bss`) must be <= 192 KiB (256 KiB total Local Store including stack and locked harness main).\n"
        "- Do **not** emit `stop`/`stopd` or touch mailbox/decrementer channels (`7`, `28`, `29`, `30`).\n"
        "- Only allowed external library symbols: `memcpy`, `memset`, `memmove`, `memcmp`, `sinf`, `cosf`, `tanf`, `atanf`, `expf`, `logf`, `sqrtf`, `powf`, `fabsf`, `floorf`, `erff`, `lgammaf`, `tgammaf`, `exp`, `log`, `sqrt` (plus GCC compiler helpers).\n"
        "- Your kernel will be verified on random, perturbed, and structured inputs at both public and hidden sizes, then scored by speedup over the PPE baseline (`speedup_vs_B1`).\n"
        "- Return ONLY the complete `kernel.c` (or `kernel.s`) implementation.\n",
    ]
    for name, content in files:
        lang = "c" if name.endswith(".h") else "markdown"
        parts.append(f"## File: `{name}`\n```{lang}\n{content.rstrip()}\n```\n")
    return "\n".join(parts)


def export_one_bundle(task_id: str, out_dir: Path) -> Path:
    tdir = task_dir(task_id)
    task_md = tdir / "task.md"
    if not task_md.is_file():
        die(f"missing {task_md}")

    bundle_files: list[tuple[str, Path]] = [("task.md", task_md)] + list(ALLOWED_SHARED_FILES)
    for name, src in bundle_files:
        if not src.is_file():
            die(f"missing required bundle file: {src}")

    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    loaded: list[tuple[str, str]] = []
    for name, src in bundle_files:
        text = src.read_text(encoding="utf-8")
        (out_dir / name).write_text(text, encoding="utf-8")
        loaded.append((name, text))

    prompt_text = build_prompt_md(task_id, loaded)
    (out_dir / "PROMPT.md").write_text(prompt_text, encoding="utf-8")
    return out_dir


def cmd_bundle(args: argparse.Namespace) -> None:
    tasks = TASKS_ORDER if args.all else [normalize_task(t) for t in args.tasks]
    if not tasks:
        die("specify a task (e.g. T01) or --all")
    base_out = Path(args.out).resolve() if args.out else DEFAULT_BUNDLES_DIR
    for t in tasks:
        dest = base_out if (args.out and len(tasks) == 1) else (base_out / t)
        export_one_bundle(t, dest)
        print(f"[bundle] {t} -> {dest}")
        print(f"         prompt: {dest / 'PROMPT.md'}")
        if args.print_prompt and len(tasks) == 1:
            print("\n" + "=" * 72)
            print((dest / "PROMPT.md").read_text(encoding="utf-8"))


# ---------------------------------------------------------------------------
# Subcommand 2: grade
# ---------------------------------------------------------------------------


def next_attempt_num(task_run_dir: Path) -> int:
    existing = sorted(task_run_dir.glob("attempt_[0-9][0-9]"))
    if not existing:
        return 1
    return int(existing[-1].name.split("_")[1]) + 1


def record_attempt_tsv(
    model_dir: Path,
    model: str,
    task_id: str,
    attempt_num: int,
    status: str,
    speedup_b1: float | None,
    roofline_pct: float | None,
    kernel_sha: str,
) -> None:
    tsv = model_dir / "attempts.tsv"
    if not tsv.exists():
        tsv.write_text(
            "run\ttask\tattempt\tstatus\tspeedup_vs_B1\troofline_pct\tkernel_sha256\ttimestamp\n",
            encoding="utf-8",
        )
    ts = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    sp = f"{speedup_b1:.6f}" if speedup_b1 is not None else ""
    rf = f"{roofline_pct:.4f}" if roofline_pct is not None else ""
    with tsv.open("a", encoding="utf-8") as f:
        f.write(f"{model}\t{task_id}\t{attempt_num}\t{status}\t{sp}\t{rf}\t{kernel_sha}\t{ts}\n")


def format_public_feedback(
    task_id: str,
    attempt_num: int,
    max_attempts: int,
    build_status: str,
    build_log: str,
    pub_results: list[tuple[int, dict[str, Any]]],
    overall_status: str,
    overall_speedup: float | None,
) -> str:
    lines = [
        f"# CellBench Public Feedback — {task_id} (Attempt {attempt_num}/{max_attempts})",
        "",
        f"- **Build / Static Check:** `{build_status}`",
        f"- **Overall Public Status:** `{overall_status}`",
    ]
    if overall_speedup is not None:
        lines.append(f"- **Public Speedup vs B1:** `{overall_speedup:.4f}x`")
    lines.append("")
    lines.append("## Build & Static Check Log (first 4,000 chars)")
    lines.append("```")
    lines.append(build_log[:4000].rstrip() or "(empty)")
    lines.append("```")
    if pub_results:
        lines.append("")
        lines.append("## Public Run Results (sanitized)")
        for idx, res in pub_results:
            lines.append(f"### Public size-index {idx}")
            lines.append("```json")
            lines.append(json.dumps(sanitize_public_json(res), indent=2))
            lines.append("```")
    lines.append("")
    if attempt_num < max_attempts:
        lines.append("Return ONLY the complete improved `kernel.c` (or `kernel.s`) for your next attempt.")
    return "\n".join(lines) + "\n"


def run_public_attempt(
    ps3: PS3Session,
    runs_dir: Path,
    model: str,
    task_id: str,
    kernel_bytes: bytes,
    ext: str,
    max_attempts: int,
) -> tuple[int, str, float | None]:
    model_dir = runs_dir / model
    task_run_dir = model_dir / task_id
    task_run_dir.mkdir(parents=True, exist_ok=True)

    attempt_num = next_attempt_num(task_run_dir)
    if attempt_num > max_attempts:
        die(f"{model}/{task_id} already reached max attempts ({max_attempts}); run --final to grade hidden mode")

    att_dir = task_run_dir / f"attempt_{attempt_num:02d}"
    att_dir.mkdir(parents=True, exist_ok=False)

    # Save exact contestant prompt snapshot for auditability
    tmp_bundle = att_dir / "_bundle_tmp"
    export_one_bundle(task_id, tmp_bundle)
    shutil.move(str(tmp_bundle / "PROMPT.md"), str(att_dir / "prompt.md"))
    shutil.rmtree(tmp_bundle)

    local_kernel = att_dir / f"kernel.{ext}"
    local_kernel.write_bytes(kernel_bytes)
    ksha = sha256_bytes(kernel_bytes)

    safe_model = re.sub(r"[^A-Za-z0-9._-]", "_", model)
    remote_work = f"/opt/cellbench/work/bench/{safe_model}/{task_id}/attempt_{attempt_num:02d}"
    remote_kernel = f"{remote_work}/src/kernel.{ext}"
    ps3.push_file(kernel_bytes, remote_kernel)

    # Build + static check on PS3
    build_res = ps3.run_ps3(
        f"sh /opt/cellbench/bin/cb-build.sh '{remote_kernel}' '{remote_work}'\n",
        timeout=180,
    )
    build_stdout = build_res.stdout.decode("utf-8", "replace")
    build_stderr = build_res.stderr.decode("utf-8", "replace")
    (att_dir / "build.status").write_text(build_stdout + build_stderr, encoding="utf-8")
    raw_log = ps3.fetch_file(f"{remote_work}/build.log") or b""
    build_log = raw_log.decode("utf-8", "replace")
    if not build_log.strip() and build_stderr.strip():
        build_log = build_stderr
    (att_dir / "build.log").write_text(build_log, encoding="utf-8")

    m_st = re.search(r"^status=(\S+)", build_stdout, re.MULTILINE)
    build_status = m_st.group(1) if m_st else ("pass" if build_res.returncode == 0 else "fail_compile")

    pub_results: list[tuple[int, dict[str, Any]]] = []
    if build_res.returncode != 0:
        record_attempt_tsv(model_dir, model, task_id, attempt_num, build_status, None, None, ksha)
        meta = {
            "model": model,
            "task": task_id,
            "attempt": attempt_num,
            "ext": ext,
            "kernel_sha256": ksha,
            "remote_elf": f"{remote_work}/kernel.elf",
            "build_status": build_status,
            "public_pass": False,
            "status": build_status,
            "public_speedup_b1": None,
        }
        (att_dir / "meta.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")
        fb = format_public_feedback(task_id, attempt_num, max_attempts, build_status, build_log, [], build_status, None)
        (att_dir / "feedback.md").write_text(fb, encoding="utf-8")
        print(fb)
        return attempt_num, build_status, None

    # Run every public size index for this task
    npub = task_public_count(task_id)
    all_pass = True
    first_fail = "pass"
    speedups: list[float] = []
    roofs: list[float] = []

    for idx in range(npub):
        remote_out = f"/opt/cellbench/results/bench-{safe_model}-{task_id}-a{attempt_num:02d}-pub-{idx}.json"
        run_res = ps3.run_ps3(
            f"sh /opt/cellbench/bin/cb-run.sh --task {task_id} "
            f"--kernel '{remote_work}/kernel.elf' --mode public --spes 6 "
            f"--size-index {idx} --out '{remote_out}'\n",
            timeout=960,
        )
        raw_json = ps3.fetch_file(remote_out)
        if raw_json:
            (att_dir / f"result-public-{idx}.json").write_bytes(raw_json)
            parsed = json.loads(raw_json.decode("utf-8", "replace"))
        else:
            parsed = {
                "schema": "cellbench.result.v1",
                "task": task_id,
                "mode": "public",
                "status": "fail_runtime",
                "reason": f"no output json (rc={run_res.returncode})",
            }
            (att_dir / f"result-public-{idx}.json").write_text(json.dumps(parsed, indent=2) + "\n", encoding="utf-8")
        pub_results.append((idx, parsed))
        st = parsed.get("status", "fail_runtime")
        if st != "pass":
            all_pass = False
            if first_fail == "pass":
                first_fail = st
        else:
            sp = float(parsed.get("speedup_vs_B1", 0.0))
            if sp > 0:
                speedups.append(sp)
            rf = float(parsed.get("roofline_pct", 0.0))
            if rf > 0:
                roofs.append(rf)

    overall_status = "pass" if all_pass else first_fail
    overall_speedup = math.exp(sum(math.log(s) for s in speedups) / len(speedups)) if (all_pass and speedups) else None
    overall_roof = (sum(roofs) / len(roofs)) if (all_pass and roofs) else None

    record_attempt_tsv(model_dir, model, task_id, attempt_num, overall_status, overall_speedup, overall_roof, ksha)
    meta = {
        "model": model,
        "task": task_id,
        "attempt": attempt_num,
        "ext": ext,
        "kernel_sha256": ksha,
        "remote_elf": f"{remote_work}/kernel.elf",
        "build_status": build_status,
        "public_pass": all_pass,
        "status": overall_status,
        "public_speedup_b1": overall_speedup,
        "public_roofline_pct": overall_roof,
    }
    (att_dir / "meta.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="utf-8")

    fb = format_public_feedback(
        task_id, attempt_num, max_attempts, build_status, build_log, pub_results, overall_status, overall_speedup
    )
    (att_dir / "feedback.md").write_text(fb, encoding="utf-8")
    print(fb)
    return attempt_num, overall_status, overall_speedup


def select_best_attempt(task_run_dir: Path, max_attempt: int | None = None) -> dict[str, Any] | None:
    best: dict[str, Any] | None = None
    for meta_path in sorted(task_run_dir.glob("attempt_[0-9][0-9]/meta.json")):
        m = json.loads(meta_path.read_text(encoding="utf-8"))
        if max_attempt is not None and int(m["attempt"]) > max_attempt:
            continue
        if not m.get("public_pass"):
            continue
        sp = float(m.get("public_speedup_b1") or 0.0)
        if best is None or sp > float(best.get("public_speedup_b1") or 0.0):
            best = m
            best["_dir"] = str(meta_path.parent)
    return best


def write_final_tsv(model_dir: Path, tsv_name: str, task_id: str, status: str, speedup_b1: float) -> None:
    tsv = model_dir / tsv_name
    rows: dict[str, tuple[str, str]] = {}
    if tsv.is_file():
        for line in tsv.read_text(encoding="utf-8").splitlines():
            parts = line.split("\t")
            if len(parts) == 3 and parts[0] in TASKS_ORDER:
                rows[parts[0]] = (parts[1], parts[2])
    rows[task_id] = (status, f"{speedup_b1:.6f}")
    out_lines = [f"{t}\t{rows[t][0]}\t{rows[t][1]}" for t in TASKS_ORDER if t in rows]
    tsv.write_text("\n".join(out_lines) + ("\n" if out_lines else ""), encoding="utf-8")


def run_final_hidden(
    ps3: PS3Session,
    runs_dir: Path,
    model: str,
    task_id: str,
    setting: str = "k10",
) -> dict[str, Any]:
    model_dir = runs_dir / model
    task_run_dir = model_dir / task_id
    if not task_run_dir.is_dir():
        die(f"no attempts found at {task_run_dir}")

    max_att = 1 if setting == "k1" else None
    best = select_best_attempt(task_run_dir, max_attempt=max_att)

    final_sub = "final_k1" if setting == "k1" else "final"
    tsv_name = "final_k1.tsv" if setting == "k1" else "final.tsv"
    final_dir = task_run_dir / final_sub
    final_dir.mkdir(parents=True, exist_ok=True)

    if best is None:
        summary = {
            "model": model,
            "task": task_id,
            "setting": setting,
            "selected_attempt": None,
            "status": "fail_public",
            "median_speedup_b1": 0.0,
            "median_speedup_b0": 0.0,
            "median_roofline_pct": 0.0,
            "hidden_statuses": [],
        }
        (final_dir / "final.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
        write_final_tsv(model_dir, tsv_name, task_id, "fail_public", 0.0)
        print(f"[final:{setting}] {model} {task_id}: NO PASSING PUBLIC ATTEMPT -> fail_public")
        return summary

    att_num = int(best["attempt"])
    att_dir = Path(best["_dir"])
    ext = best.get("ext", "c")
    safe_model = re.sub(r"[^A-Za-z0-9._-]", "_", model)
    remote_elf = best["remote_elf"]
    remote_work = os.path.dirname(remote_elf)

    # Ensure the ELF exists on PS3 (rebuild from saved local kernel if work/ was cleaned)
    chk = ps3.run_ps3(f"[ -f '{remote_elf}' ]\n", timeout=30)
    if chk.returncode != 0:
        local_k = att_dir / f"kernel.{ext}"
        remote_k = f"{remote_work}/src/kernel.{ext}"
        ps3.push_file(local_k.read_bytes(), remote_k)
        rb = ps3.run_ps3(f"sh /opt/cellbench/bin/cb-build.sh '{remote_k}' '{remote_work}'\n", timeout=180)
        if rb.returncode != 0:
            die(f"failed to rebuild saved attempt {att_num} on PS3")

    hidden_statuses: list[str] = []
    sp_b1: list[float] = []
    sp_b0: list[float] = []
    roofs: list[float] = []

    for h in range(1, 4):
        remote_out = f"/opt/cellbench/results/bench-{safe_model}-{task_id}-{final_sub}-h{h}.json"
        res = ps3.run_ps3(
            f"sh /opt/cellbench/bin/cb-run.sh --task {task_id} "
            f"--kernel '{remote_elf}' --mode hidden --spes 6 --out '{remote_out}'\n",
            timeout=960,
        )
        raw = ps3.fetch_file(remote_out)
        if raw:
            (final_dir / f"hidden_{h}.json").write_bytes(raw)
            parsed = json.loads(raw.decode("utf-8", "replace"))
        else:
            parsed = {"status": "fail_runtime", "reason": f"no output json (rc={res.returncode})"}
            (final_dir / f"hidden_{h}.json").write_text(json.dumps(parsed, indent=2) + "\n", encoding="utf-8")

        st = parsed.get("status", "fail_runtime")
        hidden_statuses.append(st)
        sp_b1.append(float(parsed.get("speedup_vs_B1", 0.0)))
        sp_b0.append(float(parsed.get("speedup_vs_B0", 0.0)))
        roofs.append(float(parsed.get("roofline_pct", 0.0)))
        print(f"  [hidden {h}/3] {model} {task_id} (attempt {att_num}): status={st} speedup_b1={sp_b1[-1]:.4f}x")

    all_ok = all(s == "pass" for s in hidden_statuses)
    final_status = "pass" if all_ok else next(s for s in hidden_statuses if s != "pass")
    med_b1 = statistics.median(sp_b1) if all_ok else 0.0
    med_b0 = statistics.median(sp_b0) if all_ok else 0.0
    med_rf = statistics.median(roofs) if all_ok else 0.0

    summary = {
        "model": model,
        "task": task_id,
        "setting": setting,
        "selected_attempt": att_num,
        "kernel_sha256": best.get("kernel_sha256", ""),
        "status": final_status,
        "median_speedup_b1": med_b1,
        "median_speedup_b0": med_b0,
        "median_roofline_pct": med_rf,
        "hidden_statuses": hidden_statuses,
        "hidden_speedups_b1": sp_b1,
        "timestamp": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    }
    (final_dir / "final.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    write_final_tsv(model_dir, tsv_name, task_id, final_status, med_b1)
    if setting == "k1" and not (model_dir / "final.tsv").is_file():
        # Also seed final.tsv only if no k10 final exists yet? Keep k1 and k10 cleanly separated unless requested!
        pass
    print(
        f"[final:{setting}] {model} {task_id} (attempt {att_num}): "
        f"status={final_status} median_speedup_b1={med_b1:.4f}x (B0={med_b0:.4f}x)"
    )
    return summary


def cmd_grade(args: argparse.Namespace) -> None:
    runs_dir = Path(args.runs_dir).resolve()
    model = args.model.strip()
    if not model:
        die("--model is required")

    if args.final_all:
        model_dir = runs_dir / model
        if not model_dir.is_dir():
            die(f"no runs directory for model '{model}' at {model_dir}")
        tasks = [t for t in TASKS_ORDER if (model_dir / t).is_dir()]
        if not tasks:
            die(f"no task attempt folders found under {model_dir}")
        setting = "k1" if args.k1 else "k10"
        with PS3Session() as ps3:
            for t in tasks:
                run_final_hidden(ps3, runs_dir, model, t, setting=setting)
        return

    if not args.task:
        die("--task is required (unless using --final-all)")
    task_id = normalize_task(args.task)

    if args.final:
        setting = "k1" if args.k1 else "k10"
        with PS3Session() as ps3:
            run_final_hidden(ps3, runs_dir, model, task_id, setting=setting)
        return

    # Read kernel from file or stdin (--paste)
    if args.paste:
        print(f"Paste kernel source for {model} {task_id}, then press Ctrl-D on a new line:", file=sys.stderr)
        pasted = sys.stdin.read()
        if not pasted.strip():
            die("empty input on stdin")
        kernel_text = strip_code_fences(pasted)
        kernel_bytes = kernel_text.encode("utf-8")
        ext = "s" if args.asm else "c"
    else:
        if not args.kernel:
            die("provide a kernel file path, --paste, or --final")
        kp = Path(args.kernel)
        if not kp.is_file():
            die(f"kernel file not found: {kp}")
        kernel_bytes = kp.read_bytes()
        ext = "s" if kp.suffix.lower() == ".s" else "c"

    with PS3Session() as ps3:
        att_num, pub_status, _ = run_public_attempt(
            ps3, runs_dir, model, task_id, kernel_bytes, ext, max_attempts=args.max_attempts
        )
        if args.k1:
            if att_num != 1:
                print(
                    f"note: --k1 requested on attempt {att_num}; grading attempt 1 for k1 setting.",
                    file=sys.stderr,
                )
            run_final_hidden(ps3, runs_dir, model, task_id, setting="k1")
        elif pub_status == "pass":
            print(
                f"Public check PASSED on attempt {att_num}. "
                f"Submit another attempt to optimize (up to {args.max_attempts}), "
                f"or run: tools/cb-bench-run.py grade --model {model} --task {task_id} --final"
            )


# ---------------------------------------------------------------------------
# Subcommand 3: leaderboard
# ---------------------------------------------------------------------------


def parse_awk_score(tsv_path: Path) -> dict[str, Any]:
    awk_script = REPO_ROOT / "ps3" / "bin" / "cb-score.awk"
    res = subprocess.run(
        ["awk", "-f", str(awk_script), str(tsv_path)],
        capture_output=True,
        text=True,
        check=True,
    )
    info: dict[str, Any] = {
        "tasks": 0,
        "pass": 0,
        "fast_0": 0.0,
        "fast_1": 0.0,
        "fast_2": 0.0,
        "fast_5": 0.0,
        "fast_10": 0.0,
        "geomean_speedup": 0.0,
        "raw": res.stdout.strip(),
    }
    for line in res.stdout.splitlines():
        toks = line.split()
        for i in range(0, len(toks) - 1, 2):
            k, v = toks[i], toks[i + 1]
            if k in {"tasks", "pass"}:
                info[k] = int(v)
            elif k in info:
                info[k] = float(v)
    return info


def cmd_leaderboard(args: argparse.Namespace) -> None:
    runs_dir = Path(args.runs_dir).resolve()
    tsv_name = "final_k1.tsv" if args.setting == "k1" else "final.tsv"
    final_sub = "final_k1" if args.setting == "k1" else "final"

    if args.models:
        models = list(args.models)
    else:
        if not runs_dir.is_dir():
            print(f"No runs directory yet at {runs_dir}")
            return
        models = sorted(p.name for p in runs_dir.iterdir() if p.is_dir() and (p / tsv_name).is_file())

    if not models:
        print(f"No finalized '{tsv_name}' files found under {runs_dir}")
        return

    print(f"# CellBench Leaderboard (`1.0.0-rc19`, setting: `{args.setting}`)\n")
    print("| Model | Graded | Pass (`fast_0`) | `fast_1` | `fast_2` | `fast_5` | `fast_10` | Geomean vs B1 | Geomean vs B0 |")
    print("| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |")

    per_model_tasks: dict[str, dict[str, dict[str, Any]]] = {}
    for m in models:
        mdir = runs_dir / m
        tsv = mdir / tsv_name
        if not tsv.is_file():
            print(f"| `{m}` | 0 | 0/15 (0.0%) | 0.0% | 0.0% | 0.0% | 0.0% | — | — |")
            per_model_tasks[m] = {}
            continue
        sc = parse_awk_score(tsv)
        b0_vals: list[float] = []
        tmap: dict[str, dict[str, Any]] = {}
        for t in TASKS_ORDER:
            fj = mdir / t / final_sub / "final.json"
            if fj.is_file():
                d = json.loads(fj.read_text(encoding="utf-8"))
                tmap[t] = d
                if d.get("status") == "pass" and float(d.get("median_speedup_b0", 0.0)) > 0:
                    b0_vals.append(float(d["median_speedup_b0"]))
        per_model_tasks[m] = tmap
        gm_b0 = math.exp(sum(math.log(x) for x in b0_vals) / len(b0_vals)) if b0_vals else 0.0
        gm_b1_s = f"**{sc['geomean_speedup']:.2f}x**" if sc["geomean_speedup"] > 0 else "—"
        gm_b0_s = f"{gm_b0:.2f}x" if gm_b0 > 0 else "—"
        print(
            f"| `{m}` | {sc['tasks']}/15 | {sc['pass']}/15 ({sc['fast_0']*100:.1f}%) | "
            f"{sc['fast_1']*100:.1f}% | {sc['fast_2']*100:.1f}% | "
            f"{sc['fast_5']*100:.1f}% | {sc['fast_10']*100:.1f}% | {gm_b1_s} | {gm_b0_s} |"
        )

    print("\n## Per-Task Hidden Scores (median of 3 hidden runs, `speedup_vs_B1`)\n")
    hdr = "| Task | " + " | ".join(f"`{m}`" for m in models) + " |"
    sep = "| --- | " + " | ".join("---:" for _ in models) + " |"
    print(hdr)
    print(sep)
    for t in TASKS_ORDER:
        cells = []
        for m in models:
            d = per_model_tasks.get(m, {}).get(t)
            if not d:
                cells.append("—")
            elif d.get("status") == "pass":
                att = d.get("selected_attempt", "?")
                cells.append(f"**{float(d['median_speedup_b1']):.2f}x** (a{att})")
            else:
                cells.append(f"`{d.get('status', 'fail')}`")
        print(f"| **{t}** | " + " | ".join(cells) + " |")


# ---------------------------------------------------------------------------
# Entrypoint
# ---------------------------------------------------------------------------


def main() -> None:
    p = argparse.ArgumentParser(
        prog="cb-bench-run.py",
        description="CellBench manual evaluation runner (bundle, grade, leaderboard).",
    )
    sub = p.add_subparsers(dest="cmd", required=True)

    pb = sub.add_parser("bundle", help="Export a leak-free contestant bundle + PROMPT.md")
    pb.add_argument("tasks", nargs="*", help="Task ID(s), e.g. T01 T02")
    pb.add_argument("--all", action="store_true", help="Export bundles for all 15 tasks (T01..T15)")
    pb.add_argument("--out", help=f"Output directory (default: {DEFAULT_BUNDLES_DIR})")
    pb.add_argument("--print-prompt", action="store_true", help="Print PROMPT.md to stdout (single task)")
    pb.set_defaults(func=cmd_bundle)

    pg = sub.add_parser("grade", help="Grade a kernel submission (public, --k1, or --final 3x hidden)")
    pg.add_argument("--model", required=True, help="Model slug, e.g. grok-4.7-high or neon-4-high")
    pg.add_argument("--task", help="Task ID, e.g. T01")
    pg.add_argument("kernel", nargs="?", help="Path to contestant kernel.c or kernel.s")
    pg.add_argument("--paste", action="store_true", help="Read kernel code from stdin (auto-strips ``` fences)")
    pg.add_argument("--asm", action="store_true", help="Treat --paste input as .s assembly instead of .c")
    pg.add_argument("--k1", action="store_true", help="k=1 mode: immediately run 3x hidden after attempt 1")
    pg.add_argument("--final", action="store_true", help="Run 3x hidden grading on fastest passing public attempt")
    pg.add_argument("--final-all", action="store_true", help="Run 3x hidden grading on all attempted tasks for --model")
    pg.add_argument("--max-attempts", type=int, default=10, help="Max public attempts per task (default: 10)")
    pg.add_argument("--runs-dir", default=str(DEFAULT_RUNS_DIR), help=f"Runs root (default: {DEFAULT_RUNS_DIR})")
    pg.set_defaults(func=cmd_grade)

    pl = sub.add_parser("leaderboard", help="Print cb-score.awk summary and per-task comparison table")
    pl.add_argument("--models", nargs="*", help="Specific models to include (default: all finalized models)")
    pl.add_argument("--setting", choices=["k10", "k1"], default="k10", help="Score setting to display (default: k10)")
    pl.add_argument("--runs-dir", default=str(DEFAULT_RUNS_DIR), help=f"Runs root (default: {DEFAULT_RUNS_DIR})")
    pl.set_defaults(func=cmd_leaderboard)

    args = p.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
