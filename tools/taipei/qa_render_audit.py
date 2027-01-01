#!/usr/bin/env python3
"""Close-up visual QA audit renderer for Taipei road signs, markings, vehicles & transit props.

Zero external dependencies (stdlib + build/render_cli + tools/png_util.py).
Outputs gitignored PNGs under build/taipei/qa_audit/ for direct visual inspection.

Usage:
  python3 tools/taipei/qa_render_audit.py --phase props
  python3 tools/taipei/qa_render_audit.py --phase city
  python3 tools/taipei/qa_render_audit.py --phase all
"""

from __future__ import annotations

import argparse
import math
import pathlib
import subprocess
import sys
import time

_ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.png_util import write_png_rgb
from tools.taipei.loaders import (
    load_detailed_osm_roads,
    load_osm_elevated_rail,
    load_osm_transit,
    load_osm_underpasses,
)
from tools.taipei.road_network import build_road_graph

OUT_DIR = _ROOT / "build" / "taipei" / "qa_audit"
RENDER_CLI = _ROOT / "build" / "render_cli"


def _ppm_to_png(ppm_path: pathlib.Path, png_path: pathlib.Path) -> None:
    data = ppm_path.read_bytes()
    # Parse binary P6 header (skip comments)
    idx = 0
    tokens: list[bytes] = []
    while len(tokens) < 4:
        while idx < len(data) and data[idx] in b" \t\r\n":
            idx += 1
        if data[idx : idx + 1] == b"#":
            while idx < len(data) and data[idx] != 10:
                idx += 1
            continue
        start = idx
        while idx < len(data) and data[idx] not in b" \t\r\n":
            idx += 1
        tokens.append(data[start:idx])
    idx += 1  # single whitespace byte after maxval
    w, h = int(tokens[1]), int(tokens[2])
    rgb = data[idx : idx + w * h * 3]
    write_png_rgb(png_path, w, h, rgb)
    ppm_path.unlink(missing_ok=True)


def _run_render(
    scene_path: pathlib.Path,
    png_name: str,
    width: int,
    height: int,
    spp: int,
    cam_str: str | None = None,
    ground_res: int = 2048,
    tri_budget: int = 1200000,
) -> float:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    stem = png_name.replace(".png", "")
    ppm = OUT_DIR / f"{stem}.ppm"
    png = OUT_DIR / png_name
    cmd = [
        str(RENDER_CLI),
        "--file", str(scene_path),
        "--out-dir", str(OUT_DIR),
        "--out-name", stem,
        "--backend", "auto",
        "--width", str(width),
        "--height", str(height),
        "--spp", str(spp),
        "--bounces", "2",
        "--ground-res", str(ground_res),
        "--tri-budget", str(tri_budget),
    ]
    if cam_str:
        cmd.extend(["--cam", cam_str])
    t0 = time.monotonic()
    res = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True, text=True)
    dt = time.monotonic() - t0
    if res.returncode != 0:
        raise RuntimeError(f"render_cli failed for {png_name}:\n{res.stderr}\n{res.stdout}")
    if not ppm.exists():
        # Fallback: find newest ppm written into OUT_DIR
        ppms = sorted(OUT_DIR.glob("*.ppm"), key=lambda p: p.stat().st_mtime, reverse=True)
        if not ppms:
            raise RuntimeError(f"No PPM produced for {png_name}\n{res.stdout}\n{res.stderr}")
        ppm = ppms[0]
    _ppm_to_png(ppm, png)
    print(f"[qa_audit] rendered {png_name} ({width}x{height}, {spp} spp) in {dt:.2f}s -> {png.relative_to(_ROOT)}", flush=True)
    return dt


def _cam_from_eye_target(
    eye: tuple[float, float, float],
    target: tuple[float, float, float],
    fov_deg: float = 42.0,
) -> str:
    dx = target[0] - eye[0]
    dy = target[1] - eye[1]
    dz = target[2] - eye[2]
    dist = max(1e-6, math.sqrt(dx * dx + dy * dy + dz * dz))
    pitch = -math.asin(max(-1.0, min(1.0, dy / dist)))
    yaw = math.atan2(-dx / dist, -dz / dist)
    return f"{target[0]:.4f},{target[1]:.4f},{target[2]:.4f},{yaw:.4f},{pitch:.4f},{dist:.4f},{fov_deg:.1f}"


