#!/usr/bin/env python3
"""Zero-dependency random Taipei viewpoint sampler for iterative visual QA.

Reads the compact RTG1 vector ground map (decimeter DEM + roads + parks) and
lightweight building footprints from districts/*.scene to pick unobstructed,
reproducible viewpoints across all 12 Taipei districts — no raw OSM JSON parsing!

Examples:
  python3 tools/sample_taipei_view.py --count 4 --render
  python3 tools/sample_taipei_view.py --seed 20270102 --mode street --district xinyi --render
  python3 tools/sample_taipei_view.py --mode auto --free-angle --count 6 --spp 64 --render
"""

from __future__ import annotations

import argparse
import json
import math
import pathlib
import random
import struct
import subprocess
import sys
import time
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.taipei.coords import wgs84_to_world_xz, world_xz_to_wgs84
from tools.taipei.districts import DISTRICT_MAP, DISTRICTS

MODES_AUTO: tuple[tuple[str, float], ...] = (
    ("street", 0.35),
    ("alley", 0.20),
    ("intersection", 0.15),
    ("riverside", 0.10),
    ("park", 0.10),
    ("aerial", 0.10),
)


def _point_in_poly(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    inside = False
    n = len(poly)
    for i in range(n):
        x1, z1 = poly[i]
        x2, z2 = poly[(i + 1) % n]
        if (z1 > pz) != (z2 > pz):
            dz = z2 - z1
            if abs(dz) > 1e-12 and px < (x2 - x1) * (pz - z1) / dz + x1:
                inside = not inside
    return inside


def _load_rtg(path: pathlib.Path) -> dict:
    raw = path.read_bytes()
    if len(raw) < 64:
        raise ValueError(f"RTG file too short: {path}")
    (
        magic, _ver, comp, raw_len,
        x0, x1, z0, z1,
        dw, dh,
        park_n, river_n, road_n, pt_count,
        _r0, _r1,
    ) = struct.unpack_from("<4sIII4f2I4I2I", raw, 0)
    if magic != b"RTG1":
        raise ValueError(f"Invalid RTG magic in {path}: {magic!r}")
    payload = zlib.decompress(raw[64:]) if comp else raw[64:]
    if len(payload) < raw_len:
        raise ValueError(f"Truncated RTG payload: {len(payload)} < {raw_len}")

    off = 0
    dem_bytes_n = dw * dh * 2
    dem = struct.unpack_from(f"<{dw * dh}H", payload, off)
    off += dem_bytes_n

    parks_raw = [struct.unpack_from("<II", payload, off + i * 8) for i in range(park_n)]
    off += park_n * 8

    rivers_raw = [struct.unpack_from("<IIf", payload, off + i * 12) for i in range(river_n)]
    off += river_n * 12

    roads_raw = [struct.unpack_from("<IHBBf", payload, off + i * 12) for i in range(road_n)]
    off += road_n * 12

    pts_flat = struct.unpack_from(f"<{pt_count * 2}H", payload, off)
    sx = (x1 - x0) / 65535.0
    sz = (z1 - z0) / 65535.0

    def get_pts(p_off: int, cnt: int) -> list[tuple[float, float]]:
        out = []
        base = p_off * 2
        for k in range(cnt):
            qx = pts_flat[base + k * 2]
            qz = pts_flat[base + k * 2 + 1]
            out.append((x0 + qx * sx, z0 + qz * sz))
        return out

    def sample_y(wx: float, wz: float) -> float:
        fx = max(0.0, min(1.0, (wx - x0) / max(1e-6, x1 - x0))) * (dw - 1)
        fz = max(0.0, min(1.0, (wz - z0) / max(1e-6, z1 - z0))) * (dh - 1)
        i0 = min(dw - 2, max(0, int(fx)))
        j0 = min(dh - 2, max(0, int(fz)))
        tx = fx - i0
        tz = fz - j0
        h00 = dem[j0 * dw + i0]
        h10 = dem[j0 * dw + i0 + 1]
        h01 = dem[(j0 + 1) * dw + i0]
        h11 = dem[(j0 + 1) * dw + i0 + 1]
        val = (h00 * (1.0 - tx) + h10 * tx) * (1.0 - tz) + (h01 * (1.0 - tx) + h11 * tx) * tz
        return val * 0.001

    parks = [get_pts(po, pc) for po, pc in parks_raw if pc >= 3]
    rivers = [(get_pts(ro, rc), hw) for ro, rc, hw in rivers_raw if rc >= 2]
    roads = [(get_pts(ro, rc), cls, flags, wm) for ro, rc, cls, flags, wm in roads_raw if rc >= 2]

    return {
        "bounds": (x0, x1, z0, z1),
        "sample_y": sample_y,
        "parks": parks,
        "rivers": rivers,
        "roads": roads,
    }


def _load_building_grid(districts_dir: pathlib.Path, cell: float = 0.50):
    grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, list[tuple[float, float]]]]] = {}
    if not districts_dir.exists():
        return grid, cell
    for sc in sorted(districts_dir.glob("*.scene")):
        for line in sc.read_text(encoding="utf-8").splitlines():
            if not line.startswith("building ") or " pts " not in line:
                continue
            head, pts_s = line.split(" pts ", 1)
            toks = head.split()
            y_top = 0.0
            for ti in range(len(toks) - 1):
                if toks[ti] == "y1":
                    y_top = float(toks[ti + 1])
                    break
            pts: list[tuple[float, float]] = []
            for p_tok in pts_s.split(";"):
                if "," not in p_tok:
                    continue
                sx, sz = p_tok.split(",", 1)
                pts.append((float(sx), float(sz)))
            if len(pts) < 3:
                continue
            xs = [q[0] for q in pts]
            zs = [q[1] for q in pts]
            entry = (min(xs), min(zs), max(xs), max(zs), y_top, pts)
            gx0 = int(math.floor(entry[0] / cell))
            gx1 = int(math.floor(entry[2] / cell))
            gz0 = int(math.floor(entry[1] / cell))
            gz1 = int(math.floor(entry[3] / cell))
            for gz in range(gz0, gz1 + 1):
                for gx in range(gx0, gx1 + 1):
                    grid.setdefault((gx, gz), []).append(entry)
    return grid, cell


