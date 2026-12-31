#!/usr/bin/env python3
"""Zero-dependency local web dashboard for inspecting dev tasks, logs, and renders.

Usage:
  python3 tools/dev_dashboard.py --port 8765 [--extra-log-dir /path/to/logs]
  make dashboard

Serves:
  http://127.0.0.1:8765/         -> Live task/process/log/render dashboard
  http://127.0.0.1:8765/web/     -> Local WebGPU/WebGL 2 preview (with Load Real OSM)
"""

from __future__ import annotations

import argparse
import collections
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import mimetypes
import os
import pathlib
import subprocess
import sys
import threading
import time
import urllib.parse

ROOT = pathlib.Path(__file__).resolve().parent.parent
BUILD_LOG_DIR = ROOT / "build" / "logs"

DEV_PROC_KEYWORDS = (
    "render_cli",
    "pack_rtb",
    "build_city.py",
    "fetch_open_data.py",
    "compress_rtb.py",
    "ppm_to_png.py",
    "build_web.py",
    "test_cpu_tracer",
    "raytracer",
    "/tmp/zig/zig",
    "g++",
    "make ",
)

WHITELISTED_ACTIONS: dict[str, tuple[str, list[str]]] = {
    "check": ("make check", ["make", "check"]),
    "web": ("make web", ["make", "web"]),
    "test": ("make test", ["make", "test"]),
    "taipei-showcase": ("make taipei-showcase", ["make", "taipei-showcase"]),
    "taipei-full": ("make taipei-full", ["make", "taipei-full"]),
    "render-taipei": (
        "render taipei (128 spp)",
        [
            "bash",
            "-c",
            "./build/render_cli --scene taipei_city --backend auto --width 800 --height 450 "
            "--spp 128 --bounces 6 --out-dir build/taipei && "
            "python3 tools/ppm_to_png.py --remove-ppm build/taipei",
        ],
    ),
    "render-examples": ("make render-examples", ["make", "render-examples"]),
}


class JobRecord:
    def __init__(self, job_id: str, label: str, cmd: list[str], log_path: pathlib.Path) -> None:
        self.id = job_id
        self.label = label
        self.cmd = cmd
        self.log_path = log_path
        self.status = "running"
        self.returncode: int | None = None
        self.started_at = time.time()
        self.ended_at: float | None = None
        self.proc: subprocess.Popen[str] | None = None
        self.lock = threading.Lock()

    def to_dict(self) -> dict:
        now = time.time()
        dur = (self.ended_at or now) - self.started_at
        tail = _read_tail_lines(self.log_path, 16)
        return {
            "id": self.id,
            "label": self.label,
            "cmd": " ".join(self.cmd),
            "status": self.status,
            "returncode": self.returncode,
            "started_at": self.started_at,
            "duration_s": round(dur, 1),
            "log_tail": tail,
        }


def _read_tail_lines(path: pathlib.Path, max_lines: int = 25, max_bytes: int = 65536) -> str:
    try:
        if not path.exists():
            return ""
        size = path.stat().st_size
        with path.open("rb") as f:
            if size > max_bytes:
                f.seek(size - max_bytes)
            raw = f.read().decode("utf-8", errors="replace")
        lines = raw.splitlines()
        return "\n".join(lines[-max_lines:])
    except OSError:
        return ""


def _read_tail_bytes(path: pathlib.Path, max_bytes: int = 65536) -> str:
    try:
        if not path.exists():
            return ""
        size = path.stat().st_size
        with path.open("rb") as f:
            if size > max_bytes:
                f.seek(size - max_bytes)
            return f.read().decode("utf-8", errors="replace")
    except OSError:
        return ""


def _run_git(args: list[str]) -> str:
    try:
        r = subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True, timeout=3)
        return r.stdout.strip() if r.returncode == 0 else ""
    except Exception:
        return ""


def _file_info(path: pathlib.Path) -> dict | None:
    try:
        st = path.stat()
        return {
            "exists": True,
            "size_kb": round(st.st_size / 1024.0, 1),
            "mtime": st.st_mtime,
        }
    except OSError:
        return None


