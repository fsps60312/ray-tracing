#!/usr/bin/env python3
"""Zero-dependency gallery view locator & replayable switch-camera launcher.

Loads canonical camera & lighting definitions from:
  - assets/scenes/taipei_views.json
  - assets/scenes/taipei_verify_views.json
  - src/scene/preset_scenes.h (showcase, cornell_orbs)
  - assets/scenes/crystal_shrine.scene

Usage:
  python3 tools/goto_view.py --list
  python3 tools/goto_view.py taipei_pylon_retail --print-only
  python3 tools/goto_view.py verify_sign_stop --export-json build/stop.json
  python3 tools/goto_view.py taipei_street_view
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import json
import math
import pathlib
import re
import shlex
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.taipei.coords import world_xz_to_wgs84

WEB_PREVIEW_BASE = "https://fsps60312.github.io/ray-tracing/web/"
TAIPEI_VIEWS_JSON = ROOT / "assets" / "scenes" / "taipei_views.json"
TAIPEI_VERIFY_JSON = ROOT / "assets" / "scenes" / "taipei_verify_views.json"
PRESET_HEADER = ROOT / "src" / "scene" / "preset_scenes.h"
CRYSTAL_SCENE = ROOT / "assets" / "scenes" / "crystal_shrine.scene"

SKIP_GALLERY_IDS = frozenset({"preset_id", "taipei_cjk_ttf_hud"})


@dataclass(frozen=True)
class GalleryView:
    view_id: str
    title: str
    source: str  # "taipei_views", "taipei_verify", or "preset"
    preset: str  # "taipei_city", "showcase", "cornell_orbs", "crystal_shrine"
    scene_arg: str  # CLI positional file arg ("" for built-in default showcase)
    camera_raw: dict
    target: tuple[float, float, float]
    yaw: float
    pitch: float
    distance: float
    fov: float
    sun: tuple[float, float, float] | None = None
    sky: float | None = None
    sun_direct: float | None = None
    haze: float | None = None
    exposure: float | None = None
    wgs84: tuple[float, float] | None = None
    world_xz: tuple[float, float] | None = None

    def cam_csv(self) -> str:
        tx, ty, tz = self.target
        return f"{tx:.4f},{ty:.4f},{tz:.4f},{self.yaw:.4f},{self.pitch:.4f},{self.distance:.4f},{self.fov:.1f}"

    def web_url(self) -> str:
        return f"{WEB_PREVIEW_BASE}?view={self.view_id}"

    def cli_args(self, bin_path: str = "./build/raytracer") -> list[str]:
        args = [bin_path]
        if self.scene_arg:
            args.append(self.scene_arg)
        args.extend(["--cam", self.cam_csv()])
        if self.sun is not None:
            sx, sy, sz = self.sun
            args.extend(["--sun", f"{sx:.4g},{sy:.4g},{sz:.4g}"])
        if self.sky is not None:
            args.extend(["--sky", f"{self.sky:.4g}"])
        if self.sun_direct is not None:
            args.extend(["--sun-direct", f"{self.sun_direct:.4g}"])
        if self.haze is not None and self.haze > 0.0:
            args.extend(["--haze", f"{self.haze:.4g}"])
        if self.exposure is not None and abs(self.exposure - 1.0) > 1e-4:
            args.extend(["--exposure", f"{self.exposure:.4g}"])
        return args

    def cli_command(self, bin_path: str = "./build/raytracer") -> str:
        return " ".join(self.cli_args(bin_path))

    def to_bookmark_json(self) -> dict:
        kf: dict = {"t": 0.0, "camera": self.camera_raw}
        if any(v is not None for v in (self.sun, self.sky, self.sun_direct, self.haze, self.exposure)):
            kf["lighting"] = {
                "sun": list(self.sun) if self.sun is not None else [-0.460179, 0.664703, 0.562441],
                "sky": self.sky if self.sky is not None else 1.0,
                "sun_direct": self.sun_direct if self.sun_direct is not None else 0.0,
                "haze": self.haze if self.haze is not None else 0.0,
                "exposure": self.exposure if self.exposure is not None else 1.0,
            }
        obj: dict = {
            "name": self.title,
            "preset": self.preset,
            "loop": False,
            "keyframes": [kf],
        }
        if self.preset == "taipei_city":
            obj["scene_file"] = "assets/taipei/taipei_city.rtp"
            obj["fallback_scene_file"] = "assets/taipei/taipei_city.rtb"
        elif self.scene_arg:
            obj["scene_file"] = self.scene_arg
        return obj


def camera_dict_to_orbit(cam: dict) -> tuple[tuple[float, float, float], float, float, float, float]:
    """Convert `orbit` or `look_at` camera JSON to (target, yaw, pitch, distance, fov)."""
    mode = cam.get("mode", "orbit")
    fov = float(cam.get("fov", 45.0))
    if mode == "orbit":
        tx, ty, tz = (float(v) for v in cam["target"])
        return (tx, ty, tz), float(cam["yaw"]), float(cam["pitch"]), float(cam["distance"]), fov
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
        return (tx, ty, tz), yaw, pitch, dist, fov
    raise ValueError(f"Unsupported camera mode: {mode}")


def _extract_marked_raw_string(text: str, begin_marker: str, end_marker: str) -> str:
    block = text.split(begin_marker, 1)[1].split(end_marker, 1)[0]
    m = re.search(r'R"\((.*?)\)";', block, re.S)
    if not m:
        raise ValueError(f"Missing raw string literal inside {begin_marker}")
    return m.group(1)


def _parse_manifest_camera_and_lighting(text: str) -> tuple[dict, float | None]:
    cam = {"mode": "orbit", "target": [0.0, 0.0, 0.0], "yaw": 0.0, "pitch": 0.0, "distance": 6.0, "fov": 45.0}
    sky: float | None = None
    for raw in text.splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        toks = shlex.split(line)
        if toks[0] == "camera":
            i = 1
            while i < len(toks):
                k = toks[i]
                if k == "target" and i + 3 < len(toks):
                    cam["target"] = [float(toks[i + 1]), float(toks[i + 2]), float(toks[i + 3])]
                    i += 4
                elif k in ("yaw", "pitch", "distance", "fov") and i + 1 < len(toks):
                    cam[k] = float(toks[i + 1])
                    i += 2
                else:
                    i += 1
        elif toks[0] == "sky" and len(toks) >= 2:
            sky = float(toks[1])
    return cam, sky


def _load_json_views(path: pathlib.Path, source: str) -> dict[str, GalleryView]:
    out: dict[str, GalleryView] = {}
    if not path.exists():
        return out
    data = json.loads(path.read_text(encoding="utf-8"))
    defs = data.get("defaults", {})
    lights = data.get("lighting_presets", {})
    for v in data.get("views", []):
        vid = str(v["id"])
        cam_raw = v["camera"]
        tgt, yaw, pitch, dist, fov = camera_dict_to_orbit(cam_raw)
        lp = lights.get(v["lighting"], {}) if v.get("lighting") else {}

        def _pick(key: str):
            if key in v:
                return v[key]
            if key in lp:
                return lp[key]
            return defs.get(key)

        sun_val = _pick("sun")
        sun_t = tuple(float(c) for c in sun_val) if sun_val is not None else None
        sky_v = float(_pick("sky")) if _pick("sky") is not None else None
        sd_v = float(_pick("sun_direct")) if _pick("sun_direct") is not None else None
        haze_v = float(_pick("haze")) if _pick("haze") is not None else None
        exp_v = float(_pick("exposure")) if _pick("exposure") is not None else None

        if "world_xz" in v:
            wx, wz = float(v["world_xz"][0]), float(v["world_xz"][1])
        else:
            wx, wz = tgt[0], tgt[2]
        if "wgs84" in v:
            lat, lon = float(v["wgs84"][0]), float(v["wgs84"][1])
        else:
            lat, lon = world_xz_to_wgs84(wx, wz)

        out[vid] = GalleryView(
            view_id=vid,
            title=str(v.get("title", vid)),
            source=source,
            preset="taipei_city",
            scene_arg="assets/taipei/taipei_city.rtp",
            camera_raw=cam_raw,
            target=tgt,
            yaw=yaw,
            pitch=pitch,
            distance=dist,
            fov=fov,
            sun=sun_t,
            sky=sky_v,
            sun_direct=sd_v,
            haze=haze_v,
            exposure=exp_v,
            wgs84=(lat, lon),
            world_xz=(wx, wz),
        )
    return out


def load_gallery_views() -> dict[str, GalleryView]:
    """Load all replayable gallery views (presets + taipei_views + taipei_verify_views)."""
    views: dict[str, GalleryView] = {}

    # Built-in presets (single source of truth from C++ headers / .scene files).
    if PRESET_HEADER.exists():
        hdr = PRESET_HEADER.read_text(encoding="utf-8")
        for pid, title in (("showcase", "Studio Spheres"), ("cornell_orbs", "Cornell Orbs")):
            txt = _extract_marked_raw_string(hdr, f"// RT_SCENE_BEGIN:{pid}", f"// RT_SCENE_END:{pid}")
            cam, sky = _parse_manifest_camera_and_lighting(txt)
            tgt, yaw, pitch, dist, fov = camera_dict_to_orbit(cam)
            views[pid] = GalleryView(
                view_id=pid,
                title=title,
                source="preset",
                preset=pid,
                scene_arg="",
                camera_raw=cam,
                target=tgt,
                yaw=yaw,
                pitch=pitch,
                distance=dist,
                fov=fov,
                sky=sky,
            )
    if CRYSTAL_SCENE.exists():
        cam, sky = _parse_manifest_camera_and_lighting(CRYSTAL_SCENE.read_text(encoding="utf-8"))
        tgt, yaw, pitch, dist, fov = camera_dict_to_orbit(cam)
        views["crystal_shrine"] = GalleryView(
            view_id="crystal_shrine",
            title="Crystal Shrine (OBJ/MTL/PNG/BVH)",
            source="preset",
            preset="crystal_shrine",
            scene_arg="assets/scenes/crystal_shrine.scene",
            camera_raw=cam,
            target=tgt,
            yaw=yaw,
            pitch=pitch,
            distance=dist,
            fov=fov,
            sky=sky,
        )

    views.update(_load_json_views(TAIPEI_VIEWS_JSON, "taipei_views"))
    views.update(_load_json_views(TAIPEI_VERIFY_JSON, "taipei_verify"))
    return views


def format_gallery_view_footer(view: GalleryView) -> str:
    """Single-line Markdown/HTML footer for a docs/GALLERY.md table cell (no raw newlines)."""
    if view.wgs84 is not None and view.world_xz is not None:
        lat, lon = view.wgs84
        wx, wz = view.world_xz
        loc = f"`{lat:.5f}°N, {lon:.5f}°E` · `({wx:+.2f}, {wz:+.2f})`"
    else:
        loc = f"`Preset: {view.preset}`"
    cmd = view.cli_command("./build/raytracer")
    return (
        f"<!-- rt-view:{view.view_id} -->"
        f"{loc} · [Web Preview]({view.web_url()})<br>"
        f"<details><summary>Switch Camera Cmd</summary><code>{cmd}</code></details>"
    )


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Locate and replay any docs/GALLERY.md camera view.")
    ap.add_argument("view_id", nargs="?", help="Gallery view ID (e.g. taipei_pylon_retail, verify_sign_stop, showcase).")
    ap.add_argument("--list", action="store_true", help="List all available gallery view IDs and locations.")
    ap.add_argument("--print-only", action="store_true", help="Print location, Web URL, and CLI command without launching.")
    ap.add_argument("--export-json", default="", help="Write a 1-keyframe CameraScript bookmark JSON to PATH.")
    ap.add_argument("--bin", default="./build/raytracer", help="Path to desktop raytracer executable.")
    args = ap.parse_args(argv)

    views = load_gallery_views()
    if args.list or not args.view_id:
        for vid in sorted(views):
            v = views[vid]
            loc = f"{v.wgs84[0]:.5f}°N,{v.wgs84[1]:.5f}°E" if v.wgs84 else f"preset:{v.preset}"
            print(f"{vid:36s} [{v.source:13s}] {loc:24s} {v.title}")
        return 0

    if args.view_id not in views:
        print(f"[goto_view] ERROR: unknown view '{args.view_id}' (run with --list)", file=sys.stderr)
        return 2

    v = views[args.view_id]
    print(f"View:    {v.view_id} — {v.title}")
    if v.wgs84 is not None and v.world_xz is not None:
        print(f"WGS84:   {v.wgs84[0]:.6f}°N, {v.wgs84[1]:.6f}°E")
        print(f"WorldXZ: ({v.world_xz[0]:+.4f}, {v.world_xz[1]:+.4f})")
    print(f"Web URL: {v.web_url()}")
    print(f"CLI Cmd: {v.cli_command(args.bin)}")

    if args.export_json:
        out_p = pathlib.Path(args.export_json)
        out_p.parent.mkdir(parents=True, exist_ok=True)
        out_p.write_text(json.dumps(v.to_bookmark_json(), indent=2) + "\n", encoding="utf-8")
        print(f"Wrote:   {out_p}")

    if args.print_only or args.export_json:
        return 0

    cmd = v.cli_args(args.bin)
    print(f"[goto_view] Launching: {' '.join(cmd)}")
    return subprocess.call(cmd, cwd=ROOT)


if __name__ == "__main__":
    raise SystemExit(main())
