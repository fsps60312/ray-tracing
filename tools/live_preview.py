#!/usr/bin/env python3
"""Zero-dependency live halfway-rendered preview window & standalone server.

Usage:
  python3 tools/live_preview.py --ppm build/live_preview.ppm
  python3 tools/live_preview.py --open-only --url http://127.0.0.1:8765/live
"""

from __future__ import annotations

import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import pathlib
import shutil
import subprocess
import sys
import time
import urllib.request
import webbrowser

ROOT = pathlib.Path(__file__).resolve().parent.parent
if str(ROOT / "tools") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools"))

from png_util import encode_png_rgb  # noqa: E402


def read_ppm_rgb(path: pathlib.Path) -> tuple[int, int, bytes] | None:
    """Parse binary P6 PPM bytes -> (width, height, rgb_bytes)."""
    try:
        raw = path.read_bytes()
    except OSError:
        return None
    if len(raw) < 12 or not raw.startswith(b"P6"):
        return None
    i = 2
    n = len(raw)
    tokens: list[bytes] = []
    while len(tokens) < 3 and i < n:
        while i < n and raw[i] in b" \t\r\n":
            i += 1
        if i < n and raw[i] == ord("#"):
            while i < n and raw[i] != ord("\n"):
                i += 1
            continue
        start = i
        while i < n and raw[i] not in b" \t\r\n#":
            i += 1
        if i > start:
            tokens.append(raw[start:i])
    if len(tokens) < 3 or i >= n:
        return None
    # Skip exactly one whitespace byte after maxval.
    i += 1
    try:
        w = int(tokens[0])
        h = int(tokens[1])
        maxv = int(tokens[2])
    except ValueError:
        return None
    if w <= 0 or h <= 0 or maxv != 255:
        return None
    rgb = raw[i:]
    if len(rgb) < w * h * 3:
        return None
    return w, h, rgb[: w * h * 3]


def read_live_meta(ppm_path: pathlib.Path) -> dict:
    meta_path = pathlib.Path(str(ppm_path) + ".json")
    meta: dict = {
        "available": False,
        "scene": "",
        "width": 0,
        "height": 0,
        "done": 0,
        "total": 0,
        "pct": 0.0,
        "elapsed_s": 0.0,
        "eta_s": 0.0,
        "backend": "",
        "active": False,
        "mtime": 0.0,
    }
    try:
        st = ppm_path.stat()
        meta["available"] = st.st_size > 16
        meta["mtime"] = st.st_mtime
        meta["mtime_ns"] = st.st_mtime_ns
    except OSError:
        pass
    try:
        parsed = json.loads(meta_path.read_text(encoding="utf-8"))
        if isinstance(parsed, dict):
            meta.update(parsed)
    except (OSError, json.JSONDecodeError):
        pass
    if meta.get("active") and (time.time() - float(meta.get("mtime") or 0.0)) > 30.0:
        meta["active"] = False
    meta["key"] = f"live:{ppm_path.name}:{meta.get('mtime_ns', 0)}"
    return meta