def _scan_processes() -> list[dict]:
    my_pid = os.getpid()
    procs: list[dict] = []
    proc_root = pathlib.Path("/proc")
    if not proc_root.exists():
        return procs
    for entry in proc_root.iterdir():
        if not entry.name.isdigit():
            continue
        pid = int(entry.name)
        if pid == my_pid:
            continue
        try:
            raw_cmd = (entry / "cmdline").read_bytes()
            if not raw_cmd:
                continue
            cmdline = raw_cmd.replace(b"\x00", b" ").decode("utf-8", errors="replace").strip()
            if "dev_dashboard.py" in cmdline:
                continue
            if not any(kw in cmdline for kw in DEV_PROC_KEYWORDS):
                continue
            rss_mb = 0.0
            status_txt = (entry / "status").read_text(encoding="utf-8", errors="ignore")
            for ln in status_txt.splitlines():
                if ln.startswith("VmRSS:"):
                    parts = ln.split()
                    if len(parts) >= 2 and parts[1].isdigit():
                        rss_mb = round(int(parts[1]) / 1024.0, 1)
                    break
            name = cmdline.split()[0].rsplit("/", 1)[-1]
            procs.append({
                "pid": pid,
                "name": name,
                "rss_mb": rss_mb,
                "cmdline": cmdline[:220],
            })
        except OSError:
            continue
    procs.sort(key=lambda p: p["pid"])
    return procs


def _list_renders() -> list[dict]:
    items: list[dict] = []
    for scope, d in (("docs", ROOT / "docs" / "renders"), ("build", ROOT / "build" / "taipei")):
        if not d.exists():
            continue
        for fp in d.glob("*.png"):
            try:
                st = fp.stat()
            except OSError:
                continue
            items.append({
                "scope": scope,
                "name": fp.name,
                "url": f"/renders/{scope}/{urllib.parse.quote(fp.name)}",
                "size_kb": round(st.st_size / 1024.0, 1),
                "mtime": st.st_mtime,
            })
    items.sort(key=lambda x: x["mtime"], reverse=True)
    return items