def _ensure_floor_obj() -> pathlib.Path:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    mtl = OUT_DIR / "qa_floor.mtl"
    mtl.write_text("newmtl qa_floor_mat\nKd 0.66 0.67 0.70\nillum 2\n", encoding="utf-8")
    obj = OUT_DIR / "qa_floor.obj"
    obj.write_text(
        "mtllib qa_floor.mtl\n"
        "usemtl qa_floor_mat\n"
        "v -2.0 0.0 -2.0\n"
        "v  2.0 0.0 -2.0\n"
        "v  2.0 0.0  2.0\n"
        "v -2.0 0.0  2.0\n"
        "vn 0 1 0\n"
        "f 1//1 4//1 3//1\n"
        "f 1//1 3//1 2//1\n",
        encoding="utf-8",
    )
    return obj


def _write_prop_lineup_scene(
    scene_path: pathlib.Path,
    entries: list[tuple[str, float, float, float, float]],
    sun_dir: tuple[float, float, float] = (-0.35, 0.72, -0.60),
) -> None:
    _ensure_floor_obj()
    # Static 2-tri floor mesh ensures bvh_nodes[0] is a real static BVH root (never blas_meshes[0]!)
    lines = [
        "sky 0.90",
        f"sun {sun_dir[0]:.2f} {sun_dir[1]:.2f} {sun_dir[2]:.2f}",
        "sun_direct 3.2",
        "haze 0.0",
        "mesh qa_floor.obj",
    ]
    for obj_name, x, y, z, rot_y in entries:
        lines.append(f"instance ../../../assets/props/{obj_name} pos {x:.4f} {y:.4f} {z:.4f} rot 0 {rot_y:.1f} 0")
    scene_path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def render_props_phase() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    signs_top = [
        "sign_stop_tw.obj",
        "sign_yield_tw.obj",
        "sign_speed_50_tw.obj",
        "sign_no_entry_tw.obj",
        "sign_oneway_tw.obj",
        "sign_no_parking_tw.obj",
        "sign_hook_turn_tw.obj",
    ]
    signs_bot = [
        "sign_warn_ped_tw.obj",
        "sign_warn_signal_tw.obj",
        "sign_guide_crossing_tw.obj",
        "sign_chevron_hazard_tw.obj",
        "convex_mirror_tw.obj",
        "delineator_post_tw.obj",
        "speed_camera_tw.obj",
    ]
    entries_top = [(nm, (i - 3.0) * 0.0135, 0.0, 0.0, 0.0) for i, nm in enumerate(signs_top)]
    entries_bot = [(nm, (i - 3.0) * 0.0135, 0.0, 0.0, 0.0) for i, nm in enumerate(signs_bot)]

    # Front close-ups (camera at -Z looking toward +Z: viewer LEFT=+X, RIGHT=-X)
    sc_r1 = OUT_DIR / "qa_signs_row1.scene"
    _write_prop_lineup_scene(sc_r1, entries_top, sun_dir=(-0.25, 0.68, -0.70))
    _run_render(sc_r1, "qa_signs_row1_front.png", 1280, 420, 128,
                cam_str=_cam_from_eye_target((0.0, 0.0255, -0.068), (0.0, 0.0245, 0.0), fov_deg=26.0))

    sc_r2 = OUT_DIR / "qa_signs_row2.scene"
    _write_prop_lineup_scene(sc_r2, entries_bot, sun_dir=(-0.25, 0.68, -0.70))
    _run_render(sc_r2, "qa_signs_row2_front.png", 1280, 420, 128,
                cam_str=_cam_from_eye_target((0.0, 0.024, -0.088), (0.0, 0.021, 0.0), fov_deg=26.0))

    # Back close-up of Row 1: verify solid galvanized back plates (no bleed-through / missing faces)
    sc_b1 = OUT_DIR / "qa_signs_row1_back.scene"
    _write_prop_lineup_scene(sc_b1, entries_top, sun_dir=(0.25, 0.68, 0.70))
    _run_render(sc_b1, "qa_signs_row1_back.png", 1280, 420, 128,
                cam_str=_cam_from_eye_target((0.0, 0.0255, 0.068), (0.0, 0.0245, 0.0), fov_deg=26.0))

    # Transit & pedestrian props 3/4 gallery
    transit_props = [
        ("mrt_entrance_canopy.obj", -0.145, 0.0, 0.0, 180.0),
        ("mrt_exit_box_canopy.obj", -0.065, 0.0, 0.0, 180.0),
        ("mrt_exit_open_stair.obj", 0.015, 0.0, 0.0, 180.0),
        ("mrt_exit_elevator.obj", 0.075, 0.0, 0.0, 0.0),
        ("ped_underpass_entry.obj", 0.135, 0.0, 0.0, 180.0),
        ("overpass_stair_tower.obj", 0.0, 0.0, 0.095, 0.0),
    ]
    sc_tr = OUT_DIR / "qa_transit_props.scene"
    _write_prop_lineup_scene(sc_tr, transit_props, sun_dir=(-0.35, 0.70, -0.62))
    cam_tr = _cam_from_eye_target((0.04, 0.12, -0.32), (0.0, 0.02, 0.02), fov_deg=38.0)
    _run_render(sc_tr, "qa_transit_props.png", 1280, 560, 128, cam_str=cam_tr)