def _hits_building(grid, cell: float, x: float, z: float, y: float, pad: float = 0.0) -> bool:
    gx0 = int(math.floor((x - pad) / cell))
    gx1 = int(math.floor((x + pad) / cell))
    gz0 = int(math.floor((z - pad) / cell))
    gz1 = int(math.floor((z + pad) / cell))
    for gz in range(gz0, gz1 + 1):
        for gx in range(gx0, gx1 + 1):
            for x0, z0, x1, z1, y_top, poly in grid.get((gx, gz), ()):
                if y > y_top + 0.01:
                    continue
                if x < x0 - pad or x > x1 + pad or z < z0 - pad or z > z1 + pad:
                    continue
                if _point_in_poly(x, z, poly):
                    return True
    return False


def _clear_los(grid, cell: float, ex: float, ey: float, ez: float, dx: float, dz: float, dist_w: float) -> bool:
    steps = max(4, int(math.ceil(dist_w / 0.015)))
    for i in range(steps + 1):
        d = (i / steps) * dist_w
        if _hits_building(grid, cell, ex + dx * d, ez + dz * d, ey, pad=0.004):
            return False
    return True


def _district_bbox_world(slug: str) -> tuple[float, float, float, float] | None:
    if slug == "all":
        return None
    d = DISTRICT_MAP[slug]
    s, w, n, e = d.bbox_wgs84
    x0, z1 = wgs84_to_world_xz(s, w)
    x1, z0 = wgs84_to_world_xz(n, e)
    return (x0, x1, z0, z1)


def _district_for_xz(x: float, z: float) -> str:
    lat, lon = world_xz_to_wgs84(x, z)
    best_slug = "taipei"
    best_d2 = 1e9
    for d in DISTRICTS:
        s, w, n, e = d.bbox_wgs84
        if s <= lat <= n and w <= lon <= e:
            c_lat = 0.5 * (s + n)
            c_lon = 0.5 * (w + e)
            d2 = (lat - c_lat) ** 2 + (lon - c_lon) ** 2
            if d2 < best_d2:
                best_d2 = d2
                best_slug = d.slug
    return best_slug