class DashboardState:
    def __init__(self, extra_log_dirs: list[pathlib.Path]) -> None:
        self.extra_log_dirs = [d for d in extra_log_dirs if d.exists()]
        self.jobs: dict[str, JobRecord] = {}
        self.job_counter = 0
        self.lock = threading.Lock()
        self.repo_cache: dict = {}
        self.repo_cache_at = 0.0
        BUILD_LOG_DIR.mkdir(parents=True, exist_ok=True)

    def get_repo_info(self) -> dict:
        now = time.time()
        if now - self.repo_cache_at < 4.0 and self.repo_cache:
            return self.repo_cache
        ver_file = ROOT / "VERSION"
        ver = ver_file.read_text(encoding="utf-8").strip() if ver_file.exists() else "?"
        branch = _run_git(["rev-parse", "--abbrev-ref", "HEAD"]) or "unknown"
        head = _run_git(["log", "-1", "--format=%h %s"]) or ""
        dirty_out = _run_git(["status", "--short"])
        dirty_count = len([ln for ln in dirty_out.splitlines() if ln.strip()]) if dirty_out else 0
        binaries = {
            name: _file_info(ROOT / "build" / name)
            for name in ("raytracer", "raytracer.exe", "render_cli", "pack_rtb")
        }
        assets = {
            "showcase_rtb": _file_info(ROOT / "assets" / "taipei" / "taipei_city.rtb"),
            "showcase_rtg": _file_info(ROOT / "assets" / "taipei" / "taipei_ground.rtg"),
            "full_rtb": _file_info(ROOT / "build" / "taipei" / "taipei_city.rtb"),
        }
        info = {
            "version": ver,
            "branch": branch,
            "head": head,
            "dirty_count": dirty_count,
            "zig_ok": pathlib.Path("/tmp/zig/zig").exists(),
            "binaries": binaries,
            "assets": assets,
        }
        self.repo_cache = info
        self.repo_cache_at = now
        return info

    def list_external_logs(self) -> list[dict]:
        candidates: list[tuple[float, str, pathlib.Path]] = []
        search_dirs = [BUILD_LOG_DIR, *self.extra_log_dirs]
        for d in search_dirs:
            if not d.exists():
                continue
            for fp in d.glob("*.log"):
                try:
                    st = fp.stat()
                except OSError:
                    continue
                tag = "build" if d == BUILD_LOG_DIR else "task"
                key = f"{tag}:{fp.name}"
                candidates.append((st.st_mtime, key, fp))
        candidates.sort(key=lambda t: t[0], reverse=True)
        now = time.time()
        out: list[dict] = []
        for mtime, key, fp in candidates[:12]:
            try:
                sz = fp.stat().st_size
            except OSError:
                continue
            out.append({
                "id": key,
                "name": fp.name,
                "size_kb": round(sz / 1024.0, 1),
                "mtime": mtime,
                "active": (now - mtime) < 15.0,
                "log_tail": _read_tail_lines(fp, 12),
            })
        return out

    def resolve_ext_log(self, key: str) -> pathlib.Path | None:
        if ":" not in key:
            return None
        tag, fname = key.split(":", 1)
        if "/" in fname or "\\" in fname or ".." in fname or not fname.endswith(".log"):
            return None
        if tag == "build":
            p = BUILD_LOG_DIR / fname
            return p if p.exists() else None
        if tag == "task":
            for d in self.extra_log_dirs:
                p = d / fname
                if p.exists():
                    return p
        return None

    def start_job(self, action: str) -> JobRecord:
        spec = WHITELISTED_ACTIONS[action]
        label, cmd = spec
        with self.lock:
            self.job_counter += 1
            job_id = f"job-{self.job_counter:03d}-{action}"
            log_path = BUILD_LOG_DIR / f"{job_id}.log"
            rec = JobRecord(job_id, label, cmd, log_path)
            self.jobs[job_id] = rec

        def runner() -> None:
            try:
                with log_path.open("w", encoding="utf-8") as lf:
                    lf.write(f"$ {' '.join(cmd)}\n\n")
                    lf.flush()
                    proc = subprocess.Popen(
                        cmd,
                        cwd=ROOT,
                        stdout=lf,
                        stderr=subprocess.STDOUT,
                        text=True,
                        start_new_session=True,
                    )
                    with rec.lock:
                        rec.proc = proc
                    rc = proc.wait()
                    with rec.lock:
                        if rec.status == "running":
                            rec.status = "done" if rc == 0 else "failed"
                        rec.returncode = rc
                        rec.ended_at = time.time()
            except Exception as exc:
                with log_path.open("a", encoding="utf-8") as lf:
                    lf.write(f"\n[dashboard] ERROR: {exc}\n")
                with rec.lock:
                    rec.status = "failed"
                    rec.returncode = -1
                    rec.ended_at = time.time()

        t = threading.Thread(target=runner, daemon=True)
        t.start()
        return rec

    def kill_job(self, job_id: str) -> bool:
        with self.lock:
            rec = self.jobs.get(job_id)
        if not rec:
            return False
        with rec.lock:
            proc = rec.proc
            if proc is None or proc.poll() is not None:
                return False
            rec.status = "killed"
        try:
            os.killpg(proc.pid, 15)
        except OSError:
            try:
                proc.terminate()
            except OSError:
                return False
        return True

    def status_payload(self) -> dict:
        with self.lock:
            jobs_list = [j.to_dict() for j in reversed(list(self.jobs.values()))]
        return {
            "ts": time.time(),
            "repo": self.get_repo_info(),
            "processes": _scan_processes(),
            "jobs": jobs_list[:20],
            "external_logs": self.list_external_logs(),
            "renders": _list_renders(),
        }


