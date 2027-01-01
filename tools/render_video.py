#!/usr/bin/env python3
"""Render a JSON camera script to an H.264 MP4 video (zero Python dependencies).

Uses build/render_cli.exe (preferred on WSL2 for hardware Windows GPU) or
build/render_cli to render a persistent single-load frame sequence to PPM, then
muxes directly to H.264 yuv420p MP4 via ffmpeg if installed.
"""

from __future__ import annotations

import argparse
import json
import os
import pathlib
import shutil
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))


def detect_cli(explicit: str | None) -> pathlib.Path:
    if explicit:
        p = pathlib.Path(explicit)
        if not p.exists():
            raise FileNotFoundError(f"CLI binary not found: {p}")
        return p
    win_cli = ROOT / "build" / "render_cli.exe"
    linux_cli = ROOT / "build" / "render_cli"
    is_wsl = "microsoft" in os.uname().release.lower() if hasattr(os, "uname") else False
    if is_wsl and win_cli.exists():
        return win_cli
    if linux_cli.exists():
        return linux_cli
    if win_cli.exists():
        return win_cli
    raise FileNotFoundError("No render_cli binary found. Run `make render-cli` or `make render-cli-win`.")


def convert_samples_to_png(frames_dir: pathlib.Path, prefix: str, indices: list[int], out_dir: pathlib.Path) -> None:
    from png_util import write_png_rgb  # stdlib-only helper in tools/

    out_dir.mkdir(parents=True, exist_ok=True)
    for idx in indices:
        ppm_path = frames_dir / f"{prefix}{idx:05d}.ppm"
        if not ppm_path.exists():
            continue
        raw = ppm_path.read_bytes()
        # Parse binary P6 PPM header
        pos = 0
        tokens: list[bytes] = []
        while len(tokens) < 4:
            while pos < len(raw) and raw[pos] in b" \t\r\n":
                pos += 1
            if pos < len(raw) and raw[pos] == ord("#"):
                while pos < len(raw) and raw[pos] != ord("\n"):
                    pos += 1
                continue
            start = pos
            while pos < len(raw) and raw[pos] not in b" \t\r\n":
                pos += 1
            tokens.append(raw[start:pos])
        if tokens[0] != b"P6":
            continue
        w, h, _ = int(tokens[1]), int(tokens[2]), int(tokens[3])
        pos += 1  # single whitespace byte after maxval
        rgb = raw[pos : pos + w * h * 3]
        png_path = out_dir / f"{prefix}{idx:05d}.png"
        write_png_rgb(png_path, w, h, rgb)
        print(f"[sample] wrote {png_path} ({w}x{h})", flush=True)


def to_cli_path(cli: pathlib.Path, p: pathlib.Path) -> str:
    if cli.suffix.lower() == ".exe":
        try:
            return os.path.relpath(p.resolve(), pathlib.Path.cwd().resolve())
        except ValueError:
            pass
    return str(p)