def _in_box(x: float, z: float, box: tuple[float, float, float, float] | None) -> bool:
    if box is None:
        return True
    return box[0] <= x <= box[1] and box[2] <= z <= box[3]


def _pick_weighted_mode(rng: random.Random) -> str:
    r = rng.random()
    acc = 0.0
    for name, w in MODES_AUTO:
        acc += w
        if r <= acc:
            return name
    return MODES_AUTO[0][0]


def _build_intersections(roads) -> list[tuple[float, float, float]]:
    """Fast local grid merger returning (x, z, dominant_angle) for major road junctions."""
    cell = 0.08
    buckets: dict[tuple[int, int], list[tuple[float, float, int, float]]] = {}
    for pts, cls, flags, wm in roads:
        if cls < 2 or cls >= 6 or (flags & 1) != 0:
            continue
        for i, (wx, wz) in enumerate(pts):
            if i + 1 < len(pts):
                nx, nz = pts[i + 1]
                dx, dz = nx - wx, nz - wz
                if dx * dx + dz * dz > 1e-4:
                    buckets.setdefault((int(round(wx / cell)), int(round(wz / cell))), []).append((wx, wz, cls, math.atan2(dz, dx)))
            if i > 0:
                px, pz = pts[i - 1]
                dx, dz = px - wx, pz - wz
                if dx * dx + dz * dz > 1e-4:
                    buckets.setdefault((int(round(wx / cell)), int(round(wz / cell))), []).append((wx, wz, cls, math.atan2(dz, dx)))
    out: list[tuple[float, float, float]] = []
    for entries in buckets.values():
        if len(entries) < 3:
            continue
        max_c = max(e[2] for e in entries)
        if max_c < 3:
            continue
        cx = sum(e[0] for e in entries) / len(entries)
        cz = sum(e[1] for e in entries) / len(entries)
        ang = entries[0][3]
        out.append((cx, cz, ang))
    return out