LIVE_HTML = r"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Live Render Preview</title>
<style>
  :root { --bg: #080b10; --panel: #111622; --border: #243046; --fg: #e6edf5; --muted: #8fa1b9; --ok: #34d399; --run: #60a5fa; }
  * { box-sizing: border-box; }
  html, body { margin: 0; padding: 0; background: var(--bg); color: var(--fg);
    font: 13px/1.4 ui-sans-serif, system-ui, -apple-system, Segoe UI, Roboto, sans-serif;
    min-height: 100vh; display: flex; flex-direction: column; }
  header { display: flex; align-items: center; justify-content: space-between; gap: 10px;
    padding: 10px 14px; background: var(--panel); border-bottom: 1px solid var(--border); }
  .title { font-weight: 700; display: flex; align-items: center; gap: 8px; }
  .pill { padding: 2px 8px; border-radius: 999px; font-size: 11px; font-weight: 600;
    background: #1b2436; border: 1px solid var(--border); color: var(--muted); }
  .muted { color: var(--muted); font-size: 11.5px; }
  .pill.live { background: #132c4c; border-color: #285a96; color: #93c5fd; }
  .pill.done { background: #112e25; border-color: #215b48; color: var(--ok); }
  .stage { flex: 1; display: flex; align-items: center; justify-content: center; padding: 12px; position: relative; }
  img { max-width: 100%; max-height: calc(100vh - 110px); border-radius: 6px; border: 1px solid var(--border);
    background: #040609; box-shadow: 0 12px 32px rgba(0,0,0,0.45); display: none; }
  .empty { color: var(--muted); text-align: center; padding: 24px; }
  footer { padding: 8px 14px 12px; background: var(--panel); border-top: 1px solid var(--border); }
  .bar { height: 8px; background: #182132; border-radius: 999px; overflow: hidden; margin-bottom: 6px; }
  .fill { height: 100%; border-radius: 999px; background: linear-gradient(90deg, #3b82f6, #34d399); transition: width 0.25s ease; }
  .meta { display: flex; flex-wrap: wrap; justify-content: space-between; gap: 8px; color: var(--muted);
    font-size: 11.5px; font-variant-numeric: tabular-nums; }
</style>
</head>
<body>
<header>
  <div class="title">
    <span>Live Render Preview</span>
    <span class="pill" id="statusPill">WAITING</span>
    <span id="sceneTxt" class="muted"></span>
  </div>
  <div class="muted" id="metaRight">—</div>
</header>
<div class="stage">
  <img id="frameImg" alt="Live Halfway Render Preview">
  <div class="empty" id="emptyMsg">Waiting for first preview frame from <code>render_cli --live-ppm</code>...</div>
</div>
<footer>
  <div class="bar"><div class="fill" id="progFill" style="width:0%"></div></div>
  <div class="meta">
    <span id="sppTxt">0 / 0 SPP (0.0%)</span>
    <span id="timeTxt">Elapsed 0.0s · ETA —</span>
  </div>
</footer>
<script>
let lastKey = '';
let loading = false;
function fmtSec(s) {
  if (!isFinite(s) || s < 0) return '—';
  if (s >= 60) return `${Math.floor(s/60)}m ${Math.round(s%60)}s`;
  return `${s.toFixed(1)}s`;
}
async function tick() {
  try {
    const r = await fetch('/api/live-preview', { cache: 'no-store' });
    const d = await r.json();
    const pill = document.getElementById('statusPill');
    if (d.active) { pill.textContent = 'LIVE'; pill.className = 'pill live'; }
    else if (d.available) { pill.textContent = 'DONE'; pill.className = 'pill done'; }
    else { pill.textContent = 'WAITING'; pill.className = 'pill'; }
    document.getElementById('sceneTxt').textContent = d.scene || '';
    document.getElementById('metaRight').textContent = d.width ? `${d.width}x${d.height} · ${d.backend || '—'}` : '—';
    const pct = Number(d.pct || 0);
    document.getElementById('progFill').style.width = `${Math.max(0, Math.min(100, pct))}%`;
    const unit = d.unit || 'SPP';
    document.getElementById('sppTxt').textContent = d.total
      ? `${d.done || 0} / ${d.total} ${unit} (${pct.toFixed(1)}%)`
      : `${d.done || 0} ${unit}`;
    document.getElementById('timeTxt').textContent = `Elapsed ${fmtSec(Number(d.elapsed_s || 0))} · ETA ${d.active ? fmtSec(Number(d.eta_s || 0)) : '0.0s'}`;
    const nextKey = d.key || String(d.mtime_ns || d.mtime || '');
    if (d.available && !loading && nextKey && nextKey !== lastKey) {
      loading = true;
      const im = new Image();
      im.onload = () => {
        const el = document.getElementById('frameImg');
        el.src = im.src;
        el.style.display = 'block';
        document.getElementById('emptyMsg').style.display = 'none';
        lastKey = nextKey;
        loading = false;
      };
      im.onerror = () => { loading = false; };
      im.src = `/live-preview.png?t=${encodeURIComponent(nextKey)}`;
    }
  } catch (e) {}
}
tick();
setInterval(tick, 750);
</script>
</body>
</html>
"""


def _find_app_browser() -> str | None:
    candidates = [
        "/mnt/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
        "/mnt/c/Program Files/Microsoft/Edge/Application/msedge.exe",
        "/mnt/c/Program Files/Google/Chrome/Application/chrome.exe",
        "/mnt/c/Program Files (x86)/Google/Chrome/Application/chrome.exe",
    ]
    for p in candidates:
        if pathlib.Path(p).exists():
            return p
    for name in ("google-chrome", "chromium", "chromium-browser", "microsoft-edge"):
        found = shutil.which(name)
        if found:
            return found
    return None


def open_preview_window(url: str) -> bool:
    """Open URL in a clean frameless app window when possible, never failing in headless runs."""
    app_exe = _find_app_browser()
    if app_exe:
        try:
            subprocess.Popen(
                [app_exe, f"--app={url}", "--window-size=920,620"],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.DEVNULL,
                start_new_session=True,
            )
            return True
        except OSError:
            pass
    for opener in ("wslview", "xdg-open", "open"):
        exe = shutil.which(opener)
        if exe:
            try:
                subprocess.Popen(
                    [exe, url],
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                    start_new_session=True,
                )
                return True
            except OSError:
                pass
    try:
        return bool(webbrowser.open(url, new=1))
    except Exception:
        return False


def _dashboard_reachable(base_url: str) -> bool:
    try:
        with urllib.request.urlopen(f"{base_url.rstrip('/')}/api/live-preview", timeout=0.6) as resp:
            return resp.status == 200
    except Exception:
        return False


class ReusableThreadingHTTPServer(ThreadingHTTPServer):
    allow_reuse_address = True
    daemon_threads = True


def serve_standalone(ppm_path: pathlib.Path, host: str, port: int, open_win: bool) -> int:
    cache: dict[str, object] = {"mtime_ns": -1, "png": b""}

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, format: str, *args) -> None:
            pass

        def _send(self, code: int, body: bytes, ctype: str) -> None:
            try:
                self.send_response(code)
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)
            except (BrokenPipeError, ConnectionResetError):
                pass

        def do_GET(self) -> None:
            path = self.path.split("?", 1)[0]
            if path in ("/", "/live", "/index.html"):
                self._send(200, LIVE_HTML.encode("utf-8"), "text/html; charset=utf-8")
            elif path == "/api/live-preview":
                self._send(200, json.dumps(read_live_meta(ppm_path)).encode("utf-8"), "application/json; charset=utf-8")
            elif path == "/live-preview.png":
                try:
                    st = ppm_path.stat()
                except OSError:
                    self._send(404, b"No preview yet", "text/plain")
                    return
                if cache["mtime_ns"] != st.st_mtime_ns:
                    parsed = read_ppm_rgb(ppm_path)
                    if parsed is None:
                        self._send(503, b"Preview busy", "text/plain")
                        return
                    w, h, rgb = parsed
                    cache["png"] = encode_png_rgb(w, h, rgb)
                    cache["mtime_ns"] = st.st_mtime_ns
                self._send(200, bytes(cache["png"]), "image/png")
            else:
                self._send(404, b"Not found", "text/plain")

    server = ReusableThreadingHTTPServer((host, port), Handler)
    actual_port = server.server_address[1]
    url = f"http://{host}:{actual_port}/live"
    print(f"[live_preview] Serving {url} (ppm={ppm_path})", flush=True)
    if open_win:
        open_preview_window(url)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass
    return 0


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Open or serve a live halfway-rendered preview window.")
    ap.add_argument("--ppm", default="build/live_preview.ppm")
    ap.add_argument("--host", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8766)
    ap.add_argument("--dashboard-url", default="http://127.0.0.1:8765")
    ap.add_argument("--url", default="", help="Explicit URL for --open-only.")
    ap.add_argument("--open-only", action="store_true", help="Open window without starting a server.")
    ap.add_argument("--no-open", action="store_true", help="Start server without launching a window.")
    args = ap.parse_args(argv)

    ppm_path = pathlib.Path(args.ppm)
    if not ppm_path.is_absolute():
        ppm_path = ROOT / ppm_path

    if args.open_only:
        url = args.url or f"{args.dashboard_url.rstrip('/')}/live"
        opened = open_preview_window(url)
        print(f"[live_preview] {'Opened' if opened else 'Preview URL'}: {url}", flush=True)
        return 0

    if _dashboard_reachable(args.dashboard_url):
        url = f"{args.dashboard_url.rstrip('/')}/live"
        if not args.no_open:
            open_preview_window(url)
        print(f"[live_preview] Using active dashboard live preview: {url}", flush=True)
        return 0

    return serve_standalone(ppm_path, args.host, args.port, not args.no_open)


if __name__ == "__main__":
    raise SystemExit(main())