def _find_city_scene() -> pathlib.Path:
    for cand in (_ROOT / "build" / "taipei" / "taipei_city.scene", _ROOT / "assets" / "scenes" / "taipei_city.scene"):
        if cand.exists():
            return cand
    raise FileNotFoundError("No built taipei_city.scene found")


def render_city_phase() -> None:
    scene = _find_city_scene()
    osm_dir = _ROOT / "data" / "taipei" / "osm"
    roads = load_detailed_osm_roads(osm_dir)
    juncs = build_road_graph(roads, min_hw_class=2)
    # Pick a rich major 4-way intersection (score top) near central Taipei (Ren'ai / Zhongxiao / Dunhua area)
    major = [j for j in juncs if len(j.arms) >= 4 and max(a.hw_class for a in j.arms) >= 4 and 10.0 <= j.center_xz[0] <= 55.0 and -10.0 <= j.center_xz[1] <= 30.0]
    major.sort(key=lambda j: -j.score)
    m = major[0]
    mx, mz = m.center_xz
    print(f"[qa_audit] major intersection center=({mx:.2f}, {mz:.2f}) score={m.score:.1f} arms={len(m.arms)}")
    cam_m = _cam_from_eye_target((mx, 0.85, mz + 0.02), (mx, 0.08, mz), fov_deg=56.0)
    _run_render(scene, "qa_markings_intersection.png", 1024, 1024, 96, cam_str=cam_m)

    # Pick a minor junction (max_c == 2) with yellow crisscross box + '慢' + speed bars
    juncs_min = build_road_graph(roads, min_hw_class=1)
    minors = [j for j in juncs_min if len(j.arms) >= 3 and max(a.hw_class for a in j.arms) == 2 and 12.0 <= j.center_xz[0] <= 50.0 and -5.0 <= j.center_xz[1] <= 25.0]
    minors.sort(key=lambda j: -j.score)
    if minors:
        nx_, nz_ = minors[0].center_xz
        print(f"[qa_audit] minor box junction center=({nx_:.2f}, {nz_:.2f}) arms={len(minors[0].arms)}")
        cam_min = _cam_from_eye_target((nx_, 0.65, nz_ + 0.02), (nx_, 0.08, nz_), fov_deg=54.0)
        _run_render(scene, "qa_markings_minor_box.png", 896, 896, 96, cam_str=cam_min)

    # One-way divided boulevard street view (looking along Ren'ai Rd near spawn)
    cam_ow = _cam_from_eye_target((44.10, 0.24, 11.45), (46.20, 0.14, 11.00), fov_deg=54.0)
    _run_render(scene, "qa_vehicles_oneway.png", 1152, 648, 96, cam_str=cam_ow)

    # Two-way arterial street view (look along a two-way secondary/primary road near central Taipei)
    tw_roads = [r for r in roads if not r.is_tunnel and r.layer == 0 and (r.flags & 1) == 0 and (r.flags & 2) == 0 and r.hw_class in (3, 4) and len(r.pts_xz) >= 2]
    tw_pick = None
    for r in tw_roads:
        for i in range(len(r.pts_xz) - 1):
            ax, az = r.pts_xz[i]
            bx, bz = r.pts_xz[i + 1]
            if 15.0 <= ax <= 48.0 and 0.0 <= az <= 28.0 and math.hypot(bx - ax, bz - az) >= 0.8:
                tw_pick = (ax, az, bx, bz, r.width_m)
                break
        if tw_pick:
            break
    if tw_pick:
        ax, az, bx, bz, wm = tw_pick
        dx, dz = bx - ax, bz - az
        dl = math.hypot(dx, dz)
        ux, uz = dx / dl, dz / dl
        rx, rz = -uz, ux
        hw = max(0.055, wm * 0.005)
        mx_, mz_ = ax + dx * 0.35, az + dz * 0.35
        print(f"[qa_audit] two-way arterial at ({mx_:.2f}, {mz_:.2f}) width={wm:.1f}m")
        cam_tw = _cam_from_eye_target((mx_ + rx * (hw + 0.025), 0.22, mz_ + rz * (hw + 0.025)), (mx_ + ux * 1.4, 0.14, mz_ + uz * 1.4), fov_deg=54.0)
        _run_render(scene, "qa_vehicles_twoway.png", 1152, 648, 96, cam_str=cam_tw)

    # Pedestrian overpass stair tower close-up (parse first placed overpass_stair_tower.obj from street_instances.scene)
    si_path = _ROOT / "build" / "taipei" / "street_instances.scene"
    if not si_path.exists():
        si_path = _ROOT / "assets" / "taipei" / "street_instances.scene"
    if si_path.exists():
        ov_pos = None
        for line in si_path.read_text(encoding="utf-8").splitlines():
            if "overpass_stair_tower.obj" in line:
                parts = line.split()
                if "pos" in parts:
                    pi = parts.index("pos")
                    ox, oy, oz = float(parts[pi + 1]), float(parts[pi + 2]), float(parts[pi + 3])
                    if 10.0 <= ox <= 55.0 and -15.0 <= oz <= 35.0:
                        ov_pos = (ox, oy, oz)
                        break
        if ov_pos:
            ox, oy, oz = ov_pos
            print(f"[qa_audit] overpass stair tower at ({ox:.2f}, {oy:.3f}, {oz:.2f})")
            cam_ov = _cam_from_eye_target((ox - 0.18, oy + 0.14, oz + 0.18), (ox, oy + 0.04, oz), fov_deg=48.0)
            _run_render(scene, "qa_overpass_stairs.png", 1024, 640, 96, cam_str=cam_ov)

    # Elevated MRT station close-up (Wenhu Brown Line or first snapped elevated station)
    sts, ents, _, _ = load_osm_transit(osm_dir)
    rails = load_osm_elevated_rail(osm_dir)
    if sts and rails:
        # Pick Xihu or Technology Building on Wenhu Line
        target_st = next((s for s in sts if s.name in ("科技大樓", "西湖", "大安", "萬芳醫院")), sts[0])
        sx, sz = target_st.pos_xz
        print(f"[qa_audit] elevated MRT station '{target_st.name}' ({target_st.line_color}) at ({sx:.2f}, {sz:.2f})")
        cam_st = _cam_from_eye_target((sx - 0.95, 0.58, sz + 0.85), (sx, 0.18, sz), fov_deg=48.0)
        _run_render(scene, "qa_mrt_station.png", 1152, 648, 96, cam_str=cam_st)

    # Real OSM pedestrian underpass portal close-up (pick named underpass)
    ups = load_osm_underpasses(osm_dir, mrt_entrances=ents)
    named_u = [u for u in ups if "地下道" in u.name]
    if named_u:
        u0 = named_u[0]
        ux, uz = u0.pos_xz
        dx, dz = u0.dir_xz
        print(f"[qa_audit] underpass '{u0.name}' at ({ux:.2f}, {uz:.2f})")
        cam_u = _cam_from_eye_target((ux + dx * 0.18 - dz * 0.12, 0.18, uz + dz * 0.18 + dx * 0.12), (ux, 0.08, uz), fov_deg=48.0)
        _run_render(scene, "qa_underpass.png", 1024, 640, 96, cam_str=cam_u)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Render close-up QA audit PNGs for Taipei City.")
    ap.add_argument("--phase", choices=("props", "city", "all"), default="all")
    args = ap.parse_args(argv)
    if not RENDER_CLI.exists():
        print(f"[qa_audit] ERROR: missing {RENDER_CLI} — run 'make render-cli' first", file=sys.stderr)
        return 1
    if args.phase in ("props", "all"):
        render_props_phase()
    if args.phase in ("city", "all"):
        render_city_phase()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