def _sample_candidate(
    mode: str,
    rng: random.Random,
    rtg: dict,
    b_grid,
    b_cell: float,
    box: tuple[float, float, float, float] | None,
    free_angle: bool,
    intersections: list[tuple[float, float, float]],
) -> tuple[float, float, float, float, float, float, float] | None:
    """Return (ex, ey, ez, tx, ty, tz, fov) in world units or None."""
    sample_y = rtg["sample_y"]
    roads = rtg["roads"]
    parks = rtg["parks"]
    tx0, tx1, tz0, tz1 = rtg["bounds"]

    def finish(ex: float, ez: float, eye_h_m: float, ux: float, uz: float, dist_m: float, pitch_deg: float, fov: float):
        if not (tx0 + 0.5 <= ex <= tx1 - 0.5 and tz0 + 0.5 <= ez <= tz1 - 0.5):
            return None
        ey = sample_y(ex, ez) + eye_h_m * 0.01
        if mode != "aerial":
            if _hits_building(b_grid, b_cell, ex, ez, ey, pad=0.008):
                return None
            if not _clear_los(b_grid, b_cell, ex, ey, ez, ux, uz, 0.08):
                return None
        dl = dist_m * 0.01
        pr = math.radians(pitch_deg)
        cp = math.cos(pr)
        tx = ex + ux * cp * dl
        ty = ey + math.sin(pr) * dl
        tz = ez + uz * cp * dl
        return (ex, ey, ez, tx, ty, tz, fov)

    if mode == "street":
        cands = [r for r in roads if r[1] in (2, 3, 4, 5) and (r[2] & 1) == 0]
        if not cands:
            return None
        for _ in range(40):
            pts, cls, _flags, wm = rng.choice(cands)
            i = rng.randrange(len(pts) - 1)
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            slen = math.hypot(dx, dz)
            if slen < 0.15:
                continue
            t = rng.uniform(0.2, 0.8)
            ux, uz = dx / slen, dz / slen
            rx, rz = -uz, ux
            side = rng.choice((-1.0, 1.0))
            lat = max(0.025, (wm * 0.5) * 0.01 - 0.006) * side
            ex = ax + dx * t + rx * lat
            ez = az + dz * t + rz * lat
            if not _in_box(ex, ez, box):
                continue
            if free_angle:
                ang = rng.uniform(0.0, 2.0 * math.pi)
                fx, fz = math.cos(ang), math.sin(ang)
            else:
                sgn = rng.choice((-1.0, 1.0))
                ang = math.atan2(uz * sgn, ux * sgn) + math.radians(rng.uniform(-20.0, 20.0))
                fx, fz = math.cos(ang), math.sin(ang)
            res = finish(ex, ez, rng.uniform(1.65, 2.1), fx, fz, rng.uniform(45.0, 85.0), rng.uniform(-4.0, 6.0), rng.uniform(58.0, 66.0))
            if res is not None:
                return res
        return None

    if mode == "alley":
        cands = [r for r in roads if r[1] in (0, 1) and (r[2] & 1) == 0]
        if not cands:
            return None
        for _ in range(40):
            pts, _cls, _flags, _wm = rng.choice(cands)
            i = rng.randrange(len(pts) - 1)
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            slen = math.hypot(dx, dz)
            if slen < 0.12:
                continue
            t = rng.uniform(0.25, 0.75)
            ex, ez = ax + dx * t, az + dz * t
            if not _in_box(ex, ez, box):
                continue
            if free_angle:
                ang = rng.uniform(0.0, 2.0 * math.pi)
            else:
                sgn = rng.choice((-1.0, 1.0))
                ang = math.atan2(dz * sgn, dx * sgn) + math.radians(rng.uniform(-14.0, 14.0))
            res = finish(ex, ez, 1.68, math.cos(ang), math.sin(ang), rng.uniform(35.0, 60.0), rng.uniform(-2.0, 5.0), 62.0)
            if res is not None:
                return res
        return None

    if mode == "intersection":
        if not intersections:
            return None
        for _ in range(40):
            cx, cz, base_ang = rng.choice(intersections)
            if not _in_box(cx, cz, box):
                continue
            ang_off = rng.uniform(0.0, 2.0 * math.pi) if free_angle else (base_ang + rng.choice((0.0, math.pi * 0.5, math.pi, -math.pi * 0.5)) + math.radians(rng.uniform(-18.0, 18.0)))
            ux, uz = math.cos(ang_off), math.sin(ang_off)
            ex, ez = cx - ux * 0.22, cz - uz * 0.22
            res = finish(ex, ez, 1.80, ux, uz, 48.0, rng.uniform(-3.0, 6.0), 64.0)
            if res is not None:
                return res
        return None

    if mode == "riverside":
        cands = [r for r in roads if r[1] == 8 and (r[2] & 8) == 0]
        if not cands:
            return None
        for _ in range(40):
            pts, _cls, _flags, _wm = rng.choice(cands)
            i = rng.randrange(len(pts) - 1)
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            slen = math.hypot(dx, dz)
            if slen < 0.15:
                continue
            t = rng.uniform(0.2, 0.8)
            ex, ez = ax + dx * t, az + dz * t
            if not _in_box(ex, ez, box):
                continue
            if free_angle:
                ang = rng.uniform(0.0, 2.0 * math.pi)
            else:
                sgn = rng.choice((-1.0, 1.0))
                ang = math.atan2(dz * sgn, dx * sgn) + math.radians(rng.uniform(-35.0, 35.0))
            res = finish(ex, ez, rng.uniform(1.8, 3.2), math.cos(ang), math.sin(ang), rng.uniform(60.0, 120.0), rng.uniform(-2.0, 3.0), 58.0)
            if res is not None:
                return res
        return None

    if mode == "park":
        if not parks:
            return None
        for _ in range(50):
            poly = rng.choice(parks)
            xs = [q[0] for q in poly]
            zs = [q[1] for q in poly]
            x0, x1, z0, z1 = min(xs), max(xs), min(zs), max(zs)
            if (x1 - x0) < 0.30 or (z1 - z0) < 0.30:
                continue
            ex = rng.uniform(x0 + 0.08, x1 - 0.08)
            ez = rng.uniform(z0 + 0.08, z1 - 0.08)
            if not _in_box(ex, ez, box) or not _point_in_poly(ex, ez, poly):
                continue
            ang = rng.uniform(0.0, 2.0 * math.pi)
            res = finish(ex, ez, rng.uniform(1.75, 2.8), math.cos(ang), math.sin(ang), rng.uniform(45.0, 90.0), rng.uniform(-2.0, 5.0), 58.0)
            if res is not None:
                return res
        return None

    # aerial overview
    for _ in range(40):
        if box is not None:
            ex = rng.uniform(box[0], box[1])
            ez = rng.uniform(box[2], box[3])
        else:
            d = rng.choice(DISTRICTS)
            s, w, n, e = d.bbox_wgs84
            bx0, bz1 = wgs84_to_world_xz(s, w)
            bx1, bz0 = wgs84_to_world_xz(n, e)
            ex = rng.uniform(bx0, bx1)
            ez = rng.uniform(bz0, bz1)
        ang = rng.uniform(0.0, 2.0 * math.pi)
        res = finish(ex, ez, rng.uniform(90.0, 220.0), math.cos(ang), math.sin(ang), rng.uniform(300.0, 600.0), rng.uniform(-24.0, -10.0), 48.0)
        if res is not None:
            return res
    return None


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Sample random unobstructed Taipei viewpoints for visual QA.")
    ap.add_argument("--seed", type=int, default=None, help="Deterministic RNG seed (printed for replay).")
    ap.add_argument("--count", type=int, default=3, help="Number of viewpoints to sample.")
    ap.add_argument("--mode", choices=("auto", "street", "alley", "intersection", "riverside", "park", "aerial"), default="auto")
    ap.add_argument("--district", choices=("all", *sorted(DISTRICT_MAP.keys())), default="all")
    ap.add_argument("--free-angle", action="store_true", help="Sample full 0..360 deg yaw instead of corridor-aware yaw.")
    ap.add_argument("--lighting", default="afternoon_sun", help="Lighting preset from taipei_views.json or 'random'.")
    ap.add_argument("--spp", type=int, default=64)
    ap.add_argument("--bounces", type=int, default=6)
    ap.add_argument("--width", type=int, default=800)
    ap.add_argument("--height", type=int, default=450)
    ap.add_argument("--ground-res", type=int, default=4096)
    ap.add_argument("--out-dir", default="build/taipei/samples")
    ap.add_argument("--render", action="store_true", help="Invoke build/render_cli + ppm_to_png.py for each sample.")
    args = ap.parse_args(argv)

    t0 = time.monotonic()
    seed = args.seed if args.seed is not None else int(time.time() * 1000) & 0x7FFFFFFF
    rng = random.Random(seed)
    print(f"[sample_taipei] seed={seed} mode={args.mode} district={args.district} count={args.count} free_angle={args.free_angle}", flush=True)

    rtg_path = ROOT / "build/taipei/taipei_ground.rtg"
    if not rtg_path.exists():
        rtg_path = ROOT / "assets/taipei/taipei_ground.rtg"
    scene_file = ROOT / "build/taipei/taipei_city.rtp"
    if not scene_file.exists():
        scene_file = ROOT / "assets/taipei/taipei_city.rtp"
    districts_dir = ROOT / "build/taipei/districts"
    if not districts_dir.exists():
        districts_dir = ROOT / "assets/taipei/districts"

    rtg = _load_rtg(rtg_path)
    b_grid, b_cell = _load_building_grid(districts_dir)
    intersections = _build_intersections(rtg["roads"])
    views_cfg = json.loads((ROOT / "assets/scenes/taipei_views.json").read_text(encoding="utf-8"))
    lights = views_cfg.get("lighting_presets", {})
    light_names = sorted(lights.keys()) or ["afternoon_sun"]
    box = _district_bbox_world(args.district)
    print(f"[sample_taipei] loaded rtg={rtg_path.name} ({len(rtg['roads'])} roads, {len(rtg['parks'])} parks, {len(intersections)} junctions) in {time.monotonic() - t0:.2f}s", flush=True)

    out_dir = ROOT / args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)
    samples: list[dict] = []
    min_spread_w = 4.0  # 400 m minimum distance between samples

    for idx in range(args.count):
        chosen = None
        chosen_mode = args.mode
        for attempt in range(30):
            m = _pick_weighted_mode(rng) if args.mode == "auto" else args.mode
            cand = _sample_candidate(m, rng, rtg, b_grid, b_cell, box, args.free_angle, intersections)
            if cand is None:
                continue
            ex, ey, ez = cand[0], cand[1], cand[2]
            if attempt < 20 and any(math.hypot(ex - s["eye"][0], ez - s["eye"][2]) < min_spread_w for s in samples):
                continue
            chosen = cand
            chosen_mode = m
            break
        if chosen is None:
            print(f"[sample_taipei] WARN: could not place sample {idx + 1}", file=sys.stderr)
            continue

        ex, ey, ez, tx, ty, tz, fov = chosen
        dxc, dyc, dzc = tx - ex, ty - ey, tz - ez
        dl = max(1e-6, math.sqrt(dxc * dxc + dyc * dyc + dzc * dzc))
        pitch_c = -math.asin(max(-1.0, min(1.0, dyc / dl)))
        yaw_c = math.atan2(-dxc / dl, -dzc / dl)
        lat, lon = world_xz_to_wgs84(ex, ez)
        district = _district_for_xz(ex, ez)
        lname = rng.choice(light_names) if args.lighting == "random" else args.lighting
        lp = lights.get(lname, lights.get("afternoon_sun", {}))
        vid = f"sample_{seed}_{idx + 1}_{chosen_mode}_{district}"

        entry = {
            "id": vid,
            "title": f"Random Sample #{idx + 1} ({chosen_mode}, {district})",
            "district": district,
            "mode": chosen_mode,
            "lighting": lname,
            "wgs84": [round(lat, 6), round(lon, 6)],
            "eye": [round(ex, 4), round(ey, 4), round(ez, 4)],
            "camera": {
                "mode": "look_at",
                "eye": [round(ex, 4), round(ey, 4), round(ez, 4)],
                "target": [round(tx, 4), round(ty, 4), round(tz, 4)],
                "fov": round(fov, 1),
            },
            "cam_arg": f"{tx:.4f},{ty:.4f},{tz:.4f},{yaw_c:.4f},{pitch_c:.4f},{dl:.2f},{fov:.1f}",
        }

        if args.render:
            rt0 = time.monotonic()
            cmd = [
                str(ROOT / "build/render_cli"),
                "--file", str(scene_file.relative_to(ROOT)),
                "--ground-res", str(args.ground_res),
                "--cam", entry["cam_arg"],
                "--out-name", vid,
                "--out-dir", str(out_dir.relative_to(ROOT)),
                "--backend", "auto",
                "--width", str(args.width),
                "--height", str(args.height),
                "--spp", str(args.spp),
                "--bounces", str(args.bounces),
                "--exposure", f"{float(lp.get('exposure', 1.0)):.3f}",
            ]
            if lp.get("sun"):
                cmd += ["--sun", ",".join(f"{float(s):.4f}" for s in lp["sun"])]
            if "sky" in lp:
                cmd += ["--sky", f"{float(lp['sky']):.3f}"]
            if "haze" in lp:
                cmd += ["--haze", f"{float(lp['haze']):.5f}"]
            if "sun_direct" in lp:
                cmd += ["--sun-direct", f"{float(lp['sun_direct']):.3f}"]
            subprocess.run(cmd, cwd=ROOT, check=True)
            ppm_p = out_dir / f"{vid}.ppm"
            subprocess.run([sys.executable, str(ROOT / "tools/ppm_to_png.py"), "--remove-ppm", str(ppm_p)], cwd=ROOT, check=True)
            png_p = out_dir / f"{vid}.png"
            entry["png"] = str(png_p.relative_to(ROOT))
            entry["render_s"] = round(time.monotonic() - rt0, 2)
            print(f"[sample_taipei] rendered {entry['png']} ({entry['render_s']:.2f}s) | {lat:.5f}N, {lon:.5f}E", flush=True)

        samples.append(entry)

    manifest_p = out_dir / "samples.json"
    manifest_p.write_text(json.dumps({"seed": seed, "samples": samples}, indent=2), encoding="utf-8")
    print(f"[sample_taipei] wrote {manifest_p.relative_to(ROOT)} ({len(samples)} samples, total={time.monotonic() - t0:.2f}s)", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
