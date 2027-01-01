#!/usr/bin/env python3
"""Zero-dependency replayable JSON-driven render runner wrapping render_cli + ppm_to_png.

Usage:
  python3 tools/render_views.py --config assets/scenes/taipei_views.json --profile preview --all
  python3 tools/render_views.py --config assets/scenes/taipei_views.json --profile official --view taipei_street_view
  python3 tools/render_views.py --config assets/scenes/taipei_views.json --profile preview --all --dry-run
"""

from __future__ import annotations

import argparse
import json
import math
import pathlib
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent


def _camera_to_arg(cam: dict) -> str:
    mode = cam.get("mode", "orbit")
    fov = float(cam.get("fov", 45.0))
    if mode == "orbit":
        tx, ty, tz = (float(v) for v in cam["target"])
        yaw = float(cam["yaw"])
        pitch = float(cam["pitch"])
        dist = float(cam["distance"])
        return f"{tx:.4f},{ty:.4f},{tz:.4f},{yaw:.4f},{pitch:.4f},{dist:.4f},{fov:.1f}"
    if mode == "look_at":
        ex, ey, ez = (float(v) for v in cam["eye"])
        tx, ty, tz = (float(v) for v in cam["target"])
        dx, dy, dz = tx - ex, ty - ey, tz - ez
        dist = math.sqrt(dx * dx + dy * dy + dz * dz)
        if dist < 1e-6:
            raise ValueError("look_at camera eye and target must differ")
        ux, uy, uz = dx / dist, dy / dist, dz / dist
        pitch = -math.asin(max(-1.0, min(1.0, uy)))
        yaw = math.atan2(-ux, -uz)
        return f"{tx:.4f},{ty:.4f},{tz:.4f},{yaw:.4f},{pitch:.4f},{dist:.4f},{fov:.1f}"
    raise ValueError(f"Unsupported camera mode: {mode}")


