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
import csv
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import mimetypes
import os
import pathlib
import re
import shutil
import subprocess
import sys
import threading
import time
import urllib.parse

ROOT = pathlib.Path(__file__).resolve().parent.parent
BUILD_LOG_DIR = ROOT / "build" / "logs"
LIVE_PREVIEW_PPM = ROOT / "build" / "live_preview.ppm"
VIDEO_FRAMES_DIR = ROOT / "build" / "video_frames"

if str(ROOT / "tools") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools"))

from live_preview import LIVE_HTML, read_live_meta, read_ppm_rgb  # noqa: E402
from png_util import encode_png_rgb  # noqa: E402

DEV_PROC_KEYWORDS = (
    "render_cli",
    "render_video.py",
    "ffmpeg",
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
    "preview-taipei": ("make preview-taipei-views", ["make", "preview-taipei-views"]),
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
        prog = _parse_log_progress(self.log_path, self.status == "running")
        return {
            "id": self.id,
            "label": self.label,
            "cmd": " ".join(self.cmd),
            "status": self.status,
            "returncode": self.returncode,
            "started_at": self.started_at,
            "duration_s": round(dur, 1),
            "progress": prog,
            "log_tail": tail,
        }


_PROGRESS_RE = re.compile(
    r"\[progress\]\s+stage=(\S+)\s+done=(\d+)\s+total=(\d+)\s+pct=([0-9.]+)\s+"
    r"elapsed_s=([0-9.]+)\s+eta_s=([0-9.]+)\s+label=(.+)$"
)
_DISTRICT_LINE_RE = re.compile(r"^\s*-\s+[a-z]+\s*:\s*\d+\s+buildings", re.MULTILINE)


def _parse_log_progress(path: pathlib.Path, active: bool) -> dict | None:
    """Parse structured [progress] lines (with nested render_views + GPU/CPU rollup)
    or fall back to heuristic milestones for build_city / render_views / make check."""
    try:
        st = path.stat()
    except OSError:
        return None
    raw = _read_tail_bytes(path, 65536)
    if not raw:
        return None
    age_s = max(0.0, time.time() - st.st_mtime) if active else 0.0

    entries: list[dict] = []
    for line in raw.splitlines():
        m = _PROGRESS_RE.search(line)
        if m:
            entries.append({
                "stage": m.group(1),
                "done": int(m.group(2)),
                "total": int(m.group(3)),
                "pct": max(0.0, min(100.0, float(m.group(4)))),
                "elapsed_s": float(m.group(5)),
                "eta_s": float(m.group(6)),
                "label": m.group(7).strip(),
            })

    if entries:
        latest = entries[-1]
        # Roll up nested render_views batch + inner render_gpu/render_cpu progress when active.
        last_rv_idx = -1
        for i, e in enumerate(entries):
            if e["stage"] == "render_views":
                last_rv_idx = i
        if last_rv_idx >= 0 and last_rv_idx < len(entries) - 1 and latest["stage"] in ("render_gpu", "render_cpu"):
            rv = entries[last_rv_idx]
            v_done = rv["done"]
            v_total = max(rv["total"], 1)
            s_pct = latest["pct"]
            s_elapsed = latest["elapsed_s"]
            s_eta = latest["eta_s"]
            overall_pct = round(min(100.0, ((v_done + s_pct / 100.0) / v_total) * 100.0), 1)
            est_per_view = (rv["elapsed_s"] / v_done) if v_done > 0 else (s_elapsed + s_eta)
            raw_eta = s_eta + max(0, v_total - v_done - 1) * est_per_view
            eta_s = max(0.0, raw_eta - age_s) if active else 0.0
            return {
                "stage": f"{rv['stage']}+{latest['stage']}",
                "done": v_done,
                "total": v_total,
                "pct": overall_pct,
                "elapsed_s": round(rv["elapsed_s"] + s_elapsed + age_s, 1),
                "eta_s": round(eta_s, 1) if (active or overall_pct < 99.9) else 0.0,
                "label": f"{rv['label']} · {latest['label']}",
                "indeterminate": False,
                "source": "structured",
            }
        eta_s = max(0.0, latest["eta_s"] - age_s) if active else 0.0
        return {
            "stage": latest["stage"],
            "done": latest["done"],
            "total": latest["total"],
            "pct": round(latest["pct"], 1),
            "elapsed_s": round(latest["elapsed_s"] + age_s, 1),
            "eta_s": round(eta_s, 1) if (active and latest["pct"] < 99.9) else 0.0,
            "label": latest["label"],
            "indeterminate": False,
            "source": "structured",
        }

    # Heuristic fallbacks when logs predate [progress] instrumentation.
    rv_starts = raw.count("[render_views]")
    rv_done = raw.count("[ppm_to_png]")
    if rv_starts > 0 and "Wrote build/taipei/render_manifest.json" not in raw:
        total = max(rv_starts, rv_done + 1, 1)
        pct = round(min(99.0, (rv_done / total) * 100.0), 1)
        return {
            "stage": "render_views",
            "done": rv_done,
            "total": total,
            "pct": pct,
            "elapsed_s": None,
            "eta_s": None,
            "label": f"Render batch ({rv_done}/{total} converted)",
            "indeterminate": rv_done == 0,
            "source": "heuristic",
        }

    dist_matches = _DISTRICT_LINE_RE.findall(raw)
    if dist_matches and "total triangles" not in raw:
        n = min(12, len(dist_matches))
        return {
            "stage": "build_city",
            "done": n,
            "total": 12,
            "pct": round((n / 12.0) * 100.0, 1),
            "elapsed_s": None,
            "eta_s": None,
            "label": f"Building districts ({n}/12)",
            "indeterminate": False,
            "source": "heuristic",
        }

    check_markers = (
        "build_web.py",
        "check_docs.py",
        "bump_version.py",
        "test_cpu_tracer",
        "Done: build/raytracer",
        "Done: build/raytracer.exe",
        "test_cpu_tracer_san",
    )
    if "build_web.py" in raw and "ALL CHECKS PASSED" not in raw:
        hits = sum(1 for m in check_markers if m in raw)
        return {
            "stage": "make_check",
            "done": hits,
            "total": len(check_markers),
            "pct": round(min(95.0, (hits / len(check_markers)) * 100.0), 1),
            "elapsed_s": None,
            "eta_s": None,
            "label": f"make check ({hits}/{len(check_markers)} gates)",
            "indeterminate": False,
            "source": "heuristic",
        }
    return None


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
        r = subprocess.run(["git", "--no-optional-locks", *args], cwd=ROOT, capture_output=True, text=True, timeout=3)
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
    for scope, d in (("current", ROOT / "render" / "current-images"), ("build", ROOT / "build" / "taipei")):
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


_TYPEPERF_ENGINE_RE = re.compile(r"luid_([^_]+_[^_]+).*engtype_([^)\\\"]*)", re.IGNORECASE)
_TYPEPERF_TS_RE = re.compile(r"^\d{2}/\d{2}/\d{4}\s")
_TYPEPERF_EXE = pathlib.Path("/mnt/c/Windows/System32/typeperf.exe")


def _read_cpu_model() -> str:
    try:
        with open("/proc/cpuinfo", encoding="utf-8", errors="ignore") as f:
            for line in f:
                if line.startswith("model name") and ":" in line:
                    return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return "Unknown CPU"


def _read_proc_stat_ticks() -> dict[str, tuple[int, int, int, int]]:
    """Return mapping of cpu name -> (total, user_like, sys_like, iowait)."""
    out: dict[str, tuple[int, int, int, int]] = {}
    try:
        with open("/proc/stat", encoding="utf-8", errors="ignore") as f:
            for line in f:
                if not line.startswith("cpu"):
                    break
                parts = line.split()
                if len(parts) < 5:
                    continue
                name = parts[0]
                if name != "cpu" and not name[3:].isdigit():
                    continue
                nums = [int(x) for x in parts[1:]]
                user = nums[0] + (nums[1] if len(nums) > 1 else 0)
                system = nums[2] + (nums[5] if len(nums) > 5 else 0) + (nums[6] if len(nums) > 6 else 0)
                idle = nums[3]
                iowait = nums[4] if len(nums) > 4 else 0
                total = sum(nums[:8]) if len(nums) >= 8 else sum(nums)
                out[name] = (total, user, system, iowait)
    except (OSError, ValueError):
        pass
    return out


def _read_loadavg() -> list[float]:
    try:
        parts = pathlib.Path("/proc/loadavg").read_text(encoding="utf-8").split()
        return [round(float(parts[0]), 2), round(float(parts[1]), 2), round(float(parts[2]), 2)]
    except (OSError, ValueError, IndexError):
        return [0.0, 0.0, 0.0]


def _read_meminfo() -> dict:
    vals: dict[str, int] = {}
    try:
        with open("/proc/meminfo", encoding="utf-8", errors="ignore") as f:
            for line in f:
                if ":" not in line:
                    continue
                k, v = line.split(":", 1)
                num = v.strip().split()[0]
                if num.isdigit():
                    vals[k.strip()] = int(num)  # kB
    except OSError:
        pass
    total_kb = vals.get("MemTotal", 0)
    avail_kb = vals.get("MemAvailable", vals.get("MemFree", 0))
    used_kb = max(0, total_kb - avail_kb)
    swap_total_kb = vals.get("SwapTotal", 0)
    swap_free_kb = vals.get("SwapFree", 0)
    swap_used_kb = max(0, swap_total_kb - swap_free_kb)
    used_pct = round((used_kb / total_kb) * 100.0, 1) if total_kb > 0 else 0.0
    return {
        "total_mb": round(total_kb / 1024.0, 1),
        "used_mb": round(used_kb / 1024.0, 1),
        "avail_mb": round(avail_kb / 1024.0, 1),
        "used_pct": used_pct,
        "swap_total_mb": round(swap_total_kb / 1024.0, 1),
        "swap_used_mb": round(swap_used_kb / 1024.0, 1),
    }


def _find_nvidia_smi() -> str | None:
    found = shutil.which("nvidia-smi")
    if found:
        return found
    wsl_nvsmi = pathlib.Path("/usr/lib/wsl/lib/nvidia-smi")
    if wsl_nvsmi.exists() and os.access(wsl_nvsmi, os.X_OK):
        return str(wsl_nvsmi)
    return None


def _find_drm_busy_node() -> pathlib.Path | None:
    drm = pathlib.Path("/sys/class/drm")
    if not drm.exists():
        return None
    for card in sorted(drm.glob("card[0-9]*")):
        busy = card / "device" / "gpu_busy_percent"
        if busy.exists():
            try:
                _ = busy.read_text(encoding="utf-8").strip()
                return card / "device"
            except OSError:
                continue
    return None


class SystemMonitor:
    def __init__(self) -> None:
        self._stop = threading.Event()
        self._lock = threading.Lock()
        self._gpu_proc_lock = threading.Lock()
        self._gpu_proc: subprocess.Popen[str] | None = None

        self.cpu_model = _read_cpu_model()
        self.cpu_cores = os.cpu_count() or 1
        self.has_dxg = pathlib.Path("/dev/dxg").exists()
        drm_dir = pathlib.Path("/sys/class/drm")
        self.drm_nodes = sorted(p.name for p in drm_dir.glob("renderD*")) if drm_dir.exists() else []

        self.cpu_total_pct = 0.0
        self.cpu_user_pct = 0.0
        self.cpu_sys_pct = 0.0
        self.cpu_iowait_pct = 0.0
        self.cpu_per_core: list[dict] = [{"core": i, "pct": 0.0} for i in range(self.cpu_cores)]
        self.cpu_loadavg: list[float] = _read_loadavg()
        self.cpu_history: collections.deque[float] = collections.deque(maxlen=60)
        self.mem: dict = _read_meminfo()

        self.egl_info: dict = {
            "egl_compiled": False,
            "gpu_available": False,
            "has_compute": False,
            "renderer": "",
        }
        self._egl_probed_at = 0.0

        self.gpu_source = "egl+proc"
        self.gpu_name = ""
        self.gpu_util_pct: float | None = None
        self.gpu_engines: dict[str, float] = {}
        self.gpu_mem_shared_mb: float | None = None
        self.gpu_mem_dedicated_mb: float | None = None
        self.gpu_mem_total_mb: float | None = None
        self.gpu_temp_c: float | None = None
        self.gpu_history: collections.deque[float] = collections.deque(maxlen=60)
        self.gpu_updated_at: float | None = None

        self._cpu_thread = threading.Thread(target=self._cpu_loop, daemon=True)
        self._gpu_thread = threading.Thread(target=self._gpu_loop, daemon=True)
        self._cpu_thread.start()
        self._gpu_thread.start()

    def stop(self) -> None:
        self._stop.set()
        with self._gpu_proc_lock:
            proc = self._gpu_proc
            self._gpu_proc = None
        if proc is not None and proc.poll() is None:
            try:
                proc.terminate()
                proc.wait(timeout=2)
            except Exception:
                try:
                    proc.kill()
                except Exception:
                    pass

    def _maybe_probe_egl(self) -> None:
        now = time.time()
        with self._lock:
            if self.egl_info.get("gpu_available") and self.egl_info.get("renderer"):
                return
            if now - self._egl_probed_at < 30.0:
                return
            self._egl_probed_at = now
        cli = ROOT / "build" / "render_cli"
        if not cli.exists():
            return
        try:
            r = subprocess.run([str(cli), "--gpu-info"], cwd=ROOT, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=5)
            if r.returncode == 0 and r.stdout.strip():
                line = r.stdout.strip().splitlines()[-1]
                data = json.loads(line)
                if isinstance(data, dict):
                    with self._lock:
                        self.egl_info = {
                            "egl_compiled": bool(data.get("egl_compiled", False)),
                            "gpu_available": bool(data.get("gpu_available", False)),
                            "has_compute": bool(data.get("has_compute", False)),
                            "renderer": str(data.get("renderer", "")),
                        }
        except Exception:
            pass

    def _cpu_loop(self) -> None:
        prev = _read_proc_stat_ticks()
        # Brief initial delay for first valid delta without waiting full 1s on cold boot.
        self._stop.wait(0.25)
        while not self._stop.is_set():
            curr = _read_proc_stat_ticks()
            loadavg = _read_loadavg()
            mem = _read_meminfo()

            tot_pct = self.cpu_total_pct
            usr_pct = self.cpu_user_pct
            sys_pct = self.cpu_sys_pct
            iow_pct = self.cpu_iowait_pct
            per_core: list[dict] = []

            if "cpu" in prev and "cpu" in curr:
                dt = curr["cpu"][0] - prev["cpu"][0]
                if dt > 0:
                    du = max(0, curr["cpu"][1] - prev["cpu"][1])
                    ds = max(0, curr["cpu"][2] - prev["cpu"][2])
                    di = max(0, curr["cpu"][3] - prev["cpu"][3])
                    usr_pct = round(min(100.0, (du / dt) * 100.0), 1)
                    sys_pct = round(min(100.0, (ds / dt) * 100.0), 1)
                    iow_pct = round(min(100.0, (di / dt) * 100.0), 1)
                    tot_pct = round(min(100.0, ((du + ds + di) / dt) * 100.0), 1)

            core_keys = sorted(
                (k for k in curr if k.startswith("cpu") and k[3:].isdigit()),
                key=lambda k: int(k[3:]),
            )
            for k in core_keys:
                pct = 0.0
                if k in prev:
                    dt = curr[k][0] - prev[k][0]
                    if dt > 0:
                        busy = max(0, (curr[k][1] + curr[k][2] + curr[k][3]) - (prev[k][1] + prev[k][2] + prev[k][3]))
                        pct = round(min(100.0, (busy / dt) * 100.0), 1)
                per_core.append({"core": int(k[3:]), "pct": pct})

            with self._lock:
                self.cpu_total_pct = tot_pct
                self.cpu_user_pct = usr_pct
                self.cpu_sys_pct = sys_pct
                self.cpu_iowait_pct = iow_pct
                if per_core:
                    self.cpu_per_core = per_core
                self.cpu_loadavg = loadavg
                self.cpu_history.append(tot_pct)
                self.mem = mem

            prev = curr
            self._stop.wait(1.0)

    def _run_nvidia_smi(self, exe: str) -> None:
        with self._lock:
            self.gpu_source = "nvidia-smi"
        while not self._stop.is_set():
            try:
                r = subprocess.run(
                    [
                        exe,
                        "--query-gpu=name,utilization.gpu,memory.used,memory.total,temperature.gpu",
                        "--format=csv,noheader,nounits",
                    ],
                    stdin=subprocess.DEVNULL,
                    capture_output=True,
                    text=True,
                    timeout=3,
                )
                if r.returncode == 0 and r.stdout.strip():
                    parts = [p.strip() for p in r.stdout.strip().splitlines()[0].split(",")]
                    if len(parts) >= 5:
                        name = parts[0]
                        util = round(max(0.0, min(100.0, float(parts[1]))), 1)
                        mem_used = round(float(parts[2]), 1)
                        mem_total = round(float(parts[3]), 1)
                        temp = round(float(parts[4]), 1)
                        with self._lock:
                            self.gpu_name = name
                            self.gpu_util_pct = util
                            self.gpu_mem_dedicated_mb = mem_used
                            self.gpu_mem_total_mb = mem_total
                            self.gpu_temp_c = temp
                            self.gpu_engines = {"GPU": util}
                            self.gpu_history.append(util)
                            self.gpu_updated_at = time.time()
            except Exception:
                pass
            self._stop.wait(2.0)

    def _run_drm_sysfs(self, dev_dir: pathlib.Path) -> None:
        with self._lock:
            self.gpu_source = "drm-sysfs"
        busy_file = dev_dir / "gpu_busy_percent"
        vram_used_file = dev_dir / "mem_info_vram_used"
        vram_total_file = dev_dir / "mem_info_vram_total"
        while not self._stop.is_set():
            try:
                util = round(max(0.0, min(100.0, float(busy_file.read_text(encoding="utf-8").strip()))), 1)
                vused = None
                vtot = None
                if vram_used_file.exists():
                    vused = round(int(vram_used_file.read_text(encoding="utf-8").strip()) / 1048576.0, 1)
                if vram_total_file.exists():
                    vtot = round(int(vram_total_file.read_text(encoding="utf-8").strip()) / 1048576.0, 1)
                with self._lock:
                    self.gpu_util_pct = util
                    self.gpu_mem_dedicated_mb = vused
                    self.gpu_mem_total_mb = vtot
                    self.gpu_engines = {"GPU": util}
                    self.gpu_history.append(util)
                    self.gpu_updated_at = time.time()
            except Exception:
                pass
            self._stop.wait(1.0)

    def _run_wsl2_typeperf(self) -> None:
        cmd = [
            str(_TYPEPERF_EXE),
            "-si", "2",
            "-sc", "15",
            r"\GPU Engine(*)\Utilization Percentage",
            r"\GPU Adapter Memory(*)\Shared Usage",
            r"\GPU Adapter Memory(*)\Dedicated Usage",
        ]
        while not self._stop.is_set():
            samples_seen = 0
            try:
                proc = subprocess.Popen(
                    cmd,
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.DEVNULL,
                    text=True,
                    errors="replace",
                )
            except OSError:
                break
            with self._gpu_proc_lock:
                self._gpu_proc = proc

            eng_cols: list[tuple[int, str, str]] = []
            shared_cols: list[int] = []
            ded_cols: list[int] = []
            header_parsed = False

            try:
                assert proc.stdout is not None
                for raw_line in proc.stdout:
                    if self._stop.is_set():
                        break
                    line = raw_line.strip()
                    if not line:
                        continue
                    if not header_parsed and line.startswith('"(PDH-CSV'):
                        cols = next(csv.reader([line]), [])
                        for idx, col in enumerate(cols[1:], start=1):
                            if "Utilization Percentage" in col:
                                m = _TYPEPERF_ENGINE_RE.search(col)
                                if m:
                                    luid = m.group(1)
                                    eng = m.group(2).strip() or "Other"
                                    eng_cols.append((idx, luid, eng))
                            elif "\\Shared Usage" in col:
                                shared_cols.append(idx)
                            elif "\\Dedicated Usage" in col:
                                ded_cols.append(idx)
                        header_parsed = True
                        continue
                    if not header_parsed:
                        continue
                    if not line.startswith('"'):
                        continue
                    row = next(csv.reader([line]), [])
                    if len(row) < 2 or not _TYPEPERF_TS_RE.match(row[0]):
                        continue

                    per_luid_eng: dict[tuple[str, str], float] = {}
                    for idx, luid, eng in eng_cols:
                        if idx >= len(row):
                            continue
                        try:
                            val = float(row[idx])
                        except ValueError:
                            continue
                        if val > 0.0:
                            key = (luid, eng)
                            per_luid_eng[key] = per_luid_eng.get(key, 0.0) + val

                    engines: dict[str, float] = {}
                    for (_, eng), total in per_luid_eng.items():
                        clamped = round(min(100.0, total), 1)
                        if clamped > engines.get(eng, 0.0):
                            engines[eng] = clamped
                    # Keep key engines visible even when idle at 0%.
                    for keep in ("3D", "Copy", "VideoDecode", "VideoProcessing"):
                        engines.setdefault(keep, 0.0)

                    shared_bytes = 0.0
                    for idx in shared_cols:
                        if idx < len(row):
                            try:
                                v = float(row[idx])
                                if v > 0.0:
                                    shared_bytes += v
                            except ValueError:
                                pass
                    ded_bytes = 0.0
                    for idx in ded_cols:
                        if idx < len(row):
                            try:
                                v = float(row[idx])
                                if v > 0.0:
                                    ded_bytes += v
                            except ValueError:
                                pass

                    util_pct = round(min(100.0, max(engines.values(), default=0.0)), 1)
                    with self._lock:
                        self.gpu_source = "wsl2-typeperf"
                        self.gpu_util_pct = util_pct
                        self.gpu_engines = dict(sorted(engines.items(), key=lambda kv: (-kv[1], kv[0])))
                        self.gpu_mem_shared_mb = round(shared_bytes / 1048576.0, 1)
                        self.gpu_mem_dedicated_mb = round(ded_bytes / 1048576.0, 1)
                        self.gpu_history.append(util_pct)
                        self.gpu_updated_at = time.time()
                    samples_seen += 1
            finally:
                with self._gpu_proc_lock:
                    if self._gpu_proc is proc:
                        self._gpu_proc = None
                if proc.poll() is None:
                    try:
                        proc.terminate()
                        proc.wait(timeout=2)
                    except Exception:
                        try:
                            proc.kill()
                        except Exception:
                            pass

            if self._stop.is_set():
                break
            if samples_seen == 0:
                # Transient PDH / interop failure — retry with backoff instead of dying permanently.
                with self._lock:
                    if self.gpu_source == "wsl2-typeperf":
                        self.gpu_source = "egl+proc"
                self._stop.wait(5.0)
                continue
            self._stop.wait(0.2)

    def _gpu_loop(self) -> None:
        self._maybe_probe_egl()
        if self._stop.is_set():
            return

        nvsmi = _find_nvidia_smi()
        if nvsmi:
            self._run_nvidia_smi(nvsmi)
            return

        drm_dev = _find_drm_busy_node()
        if drm_dev is not None:
            self._run_drm_sysfs(drm_dev)
            return

        if _TYPEPERF_EXE.exists() and os.access(_TYPEPERF_EXE, os.X_OK):
            self._run_wsl2_typeperf()
            return

        # Fallback: periodically retry EGL probe if render_cli was built after dashboard started.
        while not self._stop.is_set():
            self._maybe_probe_egl()
            self._stop.wait(30.0)

    def snapshot(self, active_procs: list[dict]) -> dict:
        gpu_procs = [
            {"pid": p["pid"], "name": p["name"], "rss_mb": p["rss_mb"]}
            for p in active_procs
            if p.get("name") in ("render_cli", "render_cli.exe", "raytracer", "raytracer.exe")
        ]
        with self._lock:
            egl = dict(self.egl_info)
            renderer = self.gpu_name or egl.get("renderer") or ("WSL2 /dev/dxg GPU" if self.has_dxg else "Unknown GPU")
            return {
                "cpu": {
                    "model": self.cpu_model,
                    "cores": self.cpu_cores,
                    "total_pct": self.cpu_total_pct,
                    "user_pct": self.cpu_user_pct,
                    "sys_pct": self.cpu_sys_pct,
                    "iowait_pct": self.cpu_iowait_pct,
                    "loadavg": list(self.cpu_loadavg),
                    "per_core": list(self.cpu_per_core),
                    "history": list(self.cpu_history),
                },
                "mem": dict(self.mem),
                "gpu": {
                    "renderer": renderer,
                    "source": self.gpu_source,
                    "egl_compiled": egl.get("egl_compiled", False),
                    "gpu_available": egl.get("gpu_available", False),
                    "has_compute": egl.get("has_compute", False),
                    "has_dxg": self.has_dxg,
                    "drm_nodes": list(self.drm_nodes),
                    "util_pct": self.gpu_util_pct,
                    "engines": dict(self.gpu_engines),
                    "mem_shared_mb": self.gpu_mem_shared_mb,
                    "mem_dedicated_mb": self.gpu_mem_dedicated_mb,
                    "mem_total_mb": self.gpu_mem_total_mb,
                    "temp_c": self.gpu_temp_c,
                    "history": list(self.gpu_history),
                    "updated_at": self.gpu_updated_at,
                    "active_procs": gpu_procs,
                },
            }


_FRAME_NUM_RE = re.compile(r"(\d+)$")


def _find_latest_video_frames(limit: int = 2) -> list[tuple[int, float, pathlib.Path]]:
    """Return up to `limit` newest PPM frames under build/video_frames/*/*.ppm."""
    if not VIDEO_FRAMES_DIR.exists():
        return []
    found: list[tuple[int, float, pathlib.Path]] = []
    try:
        for p in VIDEO_FRAMES_DIR.glob("*/*.ppm"):
            try:
                st = p.stat()
            except OSError:
                continue
            if st.st_size > 16:
                found.append((st.st_mtime_ns, st.st_mtime, p))
    except OSError:
        return []
    found.sort(key=lambda item: item[0], reverse=True)
    return found[:limit]


def _read_ppm_dims(path: pathlib.Path) -> tuple[int, int]:
    """Read (width, height) from binary P6 PPM header without decoding pixels."""
    try:
        with path.open("rb") as f:
            head = f.read(128)
    except OSError:
        return (0, 0)
    if not head.startswith(b"P6"):
        return (0, 0)
    i = 2
    n = len(head)
    tokens: list[bytes] = []
    while len(tokens) < 3 and i < n:
        while i < n and head[i] in b" \t\r\n":
            i += 1
        if i < n and head[i] == ord("#"):
            while i < n and head[i] != ord("\n"):
                i += 1
            continue
        start = i
        while i < n and head[i] not in b" \t\r\n#":
            i += 1
        if i > start:
            tokens.append(head[start:i])
    if len(tokens) < 3:
        return (0, 0)
    try:
        return (int(tokens[0]), int(tokens[1]))
    except ValueError:
        return (0, 0)


def _read_png_dims(path: pathlib.Path) -> tuple[int, int]:
    """Read (width, height) from PNG IHDR header without decoding pixels."""
    try:
        with path.open("rb") as f:
            head = f.read(24)
    except OSError:
        return (0, 0)
    if len(head) < 24 or head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return (0, 0)
    w = int.from_bytes(head[16:20], "big")
    h = int.from_bytes(head[20:24], "big")
    return (w, h)


def _find_latest_rendered_png() -> tuple[int, float, pathlib.Path] | None:
    best: tuple[int, float, pathlib.Path] | None = None
    for d in (ROOT / "render" / "current-images", ROOT / "build" / "taipei"):
        if not d.exists():
            continue
        try:
            for p in d.glob("*.png"):
                try:
                    st = p.stat()
                except OSError:
                    continue
                if st.st_size > 16 and (best is None or st.st_mtime_ns > best[0]):
                    best = (st.st_mtime_ns, st.st_mtime, p)
        except OSError:
            continue
    return best


class DashboardState:
    def __init__(self, extra_log_dirs: list[pathlib.Path]) -> None:
        self.extra_log_dirs = [d for d in extra_log_dirs if d.exists()]
        self.jobs: dict[str, JobRecord] = {}
        self.job_counter = 0
        self.lock = threading.Lock()
        self.repo_cache: dict = {}
        self.repo_cache_at = 0.0
        self._live_png_lock = threading.Lock()
        self._live_png_key: tuple[str, int] = ("", -1)
        self._live_png_bytes = b""
        self._live_png_dims: tuple[int, int] = (0, 0)
        self._last_active_progress: dict | None = None
        BUILD_LOG_DIR.mkdir(parents=True, exist_ok=True)
        self.monitor = SystemMonitor()

    def _resolve_live_candidates(self) -> list[tuple[str, int, float, pathlib.Path]]:
        """Return candidate (kind, mtime_ns, mtime, path) ordered newest-first,
        prioritizing an actively updating halfway live_preview.ppm."""
        cands: list[tuple[str, int, float, pathlib.Path]] = []
        active_live: tuple[str, int, float, pathlib.Path] | None = None
        try:
            st = LIVE_PREVIEW_PPM.stat()
            if st.st_size > 16:
                cand = ("live", st.st_mtime_ns, st.st_mtime, LIVE_PREVIEW_PPM)
                if (time.time() - st.st_mtime) < 15.0 and read_live_meta(LIVE_PREVIEW_PPM).get("active"):
                    active_live = cand
                else:
                    cands.append(cand)
        except OSError:
            pass
        for mtime_ns, mtime, p in _find_latest_video_frames(2):
            cands.append(("video", mtime_ns, mtime, p))
        latest_png = _find_latest_rendered_png()
        if latest_png is not None:
            cands.append(("png", latest_png[0], latest_png[1], latest_png[2]))
        cands.sort(key=lambda item: item[1], reverse=True)
        if active_live is not None:
            cands.insert(0, active_live)
        return cands

    def resolve_live_preview(self, active_progress: dict | None = None) -> dict:
        prog = active_progress if active_progress is not None else self._last_active_progress
        cands = self._resolve_live_candidates()
        if not cands:
            meta = read_live_meta(LIVE_PREVIEW_PPM)
            meta.setdefault("unit", "SPP")
            return meta
        kind, mtime_ns, mtime, path = cands[0]
        if kind == "live":
            meta = read_live_meta(LIVE_PREVIEW_PPM)
            meta.setdefault("unit", "SPP")
            meta["key"] = f"live:{path.name}:{mtime_ns}"
            return meta
        if kind == "png":
            w, h = _read_png_dims(path)
            return {
                "available": True,
                "scene": path.stem,
                "width": w,
                "height": h,
                "done": 1,
                "total": 1,
                "pct": 100.0,
                "elapsed_s": 0.0,
                "eta_s": 0.0,
                "backend": "Latest Render",
                "unit": "render",
                "active": False,
                "mtime": mtime,
                "mtime_ns": mtime_ns,
                "key": f"png:{path.name}:{mtime_ns}",
            }
        # Video frame fallback when render_cli is writing build/video_frames/*/*.ppm directly
        with self._live_png_lock:
            cached_dims = self._live_png_dims if self._live_png_key[0] == str(path) else (0, 0)
        w, h = cached_dims if cached_dims[0] > 0 else _read_ppm_dims(path)
        active = (time.time() - mtime) < 15.0
        done = 0
        total = 0
        pct = 0.0
        elapsed_s = 0.0
        eta_s = 0.0
        if isinstance(prog, dict) and prog.get("stage") == "render_video":
            done = int(prog.get("done") or 0)
            total = int(prog.get("total") or 0)
            pct = float(prog.get("pct") or 0.0)
            elapsed_s = float(prog.get("elapsed_s") or 0.0)
            eta_s = float(prog.get("eta_s") or 0.0)
        else:
            m = _FRAME_NUM_RE.search(path.stem)
            if m:
                done = int(m.group(1)) + 1
        return {
            "available": True,
            "scene": f"{path.parent.name} · {path.stem}",
            "width": w,
            "height": h,
            "done": done,
            "total": total,
            "pct": pct,
            "elapsed_s": elapsed_s,
            "eta_s": eta_s,
            "backend": "Video Render",
            "unit": "frames",
            "active": active,
            "mtime": mtime,
            "mtime_ns": mtime_ns,
            "key": f"video:{path.name}:{mtime_ns}",
        }

    def get_live_preview_png(self) -> bytes | None:
        cands = self._resolve_live_candidates()
        if not cands:
            return None
        for kind, mtime_ns, _mtime, path in cands:
            key = (str(path), mtime_ns)
            with self._live_png_lock:
                if self._live_png_key == key and self._live_png_bytes:
                    return self._live_png_bytes
            if kind == "png":
                try:
                    png = path.read_bytes()
                except OSError:
                    continue
                if len(png) <= 16:
                    continue
                w, h = _read_png_dims(path)
                with self._live_png_lock:
                    self._live_png_key = key
                    self._live_png_bytes = png
                    self._live_png_dims = (w, h)
                return png
            parsed = read_ppm_rgb(path)
            if parsed is None:
                continue  # file may be mid-write; fall back to previous completed frame
            w, h, rgb = parsed
            png = encode_png_rgb(w, h, rgb)
            with self._live_png_lock:
                self._live_png_key = key
                self._live_png_bytes = png
                self._live_png_dims = (w, h)
            return png
        with self._live_png_lock:
            return self._live_png_bytes or None

    def shutdown(self) -> None:
        self.monitor.stop()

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
            for name in ("raytracer", "raytracer.exe", "render_cli", "render_cli.exe", "pack_rtb")
        }
        assets = {
            "showcase_rtb": _file_info(ROOT / "assets" / "taipei" / "taipei_city.rtb"),
            "showcase_rtg": _file_info(ROOT / "assets" / "taipei" / "taipei_ground.rtg"),
            "full_rtp": _file_info(ROOT / "assets" / "taipei" / "taipei_city.rtp"),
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
            active = (now - mtime) < 15.0
            out.append({
                "id": key,
                "name": fp.name,
                "size_kb": round(sz / 1024.0, 1),
                "mtime": mtime,
                "active": active,
                "progress": _parse_log_progress(fp, active),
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
        procs = _scan_processes()
        ext_logs = self.list_external_logs()
        active_progress = None
        for j in jobs_list:
            if j["status"] == "running" and j.get("progress"):
                active_progress = {"source_kind": "job", "source_id": j["id"], "title": j["label"], **j["progress"]}
                break
        if active_progress is None:
            for l in ext_logs:
                if l["active"] and l.get("progress"):
                    active_progress = {"source_kind": "ext", "source_id": l["id"], "title": l["name"], **l["progress"]}
                    break
        if active_progress is None and procs:
            p0 = procs[0]
            active_progress = {
                "source_kind": "proc",
                "source_id": str(p0["pid"]),
                "title": p0["name"],
                "stage": "running",
                "done": 0,
                "total": 0,
                "pct": None,
                "elapsed_s": None,
                "eta_s": None,
                "label": p0["cmdline"][:100],
                "indeterminate": True,
                "source": "proc",
            }
        self._last_active_progress = active_progress
        return {
            "ts": time.time(),
            "repo": self.get_repo_info(),
            "system": self.monitor.snapshot(procs),
            "active_progress": active_progress,
            "live_preview": self.resolve_live_preview(active_progress),
            "processes": procs,
            "jobs": jobs_list[:20],
            "external_logs": ext_logs,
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
  .tel-top { display: flex; justify-content: space-between; align-items: flex-start; gap: 12px; margin-bottom: 10px; }
  .tel-big { font-size: 30px; font-weight: 700; line-height: 1; font-variant-numeric: tabular-nums; letter-spacing: -0.02em; }
  .tel-sub { color: var(--muted); font-size: 11.5px; margin-top: 4px; }
  .tel-meta { text-align: right; display: grid; gap: 3px; justify-items: end; }
  .spark { width: 100%; height: 64px; background: #0a0e16; border: 1px solid #1f2a3e; border-radius: 6px; display: block; }
  .cores { display: grid; grid-template-columns: repeat(auto-fit, minmax(46px, 1fr)); gap: 6px; margin-top: 10px; }
  .core-box { background: #0d121c; border: 1px solid #1f293b; border-radius: 5px; padding: 4px 5px; font-size: 10.5px; font-variant-numeric: tabular-nums; }
  .core-head { display: flex; justify-content: space-between; color: var(--muted); margin-bottom: 3px; }
  .bar-bg { height: 6px; background: #182132; border-radius: 999px; overflow: hidden; }
  .bar-fill { height: 100%; border-radius: 999px; transition: width 0.35s ease; }
  .mem-row { margin-top: 10px; }
  .mem-head { display: flex; justify-content: space-between; align-items: center; font-size: 11.5px; margin-bottom: 4px; }
  .eng-grid { display: flex; flex-wrap: wrap; gap: 6px; margin-top: 10px; }
  .eng-pill { background: #0d121c; border: 1px solid #223047; border-radius: 6px; padding: 4px 8px; font-size: 11px; min-width: 96px; font-variant-numeric: tabular-nums; }
  .eng-head { display: flex; justify-content: space-between; gap: 6px; margin-bottom: 3px; }
  .prog-bar-lg { height: 10px; background: #182132; border-radius: 999px; overflow: hidden; margin: 8px 0 6px; }
  .prog-bar-sm { height: 5px; background: #182132; border-radius: 999px; overflow: hidden; margin: 5px 0 3px; }
  .prog-fill { height: 100%; border-radius: 999px; background: linear-gradient(90deg, #3b82f6, #34d399); transition: width 0.35s ease; }
  @keyframes progIndet { 0% { transform: translateX(-100%); } 100% { transform: translateX(250%); } }
  .prog-fill.indet { width: 40% !important; animation: progIndet 1.4s ease-in-out infinite; }
  .prog-meta { display: flex; flex-wrap: wrap; justify-content: space-between; gap: 8px; font-size: 11.5px; font-variant-numeric: tabular-nums; }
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
    <span class="pill" id="cpuPill">CPU --%</span>
    <span class="pill" id="gpuPill">GPU --</span>
    <span class="pill run" id="taskProgPill" style="display:none"></span>
  </div>
  <div class="actions">
    <a class="btn" href="/live" target="_blank">Pop Out Live</a>
    <a class="btn" href="/web/videos.html" target="_blank">Demo Videos</a>
    <a class="btn" href="/web/heroes.html" target="_blank">Hero Catalog</a>
    <a class="btn primary" href="/web/" target="_blank">Open Web Preview</a>
    <button id="pauseBtn" type="button">Pause Auto-Refresh</button>
    <span class="muted" id="updTxt">—</span>
  </div>
</header>

<main>
  <div class="grid2">
    <div class="card">
      <h2>
        <span>Live CPU &amp; Memory</span>
        <span class="muted" id="cpuLoadTxt">load —</span>
      </h2>
      <div class="body">
        <div class="tel-top">
          <div>
            <div class="tel-big" id="cpuPctBig" style="color:var(--ok)">--%</div>
            <div class="tel-sub" id="cpuModelTxt">Detecting CPU...</div>
          </div>
          <div class="tel-meta">
            <span class="pill" id="cpuBreakPill">usr -- · sys -- · io --</span>
            <span class="muted" id="cpuCoresTxt">— cores</span>
          </div>
        </div>
        <svg class="spark" id="cpuSpark" viewBox="0 0 300 64" preserveAspectRatio="none"></svg>
        <div class="cores" id="cpuCoresGrid"></div>
        <div class="mem-row">
          <div class="mem-head">
            <span><b>RAM</b> <span class="muted" id="ramTxt">—</span></span>
            <span class="muted" id="swapTxt"></span>
          </div>
          <div class="bar-bg"><div class="bar-fill" id="ramBar" style="width:0%;background:var(--accent)"></div></div>
        </div>
      </div>
    </div>

    <div class="card">
      <h2>
        <span>Live GPU Status</span>
        <span class="actions" style="gap:5px">
          <span class="pill" id="gpuModePill">EGL</span>
          <span class="pill" id="gpuSrcPill">probe</span>
        </span>
      </h2>
      <div class="body">
        <div class="tel-top">
          <div>
            <div class="tel-big" id="gpuPctBig" style="color:var(--ok)">--</div>
            <div class="tel-sub" id="gpuNameTxt">Detecting GPU...</div>
          </div>
          <div class="tel-meta">
            <span class="pill" id="gpuActivePill">Idle</span>
            <span class="muted" id="gpuMemTxt">VRAM —</span>
          </div>
        </div>
        <svg class="spark" id="gpuSpark" viewBox="0 0 300 64" preserveAspectRatio="none"></svg>
        <div class="eng-grid" id="gpuEnginesGrid"></div>
        <div class="tel-sub" id="gpuFootTxt" style="margin-top:8px"></div>
      </div>
    </div>
  </div>

  <div class="card" id="activeProgCard" style="display:none">
    <h2>
      <span id="activeProgTitle">Active Task Progress</span>
      <span class="actions" style="gap:6px">
        <span class="pill run" id="activeProgPct">—</span>
        <button type="button" id="activeProgTailBtn" style="padding:3px 9px;font-size:11px;display:none">Tail Log</button>
      </span>
    </h2>
    <div class="body">
      <div class="prog-bar-lg"><div class="prog-fill" id="activeProgFill" style="width:0%"></div></div>
      <div class="prog-meta">
        <span id="activeProgLabel" class="muted">Running...</span>
        <span id="activeProgTime" class="muted"></span>
      </div>
    </div>
  </div>

  <div class="card" id="livePreviewCard">
    <h2>
      <span>Live Halfway Render Preview</span>
      <span class="actions" style="gap:6px">
        <span class="pill" id="livePill">WAITING</span>
        <span class="muted" id="liveSceneTxt"></span>
        <a class="btn" href="/live" target="_blank" style="padding:3px 9px;font-size:11px">Pop Out Live Window</a>
      </span>
    </h2>
    <div class="body">
      <div style="display:flex;flex-wrap:wrap;gap:14px;align-items:center">
        <div style="flex:1 1 360px;max-width:640px;background:#06090f;border:1px solid var(--border);border-radius:8px;overflow:hidden;aspect-ratio:16/9;display:flex;align-items:center;justify-content:center">
          <img id="liveImg" alt="Live render preview" style="width:100%;height:100%;object-fit:contain;display:none;cursor:pointer" onclick="openModal(this.src, document.getElementById('liveSceneTxt').textContent || 'Live Preview')">
          <span id="liveEmpty" class="muted" style="padding:12px;text-align:center">No live preview yet — run <code>make preview-taipei-views</code> or <code>render_cli --live-ppm build/live_preview.ppm</code></span>
        </div>
        <div style="flex:1 1 220px;min-width:210px">
          <div class="muted" id="liveMetaTxt">—</div>
          <div class="prog-bar-lg"><div class="prog-fill" id="liveFill" style="width:0%"></div></div>
          <div class="prog-meta">
            <span id="liveSppTxt" class="muted">0 / 0 SPP (0.0%)</span>
            <span id="liveTimeTxt" class="muted">Elapsed 0.0s · ETA —</span>
          </div>
        </div>
      </div>
    </div>
  </div>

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
        <button type="button" onclick="runAction('taipei-full')">taipei-full (126k)</button>
        <button type="button" onclick="runAction('preview-taipei')">Preview Taipei (64 SPP)</button>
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
let lastLiveKey = '';
let liveLoading = false;

function fmtSecShort(s) {
  if (!isFinite(s) || s < 0) return '—';
  if (s >= 60) return `${Math.floor(s/60)}m ${Math.round(s%60)}s`;
  return `${s.toFixed(1)}s`;
}

function updateLivePreview(lv) {
  if (!lv) return;
  const pill = document.getElementById('livePill');
  if (lv.active) { pill.textContent = 'LIVE'; pill.className = 'pill run'; }
  else if (lv.available) { pill.textContent = 'DONE'; pill.className = 'pill ok'; }
  else { pill.textContent = 'WAITING'; pill.className = 'pill'; }
  document.getElementById('liveSceneTxt').textContent = lv.scene || '';
  document.getElementById('liveMetaTxt').textContent = lv.width ? `${lv.width}x${lv.height} · ${lv.backend || '—'}` : '—';
  const pct = Number(lv.pct || 0);
  document.getElementById('liveFill').style.width = `${Math.max(0, Math.min(100, pct))}%`;
  const unit = lv.unit || 'SPP';
  document.getElementById('liveSppTxt').textContent = lv.total
    ? `${lv.done || 0} / ${lv.total} ${unit} (${pct.toFixed(1)}%)`
    : `${lv.done || 0} ${unit}`;
  document.getElementById('liveTimeTxt').textContent = `Elapsed ${fmtSecShort(Number(lv.elapsed_s || 0))} · ETA ${lv.active ? fmtSecShort(Number(lv.eta_s || 0)) : '0.0s'}`;
  const key = lv.key || String(lv.mtime_ns || lv.mtime || '');
  if (lv.available && !liveLoading && key && key !== lastLiveKey) {
    liveLoading = true;
    const im = new Image();
    im.onload = () => {
      const el = document.getElementById('liveImg');
      el.src = im.src;
      el.style.display = 'block';
      document.getElementById('liveEmpty').style.display = 'none';
      lastLiveKey = key;
      liveLoading = false;
    };
    im.onerror = () => { liveLoading = false; };
    im.src = `/live-preview.png?t=${encodeURIComponent(key)}`;
  }
}

function fmtAge(ts) {
  const s = Math.max(0, Math.round(Date.now() / 1000 - ts));
  if (s < 60) return s + 's ago';
  if (s < 3600) return Math.round(s / 60) + 'm ago';
  return Math.round(s / 3600) + 'h ago';
}

function fmtDur(sec) {
  if (sec == null || !isFinite(sec)) return '—';
  const s = Math.max(0, Math.round(Number(sec)));
  if (s < 60) return s + 's';
  const m = Math.floor(s / 60);
  if (m < 60) return `${m}m ${String(s % 60).padStart(2, '0')}s`;
  const h = Math.floor(m / 60);
  return `${h}h ${String(m % 60).padStart(2, '0')}m`;
}

function miniProgHtml(p) {
  if (!p) return '';
  if (p.indeterminate || p.pct == null) {
    return `<div class="prog-bar-sm"><div class="prog-fill indet"></div></div><div class="muted">${esc(p.label || 'Running...')}</div>`;
  }
  const bits = [`${Number(p.pct).toFixed(1)}%`];
  if (p.eta_s != null && p.eta_s > 0.4) bits.push(`ETA ${fmtDur(p.eta_s)}`);
  return `<div class="prog-bar-sm"><div class="prog-fill" style="width:${Math.min(100, Number(p.pct))}%"></div></div><div class="prog-meta"><span class="muted">${esc(p.label || '')}</span><span class="muted">${bits.join(' · ')}</span></div>`;
}

function updateActiveProgress(ap) {
  const card = document.getElementById('activeProgCard');
  const pill = document.getElementById('taskProgPill');
  if (!ap) {
    card.style.display = 'none';
    pill.style.display = 'none';
    return;
  }
  card.style.display = '';
  pill.style.display = '';
  const hasPct = !ap.indeterminate && ap.pct != null;
  const pctTxt = hasPct ? `${Number(ap.pct).toFixed(1)}%` : 'Running';
  const etaTxt = (ap.eta_s != null && ap.eta_s > 0.4) ? `ETA ${fmtDur(ap.eta_s)}` : (hasPct && ap.pct >= 99.9 ? 'finishing' : '');
  pill.textContent = etaTxt ? `${pctTxt} · ${etaTxt}` : pctTxt;
  document.getElementById('activeProgTitle').textContent = `Active Task — ${ap.title || ap.stage || 'Running'}`;
  document.getElementById('activeProgPct').textContent = pctTxt;
  const fill = document.getElementById('activeProgFill');
  if (hasPct) {
    fill.classList.remove('indet');
    fill.style.width = `${Math.min(100, Number(ap.pct))}%`;
  } else {
    fill.classList.add('indet');
  }
  document.getElementById('activeProgLabel').textContent = ap.label || '';
  const tBits = [];
  if (ap.elapsed_s != null) tBits.push(`elapsed ${fmtDur(ap.elapsed_s)}`);
  if (etaTxt) tBits.push(etaTxt);
  document.getElementById('activeProgTime').textContent = tBits.join(' · ');
  const btn = document.getElementById('activeProgTailBtn');
  if (ap.source_kind === 'job' || ap.source_kind === 'ext') {
    btn.style.display = '';
    btn.onclick = () => selectLog(ap.source_kind, ap.source_id);
  } else {
    btn.style.display = 'none';
  }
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

function pctColor(p) {
  if (p >= 85) return '#f87171';
  if (p >= 60) return '#fbbf24';
  return '#34d399';
}

function pctTone(p) {
  if (p >= 85) return 'err';
  if (p >= 60) return 'warn';
  return 'ok';
}

function fmtMb(mb) {
  if (mb == null) return '—';
  return mb >= 1024 ? (mb / 1024).toFixed(2) + ' GB' : Math.round(mb) + ' MB';
}

function renderSparkline(svgEl, samples, color, emptyLabel) {
  const W = 300, H = 64, pad = 3;
  const grid = `<line x1="0" y1="${H*0.25}" x2="${W}" y2="${H*0.25}" stroke="#1a2333" stroke-width="1"/>` +
               `<line x1="0" y1="${H*0.50}" x2="${W}" y2="${H*0.50}" stroke="#1f2b3f" stroke-width="1"/>` +
               `<line x1="0" y1="${H*0.75}" x2="${W}" y2="${H*0.75}" stroke="#1a2333" stroke-width="1"/>`;
  if (!samples || samples.length === 0) {
    svgEl.innerHTML = grid + `<text x="${W/2}" y="${H/2+4}" fill="#6c7f99" font-size="11" text-anchor="middle">${esc(emptyLabel || 'Sampling...')}</text>`;
    return;
  }
  const n = Math.max(samples.length, 2);
  const step = W / (n - 1);
  const pts = (samples.length === 1 ? [samples[0], samples[0]] : samples).map((v, i) => {
    const clamped = Math.max(0, Math.min(100, Number(v) || 0));
    const x = (i * step).toFixed(1);
    const y = (H - pad - (clamped / 100) * (H - pad * 2)).toFixed(1);
    return `${x},${y}`;
  });
  const line = pts.join(' ');
  const area = `0,${H} ${line} ${W},${H}`;
  svgEl.innerHTML = grid +
    `<polygon points="${area}" fill="${color}" fill-opacity="0.18"/>` +
    `<polyline points="${line}" fill="none" stroke="${color}" stroke-width="1.8" stroke-linejoin="round" stroke-linecap="round"/>`;
}

function updateSystemTelemetry(sys) {
  if (!sys) return;
  const cpu = sys.cpu || {};
  const mem = sys.mem || {};
  const gpu = sys.gpu || {};

  const cpuPct = Number(cpu.total_pct || 0);
  const cp = document.getElementById('cpuPill');
  cp.textContent = `CPU ${cpuPct.toFixed(0)}%`;
  cp.className = 'pill ' + pctTone(cpuPct);

  const bigC = document.getElementById('cpuPctBig');
  bigC.textContent = `${cpuPct.toFixed(1)}%`;
  bigC.style.color = pctColor(cpuPct);
  document.getElementById('cpuModelTxt').textContent = cpu.model || 'Unknown CPU';
  document.getElementById('cpuCoresTxt').textContent = `${cpu.cores || 1} logical cores`;
  document.getElementById('cpuBreakPill').textContent = `usr ${Number(cpu.user_pct||0).toFixed(0)}% · sys ${Number(cpu.sys_pct||0).toFixed(0)}% · io ${Number(cpu.iowait_pct||0).toFixed(0)}%`;
  const la = cpu.loadavg || [];
  document.getElementById('cpuLoadTxt').textContent = la.length === 3 ? `load ${la[0]} / ${la[1]} / ${la[2]}` : 'load —';

  renderSparkline(document.getElementById('cpuSpark'), cpu.history, pctColor(cpuPct), 'Sampling /proc/stat...');
  document.getElementById('cpuCoresGrid').innerHTML = (cpu.per_core || []).map(c => {
    const col = pctColor(c.pct);
    return `<div class="core-box"><div class="core-head"><span>C${c.core}</span><span>${Math.round(c.pct)}%</span></div><div class="bar-bg"><div class="bar-fill" style="width:${Math.min(100, c.pct)}%;background:${col}"></div></div></div>`;
  }).join('');

  const memPct = Number(mem.used_pct || 0);
  document.getElementById('ramTxt').textContent = `${fmtMb(mem.used_mb)} / ${fmtMb(mem.total_mb)} (${memPct.toFixed(1)}%)`;
  document.getElementById('swapTxt').textContent = (mem.swap_total_mb > 0) ? `Swap ${fmtMb(mem.swap_used_mb)} / ${fmtMb(mem.swap_total_mb)}` : '';
  const rb = document.getElementById('ramBar');
  rb.style.width = `${Math.min(100, memPct)}%`;
  rb.style.background = memPct >= 85 ? '#f87171' : (memPct >= 70 ? '#fbbf24' : '#4f9cf9');

  // GPU
  const hasUtil = gpu.util_pct !== null && gpu.util_pct !== undefined;
  const gActiveProcs = gpu.active_procs || [];
  const gp = document.getElementById('gpuPill');
  const bigG = document.getElementById('gpuPctBig');
  if (hasUtil) {
    const gVal = Number(gpu.util_pct);
    gp.textContent = `GPU ${gVal.toFixed(0)}%`;
    gp.className = 'pill ' + pctTone(gVal);
    bigG.textContent = `${gVal.toFixed(1)}%`;
    bigG.style.color = pctColor(gVal);
  } else if (gActiveProcs.length > 0) {
    gp.textContent = 'GPU BUSY';
    gp.className = 'pill run';
    bigG.textContent = 'ACTIVE';
    bigG.style.color = '#93c5fd';
  } else {
    gp.textContent = 'GPU IDLE';
    gp.className = 'pill ok';
    bigG.textContent = 'IDLE';
    bigG.style.color = '#34d399';
  }

  document.getElementById('gpuNameTxt').textContent = gpu.renderer || 'Unknown GPU';
  const modePill = document.getElementById('gpuModePill');
  if (gpu.gpu_available && gpu.has_compute) { modePill.textContent = 'EGL Compute'; modePill.className = 'pill ok'; }
  else if (gpu.gpu_available) { modePill.textContent = 'EGL FBO'; modePill.className = 'pill ok'; }
  else if (gpu.has_dxg) { modePill.textContent = 'WSL2 /dev/dxg'; modePill.className = 'pill warn'; }
  else { modePill.textContent = 'CPU Fallback'; modePill.className = 'pill warn'; }

  document.getElementById('gpuSrcPill').textContent = gpu.source || 'egl+proc';
  const gap = document.getElementById('gpuActivePill');
  if (gActiveProcs.length > 0) {
    gap.textContent = `Busy: ${gActiveProcs.map(p => `${p.name} (${p.pid})`).join(', ')}`;
    gap.className = 'pill run';
  } else {
    gap.textContent = 'No active GPU render';
    gap.className = 'pill';
  }

  const memParts = [];
  if (gpu.mem_dedicated_mb != null && gpu.mem_total_mb != null) memParts.push(`VRAM ${fmtMb(gpu.mem_dedicated_mb)} / ${fmtMb(gpu.mem_total_mb)}`);
  else {
    if (gpu.mem_shared_mb != null) memParts.push(`Shared ${fmtMb(gpu.mem_shared_mb)}`);
    if (gpu.mem_dedicated_mb != null && gpu.mem_dedicated_mb > 0) memParts.push(`Ded ${fmtMb(gpu.mem_dedicated_mb)}`);
  }
  if (gpu.temp_c != null) memParts.push(`${gpu.temp_c}°C`);
  document.getElementById('gpuMemTxt').textContent = memParts.length ? memParts.join(' · ') : 'VRAM —';

  const gCol = hasUtil ? pctColor(Number(gpu.util_pct)) : '#4f9cf9';
  renderSparkline(
    document.getElementById('gpuSpark'),
    gpu.history,
    gCol,
    hasUtil ? 'Sampling GPU...' : 'Host GPU utilization counters unavailable — tracking EGL + active jobs'
  );

  const engEntries = Object.entries(gpu.engines || {}).slice(0, 6);
  document.getElementById('gpuEnginesGrid').innerHTML = engEntries.map(([name, val]) => {
    const v = Number(val || 0);
    return `<div class="eng-pill"><div class="eng-head"><span>${esc(name)}</span><b>${v.toFixed(1)}%</b></div><div class="bar-bg"><div class="bar-fill" style="width:${Math.min(100, v)}%;background:${pctColor(v)}"></div></div></div>`;
  }).join('');

  const footBits = [];
  if (gpu.drm_nodes && gpu.drm_nodes.length) footBits.push(`DRM: ${gpu.drm_nodes.join(', ')}`);
  if (gpu.has_dxg) footBits.push('DirectX passthrough (/dev/dxg)');
  if (gpu.updated_at) footBits.push(`updated ${fmtAge(gpu.updated_at)}`);
  document.getElementById('gpuFootTxt').textContent = footBits.join(' · ');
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

    updateSystemTelemetry(d.system);
    updateActiveProgress(d.active_progress);
    updateLivePreview(d.live_preview);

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
            ${j.status==='running' ? miniProgHtml(j.progress) : ''}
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
            ${l.active ? miniProgHtml(l.progress) : ''}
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
            try:
                self.send_response(code)
                self.send_header("Content-Type", content_type)
                self.send_header("Content-Length", str(len(body)))
                if no_cache:
                    self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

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
                if target.suffix in (".rtb", ".rtg", ".rtp"):
                    ctype = "application/octet-stream"
                content_type = ctype or "application/octet-stream"
                total = target.stat().st_size
                rng = self.headers.get("Range")
                if rng and rng.startswith("bytes="):
                    spec = rng[6:].split(",", 1)[0].strip()
                    parts = spec.split("-", 1)
                    if len(parts) == 2:
                        try:
                            if parts[0] == "":
                                suffix = int(parts[1])
                                start = max(0, total - suffix)
                                end = total - 1
                            else:
                                start = int(parts[0])
                                end = int(parts[1]) if parts[1] else total - 1
                        except ValueError:
                            start, end = -1, -1
                        if 0 <= start <= end and start < total:
                            end = min(end, total - 1)
                            length = end - start + 1
                            with target.open("rb") as f:
                                f.seek(start)
                                data = f.read(length)
                            self.send_response(206)
                            self.send_header("Content-Type", content_type)
                            self.send_header("Accept-Ranges", "bytes")
                            self.send_header("Content-Range", f"bytes {start}-{end}/{total}")
                            self.send_header("Content-Length", str(len(data)))
                            self.send_header("Cache-Control", "no-store")
                            self.end_headers()
                            self.wfile.write(data)
                            return
                        self.send_response(416)
                        self.send_header("Content-Range", f"bytes */{total}")
                        self.send_header("Content-Length", "0")
                        self.end_headers()
                        return
                self.send_response(200)
                self.send_header("Content-Type", content_type)
                self.send_header("Accept-Ranges", "bytes")
                self.send_header("Content-Length", str(total))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                with target.open("rb") as f:
                    shutil.copyfileobj(f, self.wfile)
            except (BrokenPipeError, ConnectionResetError):
                pass
            except OSError:
                self._send_bytes(500, b"Read error", "text/plain")

        def do_GET(self) -> None:
            parsed = urllib.parse.urlparse(self.path)
            path = parsed.path
            qs = urllib.parse.parse_qs(parsed.query)

            if path == "/" or path == "/index.html":
                self._send_bytes(200, DASHBOARD_HTML.encode("utf-8"), "text/html; charset=utf-8")
            elif path == "/live":
                self._send_bytes(200, LIVE_HTML.encode("utf-8"), "text/html; charset=utf-8")
            elif path == "/api/live-preview":
                self._send_json(200, state.resolve_live_preview())
            elif path == "/live-preview.png":
                png = state.get_live_preview_png()
                if not png:
                    self._send_bytes(404, b"No live preview yet", "text/plain")
                    return
                self._send_bytes(200, png, "image/png")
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
            elif path.startswith("/renders/current/"):
                name = urllib.parse.unquote(path[len("/renders/current/") :])
                if "/" in name or ".." in name or not name.endswith(".png"):
                    self._send_bytes(400, b"Bad path", "text/plain")
                    return
                self._serve_safe_file(ROOT / "render" / "current-images", name)
            elif path.startswith("/renders/docs/"):
                name = urllib.parse.unquote(path[len("/renders/docs/") :])
                if "/" in name or ".." in name or not name.endswith(".png"):
                    self._send_bytes(400, b"Bad path", "text/plain")
                    return
                self._serve_safe_file(ROOT / "render" / "current-images", name)
            elif path.startswith("/render/"):
                self._serve_safe_file(ROOT / "render", urllib.parse.unquote(path[len("/render/") :]))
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


class ReusableThreadingHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True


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
            server = ReusableThreadingHTTPServer((args.host, candidate), handler)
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
    finally:
        state.shutdown()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