DASHBOARD_HTML = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Ray-Tracing Dev Progress Dashboard</title>
<style>
  :root {
    --bg: #0b0e14; --panel: #131823; --panel2: #192030; --border: #263147;
    --fg: #e6edf5; --muted: #8fa1b9; --accent: #4f9cf9; --ok: #34d399;
    --warn: #fbbf24; --err: #f87171;
  }
  * { box-sizing: border-box; }
  html, body { margin: 0; padding: 0; background: var(--bg); color: var(--fg);
    font: 13px/1.45 ui-sans-serif, system-ui, -apple-system, Segoe UI, Roboto, sans-serif; }
  header { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between;
    gap: 10px; padding: 12px 18px; background: #101520; border-bottom: 1px solid var(--border); position: sticky; top: 0; z-index: 20; }
  .brand { display: flex; align-items: center; gap: 10px; font-weight: 700; font-size: 15px; }
  .pill { display: inline-flex; align-items: center; gap: 5px; padding: 2px 8px; border-radius: 999px;
    font-size: 11px; font-weight: 600; background: #1d273b; border: 1px solid var(--border); color: var(--fg); }
  .pill.ok { background: #112e25; border-color: #215b48; color: var(--ok); }
  .pill.warn { background: #332711; border-color: #6b501e; color: var(--warn); }
  .pill.err { background: #351618; border-color: #6e2a2e; color: var(--err); }
  .pill.run { background: #132c4c; border-color: #285a96; color: #93c5fd; }
  main { max-width: 1380px; margin: 0 auto; padding: 14px 18px 40px; display: grid; gap: 14px; }
  .card { background: var(--panel); border: 1px solid var(--border); border-radius: 10px; overflow: hidden; }
  .card h2 { margin: 0; padding: 10px 14px; font-size: 13px; background: var(--panel2);
    border-bottom: 1px solid var(--border); display: flex; justify-content: space-between; align-items: center; gap: 8px; }
  .card .body { padding: 12px 14px; }
  .actions { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; }
  button, a.btn { padding: 6px 11px; border-radius: 6px; border: 1px solid #334362; background: #1e283d;
    color: var(--fg); font-size: 12px; font-weight: 500; cursor: pointer; text-decoration: none; display: inline-flex; align-items: center; gap: 6px; }
  button:hover, a.btn:hover { background: #283652; }
  button.primary { background: #173a4c; border-color: #2f7d99; color: #9ce6ff; }
  button.danger { background: #3b191c; border-color: #7d3238; color: #fca5a5; padding: 3px 8px; font-size: 11px; }
  .grid2 { display: grid; grid-template-columns: repeat(auto-fit, minmax(420px, 1fr)); gap: 14px; }
  table { width: 100%; border-collapse: collapse; font-size: 12px; }
  th, td { text-align: left; padding: 6px 8px; border-bottom: 1px solid #1e2636; vertical-align: top; }
  th { color: var(--muted); font-weight: 600; font-size: 11px; text-transform: uppercase; }
  code, pre { font-family: ui-monospace, SFMono-Regular, Menlo, Consolas, monospace; }
  pre.log { margin: 0; padding: 10px 12px; background: #090c11; color: #cbd5e1; font-size: 11.5px;
    line-height: 1.45; max-height: 300px; overflow: auto; white-space: pre-wrap; word-break: break-word; border-top: 1px solid var(--border); }
  .log-list { display: grid; gap: 8px; max-height: 320px; overflow: auto; }
  .log-item { padding: 8px 10px; border: 1px solid var(--border); border-radius: 7px; background: #0f141e; cursor: pointer; }
  .log-item:hover, .log-item.active { border-color: var(--accent); background: #151d2d; }
  .log-head { display: flex; justify-content: space-between; align-items: center; gap: 8px; margin-bottom: 4px; }
  .muted { color: var(--muted); font-size: 11.5px; }
  .gallery { display: grid; grid-template-columns: repeat(auto-fill, minmax(240px, 1fr)); gap: 12px; }
  .thumb { background: #0c1018; border: 1px solid var(--border); border-radius: 8px; overflow: hidden; cursor: pointer; }
  .thumb:hover { border-color: var(--accent); }
  .thumb img { display: block; width: 100%; aspect-ratio: 16 / 9; object-fit: cover; background: #05070b; }
  .thumb .meta { padding: 7px 9px; display: flex; justify-content: space-between; align-items: center; gap: 6px; font-size: 11.5px; }
  .compare-bar { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; margin-bottom: 10px; }
  select { padding: 4px 8px; border-radius: 6px; border: 1px solid #334362; background: #1c2436; color: var(--fg); font-size: 12px; }
  .compare-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 10px; }
  .compare-grid img { width: 100%; border-radius: 6px; border: 1px solid var(--border); display: block; }
  .modal { position: fixed; inset: 0; background: rgba(5, 7, 11, 0.92); display: none; align-items: center; justify-content: center;
    padding: 20px; z-index: 50; flex-direction: column; gap: 10px; }
  .modal.open { display: flex; }
  .modal img { max-width: 95vw; max-height: 85vh; border-radius: 6px; border: 1px solid var(--border); }
  @media (max-width: 720px) { .grid2, .compare-grid { grid-template-columns: 1fr; } }
</style>
</head>
<body>
<header>
  <div class="brand">
    <span>DIY Path Tracer — Dev Monitor</span>
    <span class="pill" id="verPill">v?</span>
    <span class="pill" id="gitPill">git</span>
    <span class="pill" id="zigPill">zig</span>
  </div>
  <div class="actions">
    <a class="btn primary" href="/web/" target="_blank">Open Web Preview</a>
    <button id="pauseBtn" type="button">Pause Auto-Refresh</button>
    <span class="muted" id="updTxt">—</span>
  </div>
</header>

<main>
  <div class="card">
    <h2>
      <span>Quick Actions &amp; Build Artifacts</span>
      <span class="muted" id="headTxt"></span>
    </h2>
    <div class="body">
      <div class="actions" style="margin-bottom:10px">
        <button type="button" onclick="runAction('check')">Run make check</button>
        <button type="button" onclick="runAction('test')">make test</button>
        <button type="button" onclick="runAction('web')">make web</button>
        <button type="button" onclick="runAction('taipei-showcase')">taipei-showcase</button>
        <button type="button" onclick="runAction('taipei-full')">taipei-full (71k)</button>
        <button type="button" onclick="runAction('render-taipei')">Render Taipei (128 SPP)</button>
        <button type="button" onclick="runAction('render-examples')">render-examples</button>
      </div>
      <div class="actions" id="assetBadges"></div>
    </div>
  </div>

  <div class="grid2">
    <div class="card">
      <h2>
        <span>Active Dev Processes &amp; Managed Jobs</span>
        <span class="pill" id="procCount">0 active</span>
      </h2>
      <div class="body">
        <div class="muted" style="margin-bottom:6px">Running OS Processes (<code>/proc</code>)</div>
        <table>
          <thead><tr><th>PID</th><th>Name</th><th>RAM</th><th>Command</th></tr></thead>
          <tbody id="procBody"><tr><td colspan="4" class="muted">No active dev processes</td></tr></tbody>
        </table>
        <div class="muted" style="margin:12px 0 6px">Dashboard Jobs</div>
        <div class="log-list" id="jobList"><div class="muted">No jobs launched from dashboard yet.</div></div>
      </div>
    </div>

    <div class="card">
      <h2>
        <span>Background Task Logs</span>
        <span class="muted" id="selectedLogLabel">Click any job or log to tail</span>
      </h2>
      <div class="body">
        <div class="log-list" id="extLogList"><div class="muted">No log files found.</div></div>
      </div>
      <pre class="log" id="logViewer">Select a job or log file above to inspect its output live.</pre>
    </div>
  </div>

  <div class="card">
    <h2>
      <span>Renders &amp; Street-View Comparison</span>
      <div class="actions">
        <button type="button" id="compareToggle">Side-by-Side Compare</button>
      </div>
    </h2>
    <div class="body">
      <div id="compareBox" style="display:none; margin-bottom:14px">
        <div class="compare-bar">
          <span class="muted">Left:</span><select id="cmpLeft"></select>
          <span class="muted">Right:</span><select id="cmpRight"></select>
        </div>
        <div class="compare-grid">
          <div><img id="cmpLeftImg" alt=""><div class="muted" id="cmpLeftCap" style="margin-top:4px"></div></div>
          <div><img id="cmpRightImg" alt=""><div class="muted" id="cmpRightCap" style="margin-top:4px"></div></div>
        </div>
      </div>
      <div class="gallery" id="gallery"></div>
    </div>
  </div>
</main>

<div class="modal" id="modal" onclick="this.classList.remove('open')">
  <img id="modalImg" alt="">
  <div class="muted" id="modalCap"></div>
</div>

<script>
let paused = false;
let selectedLog = null; // { kind: 'job'|'ext', id: string }
let lastRenders = [];

function fmtAge(ts) {
  const s = Math.max(0, Math.round(Date.now() / 1000 - ts));
  if (s < 60) return s + 's ago';
  if (s < 3600) return Math.round(s / 60) + 'm ago';
  return Math.round(s / 3600) + 'h ago';
}

function esc(s) {
  return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
}

function pillClass(st) {
  if (st === 'done') return 'ok';
  if (st === 'running') return 'run';
  if (st === 'killed') return 'warn';
  return 'err';
}

async function runAction(action) {
  const r = await fetch('/api/run', { method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify({action}) });
  const d = await r.json();
  if (d.id) { selectedLog = { kind: 'job', id: d.id }; }
  await poll();
}

async function killJob(id, ev) {
  ev.stopPropagation();
  await fetch('/api/kill', { method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify({id}) });
  await poll();
}

async function selectLog(kind, id) {
  selectedLog = { kind, id };
  document.getElementById('selectedLogLabel').textContent = id;
  await fetchSelectedLog();
}

async function fetchSelectedLog() {
  if (!selectedLog) return;
  const q = new URLSearchParams(selectedLog).toString();
  const r = await fetch('/api/log?' + q, { cache: 'no-store' });
  if (!r.ok) return;
  const d = await r.json();
  const v = document.getElementById('logViewer');
  const nearBottom = (v.scrollHeight - v.scrollTop - v.clientHeight) < 80;
  v.textContent = d.text || '(empty log)';
  if (nearBottom) v.scrollTop = v.scrollHeight;
}

function syncCompareSelects(renders) {
  const selL = document.getElementById('cmpLeft');
  const selR = document.getElementById('cmpRight');
  const prevL = selL.value, prevR = selR.value;
  const key = renders.map(r => r.url).join('|');
  if (selL.dataset.keys !== key) {
    const opts = renders.map(r => `<option value="${esc(r.url)}">${esc(r.scope)}/${esc(r.name)}</option>`).join('');
    selL.innerHTML = opts; selR.innerHTML = opts;
    selL.dataset.keys = key;
    const i1k = renders.find(r => r.name.includes('1k'));
    const i4k = renders.find(r => r.name.includes('4k'));
    if (prevL && renders.some(r => r.url === prevL)) selL.value = prevL;
    else if (i1k) selL.value = i1k.url;
    if (prevR && renders.some(r => r.url === prevR)) selR.value = prevR;
    else if (i4k) selR.value = i4k.url;
  }
  const updateImgs = () => {
    const rl = renders.find(r => r.url === selL.value);
    const rr = renders.find(r => r.url === selR.value);
    if (rl) {
      document.getElementById('cmpLeftImg').src = rl.url + '?t=' + Math.round(rl.mtime);
      document.getElementById('cmpLeftCap').textContent = `${rl.scope}/${rl.name} (${rl.size_kb} KB)`;
    }
    if (rr) {
      document.getElementById('cmpRightImg').src = rr.url + '?t=' + Math.round(rr.mtime);
      document.getElementById('cmpRightCap').textContent = `${rr.scope}/${rr.name} (${rr.size_kb} KB)`;
    }
  };
  selL.onchange = updateImgs;
  selR.onchange = updateImgs;
  if (document.getElementById('compareBox').style.display !== 'none') updateImgs();
}

function openModal(url, cap) {
  document.getElementById('modalImg').src = url;
  document.getElementById('modalCap').textContent = cap;
  document.getElementById('modal').classList.add('open');
}

async function poll() {
  try {
    const r = await fetch('/api/status', { cache: 'no-store' });
    const d = await r.json();
    const repo = d.repo;
    document.getElementById('verPill').textContent = 'v' + repo.version;
    const gp = document.getElementById('gitPill');
    gp.textContent = `${repo.branch}${repo.dirty_count ? ` (${repo.dirty_count} dirty)` : ' (clean)'}`;
    gp.className = 'pill ' + (repo.dirty_count ? 'warn' : 'ok');
    const zp = document.getElementById('zigPill');
    zp.textContent = repo.zig_ok ? 'zig OK' : 'zig missing';
    zp.className = 'pill ' + (repo.zig_ok ? 'ok' : 'err');
    document.getElementById('headTxt').textContent = repo.head;
    document.getElementById('updTxt').textContent = new Date().toLocaleTimeString();

    const badges = [];
    for (const [k, v] of Object.entries(repo.binaries || {})) {
      badges.push(`<span class="pill ${v ? 'ok' : 'warn'}">${esc(k)}${v ? ` (${(v.size_kb/1024).toFixed(1)} MB)` : ' (missing)'}</span>`);
    }
    for (const [k, v] of Object.entries(repo.assets || {})) {
      if (v) badges.push(`<span class="pill">${esc(k)}: ${v.size_kb >= 1024 ? (v.size_kb/1024).toFixed(2)+' MB' : v.size_kb+' KB'}</span>`);
    }
    document.getElementById('assetBadges').innerHTML = badges.join('');

    const procs = d.processes || [];
    const runJobs = (d.jobs || []).filter(j => j.status === 'running').length;
    const activeLogs = (d.external_logs || []).filter(l => l.active).length;
    const pc = document.getElementById('procCount');
    pc.textContent = `${procs.length} proc · ${runJobs} job · ${activeLogs} active log`;
    pc.className = 'pill ' + ((procs.length || runJobs || activeLogs) ? 'run' : '');

    document.getElementById('procBody').innerHTML = procs.length
      ? procs.map(p => `<tr><td><code>${p.pid}</code></td><td><b>${esc(p.name)}</b></td><td>${p.rss_mb} MB</td><td><code>${esc(p.cmdline)}</code></td></tr>`).join('')
      : '<tr><td colspan="4" class="muted">Idle — no active build/render processes</td></tr>';

    document.getElementById('jobList').innerHTML = (d.jobs || []).length
      ? d.jobs.map(j => `
          <div class="log-item ${selectedLog && selectedLog.kind==='job' && selectedLog.id===j.id ? 'active' : ''}" onclick="selectLog('job','${esc(j.id)}')">
            <div class="log-head">
              <div><span class="pill ${pillClass(j.status)}">${esc(j.status)}</span> <b>${esc(j.label)}</b> <span class="muted">${j.duration_s}s</span></div>
              ${j.status==='running' ? `<button class="danger" onclick="killJob('${esc(j.id)}', event)">Stop</button>` : `<span class="muted">rc=${j.returncode ?? '-'}</span>`}
            </div>
            <div class="muted" style="font-family:monospace;white-space:nowrap;overflow:hidden;text-overflow:ellipsis">${esc((j.log_tail || '').split('\n').pop() || '')}</div>
          </div>`).join('')
      : '<div class="muted">No jobs launched from dashboard yet.</div>';

    document.getElementById('extLogList').innerHTML = (d.external_logs || []).length
      ? d.external_logs.map(l => `
          <div class="log-item ${selectedLog && selectedLog.kind==='ext' && selectedLog.id===l.id ? 'active' : ''}" onclick="selectLog('ext','${esc(l.id)}')">
            <div class="log-head">
              <div>${l.active ? '<span class="pill run">live</span> ' : ''}<b>${esc(l.name)}</b></div>
              <span class="muted">${l.size_kb} KB · ${fmtAge(l.mtime)}</span>
            </div>
            <div class="muted" style="font-family:monospace;white-space:nowrap;overflow:hidden;text-overflow:ellipsis">${esc((l.log_tail || '').split('\n').pop() || '')}</div>
          </div>`).join('')
      : '<div class="muted">No log files found.</div>';

    if (selectedLog) await fetchSelectedLog();

    lastRenders = d.renders || [];
    syncCompareSelects(lastRenders);
    document.getElementById('gallery').innerHTML = lastRenders.map(img => {
      const bust = `${img.url}?t=${Math.round(img.mtime)}`;
      const cap = `${img.scope}/${img.name} — ${img.size_kb} KB (${fmtAge(img.mtime)})`;
      return `<div class="thumb" onclick="openModal('${esc(bust)}','${esc(cap)}')">
        <img src="${esc(bust)}" loading="lazy" alt="${esc(img.name)}">
        <div class="meta"><b>${esc(img.name)}</b><span class="muted">${esc(img.scope)} · ${img.size_kb} KB</span></div>
      </div>`;
    }).join('');
  } catch (err) {
    document.getElementById('updTxt').textContent = 'offline';
  }
}

document.getElementById('pauseBtn').onclick = () => {
  paused = !paused;
  document.getElementById('pauseBtn').textContent = paused ? 'Resume Auto-Refresh' : 'Pause Auto-Refresh';
};
document.getElementById('compareToggle').onclick = () => {
  const b = document.getElementById('compareBox');
  b.style.display = b.style.display === 'none' ? '' : 'none';
  if (b.style.display === '') syncCompareSelects(lastRenders);
};

poll();
setInterval(() => { if (!paused) poll(); }, 1500);
</script>
</body>
</html>
"""


def make_handler(state: DashboardState):
    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format: str, *args) -> None:
            pass  # keep terminal clean

        def _send_bytes(self, code: int, body: bytes, content_type: str, no_cache: bool = True) -> None:
            self.send_response(code)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            if no_cache:
                self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def _send_json(self, code: int, obj: dict) -> None:
            self._send_bytes(code, json.dumps(obj).encode("utf-8"), "application/json; charset=utf-8")

        def _serve_safe_file(self, base: pathlib.Path, rel: str) -> None:
            try:
                target = (base / rel).resolve()
                base_r = base.resolve()
                if not target.is_relative_to(base_r) or not target.is_file():
                    self._send_bytes(404, b"Not found", "text/plain")
                    return
                ctype, _ = mimetypes.guess_type(target.name)
                if target.suffix == ".rtb" or target.suffix == ".rtg":
                    ctype = "application/octet-stream"
                self._send_bytes(200, target.read_bytes(), ctype or "application/octet-stream")
            except OSError:
                self._send_bytes(500, b"Read error", "text/plain")

        def do_GET(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            path = parsed.path
            qs = urllib.parse.parse_qs(parsed.query)

            if path == "/" or path == "/index.html":
                self._send_bytes(200, DASHBOARD_HTML.encode("utf-8"), "text/html; charset=utf-8")
            elif path == "/api/status":
                self._send_json(200, state.status_payload())
            elif path == "/api/log":
                kind = qs.get("kind", [""])[0]
                lid = qs.get("id", [""])[0]
                if kind == "job":
                    with state.lock:
                        rec = state.jobs.get(lid)
                    if not rec:
                        self._send_json(404, {"error": "job not found"})
                        return
                    self._send_json(200, {"id": lid, "text": _read_tail_bytes(rec.log_path)})
                elif kind == "ext":
                    fp = state.resolve_ext_log(lid)
                    if not fp:
                        self._send_json(404, {"error": "log not found"})
                        return
                    self._send_json(200, {"id": lid, "text": _read_tail_bytes(fp)})
                else:
                    self._send_json(400, {"error": "invalid kind"})
            elif path.startswith("/renders/docs/"):
                name = urllib.parse.unquote(path[len("/renders/docs/") :])
                if "/" in name or ".." in name or not name.endswith(".png"):
                    self._send_bytes(400, b"Bad path", "text/plain")
                    return
                self._serve_safe_file(ROOT / "docs" / "renders", name)
            elif path.startswith("/renders/build/"):
                name = urllib.parse.unquote(path[len("/renders/build/") :])
                if "/" in name or ".." in name or not name.endswith(".png"):
                    self._send_bytes(400, b"Bad path", "text/plain")
                    return
                self._serve_safe_file(ROOT / "build" / "taipei", name)
            elif path == "/web":
                self.send_response(302)
                self.send_header("Location", "/web/")
                self.end_headers()
            elif path == "/web/":
                self._serve_safe_file(ROOT / "web", "index.html")
            elif path.startswith("/web/"):
                self._serve_safe_file(ROOT / "web", urllib.parse.unquote(path[len("/web/") :]))
            elif path.startswith("/assets/"):
                self._serve_safe_file(ROOT / "assets", urllib.parse.unquote(path[len("/assets/") :]))
            else:
                self._send_bytes(404, b"Not found", "text/plain")

        def do_POST(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            length = int(self.headers.get("Content-Length", "0") or "0")
            body = self.rfile.read(min(length, 16384)) if length > 0 else b"{}"
            try:
                data = json.loads(body.decode("utf-8"))
            except json.JSONDecodeError:
                self._send_json(400, {"error": "invalid JSON"})
                return

            if parsed.path == "/api/run":
                action = str(data.get("action", ""))
                if action not in WHITELISTED_ACTIONS:
                    self._send_json(400, {"error": f"unknown action: {action}"})
                    return
                rec = state.start_job(action)
                self._send_json(200, {"id": rec.id, "label": rec.label})
            elif parsed.path == "/api/kill":
                jid = str(data.get("id", ""))
                ok = state.kill_job(jid)
                self._send_json(200 if ok else 404, {"killed": ok})
            else:
                self._send_json(404, {"error": "not found"})

    return Handler


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Local zero-dependency dev progress web dashboard.")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--extra-log-dir", action="append", default=[], help="Additional directory of *.log files to tail.")
    args = ap.parse_args(argv)

    extra_dirs = [pathlib.Path(p) for p in args.extra_log_dir]
    state = DashboardState(extra_dirs)
    handler = make_handler(state)

    server = None
    chosen_port = args.port
    for candidate in (args.port, args.port + 1, args.port + 2, 0):
        try:
            server = ThreadingHTTPServer((args.host, candidate), handler)
            chosen_port = server.server_address[1]
            break
        except OSError:
            continue
    if server is None:
        print("[dashboard] ERROR: unable to bind any local port", file=sys.stderr)
        return 1

    print(f"[dashboard] Listening on http://{args.host}:{chosen_port}/", flush=True)
    print(f"[dashboard] Local Web Preview: http://{args.host}:{chosen_port}/web/", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\n[dashboard] Shutting down.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