def _resolve_scene_file(cfg: dict) -> pathlib.Path:
    primary = ROOT / cfg["scene_file"]
    if primary.exists():
        return primary
    fb = cfg.get("fallback_scene_file")
    if fb:
        fb_p = ROOT / fb
        if fb_p.exists():
            return fb_p
    return primary


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Replayable JSON-configured multi-view render runner.")
    ap.add_argument("--config", default="assets/scenes/taipei_views.json")
    ap.add_argument("--profile", default="preview")
    ap.add_argument("--view", action="append", default=[], help="View id to render (repeatable).")
    ap.add_argument("--all", action="store_true", help="Render every view in the config.")
    ap.add_argument("--dry-run", action="store_true", help="Print commands without executing.")
    ap.add_argument("--skip-png", action="store_true", help="Skip PPM->PNG conversion.")
    ap.add_argument("--live-ppm", default="build/live_preview.ppm", help="Path for atomic halfway-rendered live PPM.")
    ap.add_argument("--no-live-preview", action="store_true", help="Disable live halfway-rendered preview snapshots.")
    ap.add_argument("--open-window", action="store_true", help="Pop out a separate live preview window via live_preview.py.")
    ap.add_argument("--cli", default="build/render_cli", help="Path to render_cli binary (e.g. build/render_cli.exe for native WGL GL 4.3 Compute).")
    args = ap.parse_args(argv)

    cfg_path = pathlib.Path(args.config)
    if not cfg_path.is_absolute():
        cfg_path = ROOT / cfg_path
    data = json.loads(cfg_path.read_text(encoding="utf-8"))

    defaults = dict(data.get("defaults", {}))
    profiles = data.get("profiles", {})
    if args.profile not in profiles:
        print(f"[render_views] ERROR: unknown profile '{args.profile}' (choices: {list(profiles)})", file=sys.stderr)
        return 2
    prof = profiles[args.profile]
    lights = data.get("lighting_presets", {})
    all_views = data.get("views", [])

    if args.all or not args.view:
        selected = all_views
    else:
        wanted = set(args.view)
        selected = [v for v in all_views if v["id"] in wanted]
        missing = wanted - {v["id"] for v in selected}
        if missing:
            print(f"[render_views] ERROR: unknown view ids: {sorted(missing)}", file=sys.stderr)
            return 2

    scene_path = _resolve_scene_file(defaults)
    out_dir = ROOT / prof.get("out_dir", "build/taipei/previews")
    render_cli = pathlib.Path(args.cli)
    if not render_cli.is_absolute():
        render_cli = ROOT / render_cli
    manifest_entries: list[dict] = []
    batch_t0 = time.monotonic()
    completed_times: list[float] = []
    total_views = len(selected)
    use_live = not args.no_live_preview and bool(args.live_ppm)
    live_ppm_path = pathlib.Path(args.live_ppm)
    if not live_ppm_path.is_absolute():
        live_ppm_rel = args.live_ppm
    else:
        try:
            live_ppm_rel = str(live_ppm_path.relative_to(ROOT))
        except ValueError:
            live_ppm_rel = str(live_ppm_path)
    if use_live and not args.dry_run:
        print("[render_views] Live halfway preview available on dashboard: http://127.0.0.1:8765/ (pop-out: /live)", flush=True)
        if args.open_window:
            try:
                subprocess.Popen(
                    [sys.executable, str(ROOT / "tools" / "live_preview.py"), "--open-only"],
                    cwd=ROOT,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.DEVNULL,
                )
            except OSError:
                pass

    for idx, view in enumerate(selected):
        vid = view["id"]
        merged = dict(defaults)
        merged.update(prof)
        lname = view.get("lighting")
        if lname:
            if lname not in lights:
                print(f"[render_views] ERROR: view '{vid}' references unknown lighting '{lname}'", file=sys.stderr)
                return 2
            merged.update(lights[lname])
        for k, v in view.items():
            if k not in ("id", "title", "lighting", "camera"):
                merged[k] = v

        cam_arg = _camera_to_arg(view["camera"])
        sun_vals = merged.get("sun")
        cmd = [
            str(render_cli),
            "--file", str(scene_path.relative_to(ROOT)),
            "--ground-res", str(int(merged["ground_res"])),
            "--cam", cam_arg,
            "--out-name", vid,
            "--out-dir", str(out_dir.relative_to(ROOT)),
            "--backend", str(merged.get("backend", "auto")),
            "--width", str(int(merged["width"])),
            "--height", str(int(merged["height"])),
            "--spp", str(int(merged["spp"])),
            "--bounces", str(int(merged["bounces"])),
            "--exposure", f"{float(merged.get('exposure', 1.0)):.3f}",
        ]
        if sun_vals:
            cmd += ["--sun", ",".join(f"{float(s):.4f}" for s in sun_vals)]
        if "sky" in merged:
            cmd += ["--sky", f"{float(merged['sky']):.3f}"]
        if "haze" in merged:
            cmd += ["--haze", f"{float(merged['haze']):.5f}"]
        if "sun_direct" in merged:
            cmd += ["--sun-direct", f"{float(merged['sun_direct']):.3f}"]
        if use_live:
            cmd += ["--live-ppm", live_ppm_rel]

        rel_cmd = [cmd[0].replace(str(ROOT) + "/", "./"), *cmd[1:]]
        elapsed_b = time.monotonic() - batch_t0
        avg_v = (sum(completed_times) / len(completed_times)) if completed_times else 0.0
        eta_b = avg_v * (total_views - idx)
        pct_b = (100.0 * idx / total_views) if total_views > 0 else 100.0
        print(
            f"[progress] stage=render_views done={idx} total={total_views} pct={pct_b:.1f} "
            f"elapsed_s={elapsed_b:.1f} eta_s={eta_b:.1f} label=View {idx+1}/{total_views}: {vid}",
            flush=True,
        )
        print(f"[render_views] {vid} ({args.profile} | {lname or 'default'}): {' '.join(rel_cmd)}", flush=True)
        render_s = 0.0
        png_s = 0.0
        elapsed = 0.0
        if not args.dry_run:
            out_dir.mkdir(parents=True, exist_ok=True)
            t0 = time.monotonic()
            r = subprocess.run(cmd, cwd=ROOT, stdin=subprocess.DEVNULL)
            if r.returncode != 0:
                print(f"[render_views] ERROR: render_cli failed for {vid} (rc={r.returncode})", file=sys.stderr)
                return r.returncode
            render_s = round(time.monotonic() - t0, 2)
            completed_times.append(render_s)
            if not args.skip_png:
                tp0 = time.monotonic()
                p_cmd = [sys.executable, str(ROOT / "tools" / "ppm_to_png.py"), "--remove-ppm", str(out_dir)]
                rp = subprocess.run(p_cmd, cwd=ROOT)
                if rp.returncode != 0:
                    return rp.returncode
                png_s = round(time.monotonic() - tp0, 2)
            elapsed = round(render_s + png_s, 2)
            elapsed_after = time.monotonic() - batch_t0
            rem = total_views - (idx + 1)
            eta_after = (sum(completed_times) / len(completed_times)) * rem if rem > 0 else 0.0
            pct_after = (100.0 * (idx + 1) / total_views) if total_views > 0 else 100.0
            print(
                f"[timing] view={vid} render={render_s:.2f}s png={png_s:.2f}s total={elapsed:.2f}s",
                flush=True,
            )
            print(
                f"[progress] stage=render_views done={idx+1} total={total_views} pct={pct_after:.1f} "
                f"elapsed_s={elapsed_after:.1f} eta_s={eta_after:.1f} label=Done {idx+1}/{total_views}: {vid}",
                flush=True,
            )

        manifest_entries.append({
            "id": vid,
            "title": view.get("title", vid),
            "profile": args.profile,
            "lighting": lname,
            "render_s": render_s,
            "png_s": png_s,
            "elapsed_s": elapsed,
            "output": str((out_dir / f"{vid}.png").relative_to(ROOT)),
            "command": " ".join(rel_cmd),
        })

    if not args.dry_run:
        batch_total = time.monotonic() - batch_t0
        slow_thresh = {"preview": 25.0, "official": 45.0, "final": 180.0}.get(args.profile, 45.0)
        sorted_entries = sorted(manifest_entries, key=lambda e: e["render_s"], reverse=True)
        parts = [f"{e['id']}={e['render_s']:.2f}s+{e['png_s']:.2f}s" for e in sorted_entries]
        print(f"[timing] render_views summary ({args.profile}, total={batch_total:.2f}s): " + ", ".join(parts), flush=True)
        median_t = sorted(completed_times)[len(completed_times) // 2] if completed_times else 0.0
        for e in sorted_entries:
            rs = e["render_s"]
            if rs > slow_thresh:
                print(
                    f"[timing][SLOW] render_views: {e['id']} render={rs:.2f}s exceeds {slow_thresh:.1f}s {args.profile} budget!",
                    flush=True,
                )
            elif len(completed_times) >= 3 and rs > max(20.0, median_t * 3.0):
                print(
                    f"[timing][SLOW] render_views: {e['id']} render={rs:.2f}s is >3x batch median ({median_t:.2f}s)!",
                    flush=True,
                )
        mpath = ROOT / "build" / "taipei" / "render_manifest.json"
        mpath.parent.mkdir(parents=True, exist_ok=True)
        mpath.write_text(json.dumps({
            "config": str(cfg_path.relative_to(ROOT)),
            "profile": args.profile,
            "scene_file": str(scene_path.relative_to(ROOT)),
            "generated_at": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
            "renders": manifest_entries,
        }, indent=2) + "\n", encoding="utf-8")
        print(f"[render_views] Wrote {mpath.relative_to(ROOT)} ({len(manifest_entries)} views)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