def main() -> int:
    ap = argparse.ArgumentParser(description="Render JSON camera script to MP4 via render_cli + ffmpeg.")
    ap.add_argument("--script", required=True, help="Path to camera script JSON.")
    ap.add_argument("--out", required=True, help="Output .mp4 path.")
    ap.add_argument("--cli", default=None, help="Override render_cli binary path.")
    ap.add_argument("--backend", choices=("auto", "gpu", "cpu"), default="auto")
    ap.add_argument("--scene-file", default=None, help="Override scene file path.")
    ap.add_argument("--width", type=int, default=None)
    ap.add_argument("--height", type=int, default=None)
    ap.add_argument("--spp", type=int, default=None)
    ap.add_argument("--bounces", type=int, default=None)
    ap.add_argument("--fps", type=float, default=None)
    ap.add_argument("--ground-res", type=int, default=None)
    ap.add_argument("--tri-budget", type=int, default=None)
    ap.add_argument("--start-frame", type=int, default=0)
    ap.add_argument("--end-frame", type=int, default=-1)
    ap.add_argument("--crf", type=int, default=18, help="libx264 CRF quality (lower = sharper).")
    ap.add_argument("--preset", default="medium", help="libx264 preset (ultrafast..veryslow).")
    ap.add_argument("--frames-dir", default=None, help="Directory for intermediate PPM frames.")
    ap.add_argument("--frame-prefix", default="frame_")
    ap.add_argument("--keep-frames", action="store_true", help="Retain intermediate PPM frames after muxing.")
    ap.add_argument("--live-ppm", default="build/live_preview.ppm", help="Path for dashboard live preview (empty to disable).")
    ap.add_argument("--sample-png-dir", default=None, help="Export evenly spaced frames as PNG for inspection.")
    ap.add_argument("--sample-count", type=int, default=5, help="Number of sample PNG frames to export.")
    args = ap.parse_args()

    script_path = pathlib.Path(args.script)
    if not script_path.exists():
        print(f"[render_video] ERROR: script not found: {script_path}", file=sys.stderr)
        return 2

    script_meta = json.loads(script_path.read_text(encoding="utf-8"))
    eff_fps = float(args.fps if args.fps is not None else script_meta.get("fps", 24.0))
    out_path = pathlib.Path(args.out)
    out_path.parent.mkdir(parents=True, exist_ok=True)
    frames_dir = pathlib.Path(args.frames_dir) if args.frames_dir else (ROOT / "build" / "video_frames" / out_path.stem)
    frames_dir.mkdir(parents=True, exist_ok=True)

    # Clear stale frames when starting a fresh full run
    if args.start_frame == 0 and args.end_frame < 0:
        for stale in frames_dir.glob(f"{args.frame_prefix}*.ppm"):
            stale.unlink(missing_ok=True)

    cli = detect_cli(args.cli)
    cmd = [
        str(cli),
        "--script", to_cli_path(cli, script_path),
        "--backend", args.backend,
        "--out-dir", to_cli_path(cli, frames_dir),
        "--frame-prefix", args.frame_prefix,
        "--start-frame", str(args.start_frame),
    ]
    if args.end_frame >= 0:
        cmd += ["--end-frame", str(args.end_frame)]
    if args.scene_file:
        cmd += ["--file", to_cli_path(cli, pathlib.Path(args.scene_file))]
    if args.width is not None:
        cmd += ["--width", str(args.width)]
    if args.height is not None:
        cmd += ["--height", str(args.height)]
    if args.spp is not None:
        cmd += ["--spp", str(args.spp)]
    if args.bounces is not None:
        cmd += ["--bounces", str(args.bounces)]
    if args.fps is not None:
        cmd += ["--fps", str(args.fps)]
    if args.ground_res is not None:
        cmd += ["--ground-res", str(args.ground_res)]
    if args.tri_budget is not None:
        cmd += ["--tri-budget", str(args.tri_budget)]
    if args.live_ppm:
        cmd += ["--live-ppm", to_cli_path(cli, pathlib.Path(args.live_ppm))]

    print(f"[render_video] running: {' '.join(cmd)}", flush=True)
    t_ren0 = time.monotonic()
    rc = subprocess.call(cmd, stdin=subprocess.DEVNULL)
    render_wall_s = time.monotonic() - t_ren0
    if rc != 0:
        print(f"[render_video] ERROR: render_cli failed with exit code {rc}", file=sys.stderr)
        return rc
    print(f"[timing] stage=render_frames wall_s={render_wall_s:.2f}", flush=True)

    rendered = sorted(frames_dir.glob(f"{args.frame_prefix}*.ppm"))
    if not rendered:
        print(f"[render_video] ERROR: no frames found in {frames_dir}", file=sys.stderr)
        return 1

    if args.sample_png_dir:
        first_idx = int(rendered[0].stem[len(args.frame_prefix):])
        last_idx = int(rendered[-1].stem[len(args.frame_prefix):])
        cnt = max(1, min(args.sample_count, last_idx - first_idx + 1))
        if cnt == 1:
            sample_ids = [first_idx]
        else:
            sample_ids = sorted(set(
                first_idx + round((last_idx - first_idx) * i / (cnt - 1))
                for i in range(cnt)
            ))
        convert_samples_to_png(frames_dir, args.frame_prefix, sample_ids, pathlib.Path(args.sample_png_dir))

    start_num = int(rendered[0].stem[len(args.frame_prefix):])
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        manual = (
            f"ffmpeg -y -framerate {eff_fps:g} -start_number {start_num} "
            f"-i {frames_dir / (args.frame_prefix + '%05d.ppm')} "
            f"-c:v libx264 -pix_fmt yuv420p -crf {args.crf} -preset {args.preset} "
            f"-movflags +faststart {out_path}"
        )
        print("[render_video] WARN: ffmpeg not found in PATH; keeping PPM frames.")
        print(f"[render_video] Run manually once ffmpeg is installed:\n  {manual}")
        return 0

    ff_cmd = [
        ffmpeg, "-y",
        "-framerate", f"{eff_fps:g}",
        "-start_number", str(start_num),
        "-i", str(frames_dir / f"{args.frame_prefix}%05d.ppm"),
        "-c:v", "libx264",
        "-pix_fmt", "yuv420p",
        "-crf", str(args.crf),
        "-preset", args.preset,
        "-movflags", "+faststart",
        str(out_path),
    ]
    print(f"[render_video] muxing: {' '.join(ff_cmd)}", flush=True)
    t_enc0 = time.monotonic()
    ff_rc = subprocess.call(ff_cmd, stdin=subprocess.DEVNULL)
    enc_s = time.monotonic() - t_enc0
    if ff_rc != 0:
        print(f"[render_video] ERROR: ffmpeg failed with exit code {ff_rc}", file=sys.stderr)
        return ff_rc

    size_mb = out_path.stat().st_size / (1024.0 * 1024.0) if out_path.exists() else 0.0
    print(f"[timing] stage=ffmpeg_encode encode_s={enc_s:.2f} out={out_path} size_mb={size_mb:.2f}", flush=True)
    print(f"[timing] stage=render_video_total wall_s={render_wall_s + enc_s:.2f} frames={len(rendered)}", flush=True)

    if not args.keep_frames:
        for p in rendered:
            p.unlink(missing_ok=True)
        try:
            frames_dir.rmdir()
        except OSError:
            pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
