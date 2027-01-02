#!/usr/bin/env python3
"""Deterministic unobstructed in-city viewpoint finder for ALL Taipei signs, road markings & props.

Scans the built Taipei City assets directly (zero external dependencies):
  - build/taipei/street_instances.scene    (all placed signs, props, vehicles, trees)
  - assets/taipei/taipei_ground.rtg        (exact RTG1 road classes, flags, widths, my_id, DEM & junctions)
  - build/taipei/districts/*.scene         (exact building footprint polygons & roof heights)
  - build/taipei/elevated_structures.scene (elevated viaduct/MRT spans for headroom/LOS checks)

Covers 92 views across 9 categories:
  - 85 placed prop OBJ types (across 81 views)
  - 11 road marking / texture-first ground detail views (RTG1 fine_street_mode)
  - Accounts for all 100 OBJ files in assets/props/ (85 placed + 10 composite sub-parts + 5 RTG1 ground details)

Usage:
  python3 tools/taipei/find_verify_views.py
  python3 tools/taipei/find_verify_views.py --override verify_sign_stop=2
  python3 tools/taipei/find_verify_views.py --gallery-md build/taipei/verify_gallery_section.md
"""

from __future__ import annotations

import argparse
import collections
import json
import math
import pathlib
import struct
import sys
import time
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.taipei.coords import world_xz_to_wgs84

# Deterministic rank overrides chosen after visual inspection via read_file
DEFAULT_OVERRIDES: dict[str, int] = {
    "verify_prop_traffic_signal": 3,
    "verify_mark_major_intersection": 2,
    "verify_mark_oneway_lanes": 2,
    "verify_prop_bus_island": 2,
    "verify_prop_park_lamp": 0,
    "verify_prop_rooftop_hvac": 5,
    "verify_prop_store_bank": 3,
    "verify_prop_ped_underpass": 2,
    "verify_brand_tea_shop": 3,
    "verify_brand_eatery_chain": 2,
    "verify_brand_telecom_3c": 2,
}

CATEGORY_ORDER = [
    ("traffic_sign", "A. MOTC Traffic Signs & Traffic-Control Props"),
    ("road_marking", "B. MOTC Road Markings & Texture-First Ground Details"),
    ("transit_prop", "C. Transit & Pedestrian Infrastructure"),
    ("vehicle_prop", "D. Vehicles & Micromobility"),
    ("street_furniture", "E. Street Furniture & Lighting"),
    ("civic_prop", "F. Civic & Institutional Frontages"),
    ("commercial_arch_prop", "G. Commercial Storefronts, Architectural & Rooftop Props"),
    ("greenery_prop", "H. Trees & Urban Greenery"),
    ("brand_prop", "I. Chained-Brand Storefronts & Service Stations (Zero-Trademark)"),
]

# ---------------------------------------------------------------------------
# Spatial utilities
# ---------------------------------------------------------------------------

def _cell(x: float, z: float, cs: float) -> tuple[int, int]:
    return (int(math.floor(x / cs)), int(math.floor(z / cs)))


def _point_in_poly_2d(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    inside = False
    n = len(poly)
    if n < 3:
        return False
    j = n - 1
    for i in range(n):
        xi, zi = poly[i]
        xj, zj = poly[j]
        if (zi > pz) != (zj > pz):
            t = (pz - zi) / ((zj - zi) if abs(zj - zi) > 1e-12 else 1e-12)
            if px < xi + (xj - xi) * t:
                inside = not inside
        j = i
    return inside


def _dist_seg_sq(px: float, pz: float, ax: float, az: float, bx: float, bz: float) -> float:
    dx, dz = bx - ax, bz - az
    l2 = dx * dx + dz * dz
    if l2 < 1e-10:
        return (px - ax) ** 2 + (pz - az) ** 2
    t = max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / l2))
    qx, qz = ax + t * dx, az + t * dz
    return (px - qx) ** 2 + (pz - qz) ** 2


def _norm3(v: tuple[float, float, float]) -> tuple[float, float, float]:
    l = math.sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2])
    if l < 1e-8:
        return (0.0, 1.0, 0.0)
    return (v[0] / l, v[1] / l, v[2] / l)


def _norm2(x: float, z: float) -> tuple[float, float]:
    l = math.hypot(x, z)
    return (x / l, z / l) if l > 1e-8 else (0.0, -1.0)


def _ang_diff(a: float, b: float) -> float:
    d = abs(math.fmod(a - b, 2.0 * math.pi))
    return (2.0 * math.pi - d) if d > math.pi else d


# ---------------------------------------------------------------------------
# RTG1 decoder (mirrors src/io/ground_gen.h & src/io/ground_gen.cpp)
# ---------------------------------------------------------------------------

class RtgData:
    def __init__(self, path: pathlib.Path) -> None:
        raw = path.read_bytes()
        hdr = struct.unpack_from("<4sIIIffffIIIIII2I", raw, 0)
        magic, version, flags, raw_size = hdr[0], hdr[1], hdr[2], hdr[3]
        if magic != b"RTG1" or version != 1:
            raise ValueError(f"Unsupported RTG header in {path}: magic={magic!r} version={version}")
        self.x0, self.x1, self.z0, self.z1 = hdr[4], hdr[5], hdr[6], hdr[7]
        self.dem_nx, self.dem_nz = hdr[8], hdr[9]
        self.park_count, self.river_count, self.road_count, self.total_points = hdr[10], hdr[11], hdr[12], hdr[13]
        payload = zlib.decompress(raw[64:]) if (flags & 1) else raw[64 : 64 + raw_size]
        off = 0
        dem_n = self.dem_nx * self.dem_nz
        self.dem_dm = struct.unpack_from(f"<{dem_n}H", payload, off)
        off += dem_n * 2
        off += self.park_count * 8
        off += self.river_count * 12
        self.roads: list[tuple[int, int, int, int, float]] = []
        for _ in range(self.road_count):
            self.roads.append(struct.unpack_from("<IHBBf", payload, off))
            off += 12
        pts_u16 = struct.unpack_from(f"<{self.total_points * 2}H", payload, off)
        qx = (self.x1 - self.x0) / 65535.0
        qz = (self.z1 - self.z0) / 65535.0
        self.pts: list[tuple[float, float]] = [
            (self.x0 + pts_u16[i * 2] * qx, self.z0 + pts_u16[i * 2 + 1] * qz)
            for i in range(self.total_points)
        ]

    def sample_y(self, wx: float, wz: float) -> float:
        fx = max(0.0, min(1.0, (wx - self.x0) / max(1e-6, self.x1 - self.x0)))
        fz = max(0.0, min(1.0, (wz - self.z0) / max(1e-6, self.z1 - self.z0)))
        gx = fx * (self.dem_nx - 1)
        gz = fz * (self.dem_nz - 1)
        i0 = max(0, min(self.dem_nx - 2, int(math.floor(gx))))
        j0 = max(0, min(self.dem_nz - 2, int(math.floor(gz))))
        tx, tz = gx - i0, gz - j0
        nx = self.dem_nx
        h00 = self.dem_dm[j0 * nx + i0] * 0.1
        h10 = self.dem_dm[j0 * nx + i0 + 1] * 0.1
        h01 = self.dem_dm[(j0 + 1) * nx + i0] * 0.1
        h11 = self.dem_dm[(j0 + 1) * nx + i0 + 1] * 0.1
        hm = (h00 * (1.0 - tx) + h10 * tx) * (1.0 - tz) + (h01 * (1.0 - tx) + h11 * tx) * tz
        return hm * 0.01


def _cluster_local_arms(raw: list[tuple[float, float, int, bool, int]]) -> list[tuple[float, float, int, bool, int]]:
    if not raw:
        return []
    ord_arms = sorted(raw, key=lambda a: (a[2], a[1]), reverse=True)
    merge_rad = math.radians(30.0)
    groups: list[list[tuple[float, float, int, bool, int]]] = []
    for a in ord_arms:
        hit = False
        for g in groups:
            if _ang_diff(a[0], g[0][0]) <= merge_rad:
                g.append(a)
                hit = True
                break
        if not hit:
            groups.append([a])
    out: list[tuple[float, float, int, bool, int]] = []
    for g in groups:
        sx = sz = 0.0
        max_c = 0
        max_w = 0.0
        ow_cnt = 0
        has_out = has_in = False
        for ang, wm, cls, ow, owd in g:
            wt = float(cls + 1)
            sx += math.cos(ang) * wt
            sz += math.sin(ang) * wt
            max_c = max(max_c, cls)
            max_w = max(max_w, wm)
            if ow:
                ow_cnt += 1
                if owd > 0:
                    has_out = True
                elif owd < 0:
                    has_in = True
        w_m = max_w
        ow = False
        ow_dir = 0
        if len(g) >= 2 and ow_cnt >= 2 and has_out and has_in:
            w_m = min(38.0, g[0][1] + g[1][1] + 3.0)
            ow = False
            ow_dir = 0
        elif ow_cnt == len(g) and (has_out != has_in):
            ow = True
            ow_dir = 1 if has_out else -1
        out.append((math.atan2(sz, sx), w_m, max_c, ow, ow_dir))
    out.sort(key=lambda a: a[0])
    return out


def build_rtg_junctions(rtg: RtgData) -> list[dict]:
    cell = 0.05
    buckets: dict[tuple[int, int], list[tuple[float, float, int, bool, int]]] = collections.defaultdict(list)
    sums: dict[tuple[int, int], list[float]] = collections.defaultdict(lambda: [0.0, 0.0, 0.0])

    def push_arm(wx: float, wz: float, dx: float, dz: float, wm: float, cls: int, is_ow: bool, owd: int) -> None:
        if math.hypot(dx, dz) < 0.025:
            return
        k = (round(wx / cell), round(wz / cell))
        buckets[k].append((math.atan2(dz, dx), wm, cls, is_ow, owd))
        s = sums[k]
        s[0] += wx
        s[1] += wz
        s[2] += 1.0

    for pt_off, pt_cnt, cls, flags, width_m in rtg.roads:
        if cls < 1 or cls >= 6 or (flags & 1) != 0 or pt_cnt < 2:
            continue
        is_ow = (flags & 2) != 0
        for i in range(pt_cnt):
            wx, wz = rtg.pts[pt_off + i]
            if i + 1 < pt_cnt:
                nx, nz = rtg.pts[pt_off + i + 1]
                push_arm(wx, wz, nx - wx, nz - wz, width_m, cls, is_ow, 1 if is_ow else 0)
            if i > 0:
                px, pz = rtg.pts[pt_off + i - 1]
                push_arm(wx, wz, px - wx, pz - wz, width_m, cls, is_ow, -1 if is_ow else 0)

    raws: list[tuple[float, float, float, list]] = []
    for k, arms in buckets.items():
        if len(arms) < 2:
            continue
        cl = _cluster_local_arms(arms)
        if len(cl) < 3:
            continue
        s = sums[k]
        sc = sum(a[2] * 10.0 + a[1] for a in cl)
        raws.append((sc, s[0] / s[2], s[1] / s[2], cl))
    raws.sort(key=lambda t: t[0], reverse=True)

    juncs: list[dict] = []
    for sc, wx, wz, arms in raws:
        merged = False
        for ex in juncs:
            if math.hypot(wx - ex["wx"], wz - ex["wz"]) <= 0.34:
                w0 = max(ex["score"], 1.0)
                w1 = max(sc, 1.0)
                ex["wx"] = (ex["wx"] * w0 + wx * w1) / (w0 + w1)
                ex["wz"] = (ex["wz"] * w0 + wz * w1) / (w0 + w1)
                ex["score"] += sc * 0.25
                ex["arms"].extend(arms)
                merged = True
                break
        if not merged:
            juncs.append({"wx": wx, "wz": wz, "score": sc, "arms": list(arms)})

    out: list[dict] = []
    for jc in juncs:
        arms = _cluster_local_arms(jc["arms"])
        if len(arms) < 3:
            continue
        max_c = max(a[2] for a in arms)
        max_hw_m = max(max(5.5, a[1] * 0.5) for a in arms)
        apron_m = (max_hw_m + 5.6) if max_c >= 3 else ((max_hw_m + 3.2) if max_c == 2 else (max_hw_m + 1.8))
        out.append({
            "wx": jc["wx"],
            "wz": jc["wz"],
            "max_c": max_c,
            "apron_m": apron_m,
            "arms": arms,
        })
    return out


# ---------------------------------------------------------------------------
# Spatial occlusion indices (buildings, elevated viaducts, props)
# ---------------------------------------------------------------------------

class SpatialWorld:
    def __init__(self, rtg: RtgData) -> None:
        self.rtg = rtg
        self.bld_cs = 0.5
        self.bld_grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, list[tuple[float, float]]]]] = collections.defaultdict(list)
        self.via_cs = 0.5
        self.via_grid: dict[tuple[int, int], list[tuple[float, float, float, float, float]]] = collections.defaultdict(list)
        self.inst_cs = 0.25
        self.inst_grid: dict[tuple[int, int], list[tuple[str, float, float, float, float]]] = collections.defaultdict(list)
        self.by_prop: dict[str, list[tuple[float, float, float, float]]] = collections.defaultdict(list)

    def load_buildings(self, dist_dir: pathlib.Path) -> int:
        count = 0
        for p in sorted(dist_dir.glob("*.scene")):
            with p.open("r", encoding="utf-8", errors="ignore") as f:
                for line in f:
                    if not line.startswith("building "):
                        continue
                    idx_pts = line.find(" pts ")
                    if idx_pts < 0:
                        continue
                    toks = line[:idx_pts].split()
                    try:
                        y1 = float(toks[4])
                    except (IndexError, ValueError):
                        continue
                    pts: list[tuple[float, float]] = []
                    for tok in line[idx_pts + 5 :].strip().split(";"):
                        if "," not in tok:
                            continue
                        sx, sz = tok.split(",", 1)
                        pts.append((float(sx), float(sz)))
                    if len(pts) < 3:
                        continue
                    xs = [q[0] for q in pts]
                    zs = [q[1] for q in pts]
                    x0, x1, z0, z1 = min(xs), max(xs), min(zs), max(zs)
                    rec = (x0, x1, z0, z1, y1, pts)
                    cx0, cz0 = _cell(x0, z0, self.bld_cs)
                    cx1, cz1 = _cell(x1, z1, self.bld_cs)
                    for cz in range(cz0, cz1 + 1):
                        for cx in range(cx0, cx1 + 1):
                            self.bld_grid[(cx, cz)].append(rec)
                    count += 1
        return count

    def load_elevated(self, elev_path: pathlib.Path) -> int:
        count = 0
        if elev_path.exists():
            with elev_path.open("r", encoding="utf-8", errors="ignore") as f:
                for line in f:
                    if not line.startswith("sweep "):
                        continue
                    idx_pts = line.find(" pts ")
                    if idx_pts < 0:
                        continue
                    pts = []
                    for tok in line[idx_pts + 5 :].strip().split(";"):
                        parts = tok.split(",")
                        if len(parts) == 3:
                            pts.append((float(parts[0]), float(parts[1]), float(parts[2])))
                    for i in range(len(pts) - 1):
                        ax, ay, az = pts[i]
                        bx, by, bz = pts[i + 1]
                        self._add_via(ax, az, bx, bz, max(ay, by))
                        count += 1
        for pt_off, pt_cnt, cls, flags, width_m in self.rtg.roads:
            if (flags & 1) != 0 and cls >= 2 and cls <= 6:
                for i in range(pt_cnt - 1):
                    ax, az = self.rtg.pts[pt_off + i]
                    bx, bz = self.rtg.pts[pt_off + i + 1]
                    self._add_via(ax, az, bx, bz, self.rtg.sample_y(ax, az) + 0.08)
                    count += 1
        return count

    def _add_via(self, ax: float, az: float, bx: float, bz: float, y_top: float) -> None:
        pad = 0.14
        x0, x1 = min(ax, bx) - pad, max(ax, bx) + pad
        z0, z1 = min(az, bz) - pad, max(az, bz) + pad
        rec = (ax, az, bx, bz, y_top)
        cx0, cz0 = _cell(x0, z0, self.via_cs)
        cx1, cz1 = _cell(x1, z1, self.via_cs)
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                self.via_grid[(cx, cz)].append(rec)

    def load_instances(self, scene_path: pathlib.Path) -> int:
        count = 0
        with scene_path.open("r", encoding="utf-8", errors="ignore") as f:
            for line in f:
                if not line.startswith("instance "):
                    continue
                toks = line.split()
                if len(toks) < 6 or toks[2] != "pos":
                    continue
                name = pathlib.PurePosixPath(toks[1]).name
                x, y, z = float(toks[3]), float(toks[4]), float(toks[5])
                ry = 0.0
                for i in range(6, len(toks) - 3):
                    if toks[i] == "rot":
                        ry = float(toks[i + 2])
                        break
                self.by_prop[name].append((x, y, z, ry))
                self.inst_grid[_cell(x, z, self.inst_cs)].append((name, x, y, z, ry))
                count += 1
        return count

    def near_building(self, x: float, z: float, y_eye: float, pad: float = 0.0) -> bool:
        cx0, cz0 = _cell(x - pad, z - pad, self.bld_cs)
        cx1, cz1 = _cell(x + pad, z + pad, self.bld_cs)
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for x0, x1, z0, z1, y1, poly in self.bld_grid.get((cx, cz), ()):
                    if y_eye > y1 + 0.01:
                        continue
                    if x < x0 - pad or x > x1 + pad or z < z0 - pad or z > z1 + pad:
                        continue
                    if _point_in_poly_2d(x, z, poly):
                        return True
                    if pad > 0.0:
                        n = len(poly)
                        p2 = pad * pad
                        for i in range(n):
                            ax, az = poly[i]
                            bx, bz = poly[(i + 1) % n]
                            if _dist_seg_sq(x, z, ax, az, bx, bz) < p2:
                                return True
        return False

    def near_viaduct(self, x: float, z: float, dist_m: float = 16.0) -> bool:
        r = dist_m / 100.0
        r2 = r * r
        cx0, cz0 = _cell(x - r, z - r, self.via_cs)
        cx1, cz1 = _cell(x + r, z + r, self.via_cs)
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for ax, az, bx, bz, _ in self.via_grid.get((cx, cz), ()):
                    if _dist_seg_sq(x, z, ax, az, bx, bz) < r2:
                        return True
        return False

    def los_clear_buildings(self, eye: tuple[float, float, float], tgt: tuple[float, float, float], pad: float = 0.006, skip_last_m: float = 0.0) -> bool:
        d = math.hypot(tgt[0] - eye[0], tgt[2] - eye[2])
        if d < 1e-6:
            return True
        steps = max(4, int(d / 0.012))
        t_max = max(0.2, 1.0 - (skip_last_m * 0.01) / d)
        for i in range(steps + 1):
            t = (i / steps) * t_max
            x = eye[0] + (tgt[0] - eye[0]) * t
            y = eye[1] + (tgt[1] - eye[1]) * t
            z = eye[2] + (tgt[2] - eye[2]) * t
            if self.near_building(x, z, y, pad=pad):
                return False
        return True

    def count_clutter_in_ray(
        self,
        eye: tuple[float, float, float],
        tgt: tuple[float, float, float],
        ignore_pt: tuple[float, float] | None = None,
        ignore_names: set[str] | None = None,
        r_mult: float = 1.0,
    ) -> float:
        ex, _, ez = eye
        tx, _, tz = tgt
        penalty = 0.0
        x0, x1 = min(ex, tx) - 0.14, max(ex, tx) + 0.14
        z0, z1 = min(ez, tz) - 0.14, max(ez, tz) + 0.14
        cx0, cz0 = _cell(x0, z0, self.inst_cs)
        cx1, cz1 = _cell(x1, z1, self.inst_cs)
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for name, ix, _, iz, _ in self.inst_grid.get((cx, cz), ()):
                    if ignore_names and name in ignore_names:
                        continue
                    if ignore_pt and math.hypot(ix - ignore_pt[0], iz - ignore_pt[1]) < 0.004:
                        continue
                    d_ray = math.sqrt(_dist_seg_sq(ix, iz, ex, ez, tx, tz))
                    d_tgt = math.hypot(ix - tx, iz - tz)
                    if name.startswith("tree_"):
                        rad = 0.055 * r_mult
                        if d_ray < rad or d_tgt < rad:
                            penalty += 15.0
                    elif "bus" in name:
                        if d_ray < 0.060 * r_mult or d_tgt < 0.080 * r_mult:
                            penalty += 18.0
                    elif any(k in name for k in ("sedan", "suv", "van", "ambulance")):
                        if d_ray < 0.036 * r_mult or d_tgt < 0.050 * r_mult:
                            penalty += 10.0
                    elif "scooter" in name:
                        if d_ray < 0.018 * r_mult or d_tgt < 0.024 * r_mult:
                            penalty += 4.0
                    elif any(k in name for k in ("arcade", "shelter", "mrt_", "overpass", "underpass", "civic_")):
                        if d_ray < 0.055 * r_mult or d_tgt < 0.050 * r_mult:
                            penalty += 18.0
                    elif any(k in name for k in ("street_lamp", "traffic_signal", "pedestrian_signal", "utility_box", "postbox", "sign_", "bollard", "hydrant", "trash_bin", "potted")):
                        if d_ray < 0.014 * r_mult:
                            penalty += 5.0
        return penalty

    def nearby_prop_count(self, name: str, x: float, z: float, rad: float) -> int:
        cnt = 0
        r2 = rad * rad
        cx0, cz0 = _cell(x - rad, z - rad, self.inst_cs)
        cx1, cz1 = _cell(x + rad, z + rad, self.inst_cs)
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for n, ix, _, iz, _ in self.inst_grid.get((cx, cz), ()):
                    if n == name and (ix - x) ** 2 + (iz - z) ** 2 <= r2:
                        cnt += 1
        return cnt

    def nearby_prop_nearest(self, name: str, x: float, z: float, rad: float) -> tuple[float, float, float, float] | None:
        best = None
        best_d2 = rad * rad
        cx0, cz0 = _cell(x - rad, z - rad, self.inst_cs)
        cx1, cz1 = _cell(x + rad, z + rad, self.inst_cs)
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for n, ix, iy, iz, ry in self.inst_grid.get((cx, cz), ()):
                    if n == name:
                        d2 = (ix - x) ** 2 + (iz - z) ** 2
                        if d2 < best_d2:
                            best_d2 = d2
                            best = (ix, iy, iz, ry)
        return best


# ---------------------------------------------------------------------------
# Prop view specification table (65 views covering all 71 placed OBJ props!)
# tuple fields:
#   (vid, category, prop_name, title, ref, angle_mode, tgt_y_off, eye_y_off, dist, fov, extra_targets)
# ---------------------------------------------------------------------------

PROP_SPECS: list[tuple[str, str, str, str, str, str, float, float, float, float, list[str]]] = [
    # --- A. MOTC Traffic Signs & Traffic-Control Props (17 views, 18 OBJ files) ---
    ("verify_sign_stop", "traffic_sign", "sign_stop_tw.obj", "MOTC Regulatory STOP Sign (停車再開)", "Art. 58", "neg_z", 0.0235, 0.022, 0.032, 38.0, []),
    ("verify_sign_yield", "traffic_sign", "sign_yield_tw.obj", "MOTC Regulatory YIELD Sign (讓路)", "Art. 57", "neg_z", 0.0235, 0.022, 0.034, 38.0, []),
    ("verify_sign_speed_50", "traffic_sign", "sign_speed_50_tw.obj", "MOTC Regulatory Speed Limit 50 (速限 50)", "Art. 60", "neg_z", 0.0235, 0.022, 0.032, 38.0, []),
    ("verify_sign_no_entry", "traffic_sign", "sign_no_entry_tw.obj", "MOTC Regulatory NO ENTRY (禁止進入)", "Art. 73", "neg_z", 0.0235, 0.022, 0.032, 38.0, []),
    ("verify_sign_oneway", "traffic_sign", "sign_oneway_tw.obj", "MOTC Regulatory ONE WAY (單行道)", "Art. 75", "neg_z", 0.0240, 0.022, 0.034, 38.0, []),
    ("verify_sign_no_parking", "traffic_sign", "sign_no_parking_tw.obj", "MOTC Regulatory NO STOPPING (禁止臨時停車)", "Art. 78", "neg_z", 0.0235, 0.022, 0.032, 38.0, []),
    ("verify_sign_hook_turn", "traffic_sign", "sign_hook_turn_tw.obj", "MOTC Two-Stage Hook Turn (機慢車兩段左轉)", "Art. 65", "neg_z", 0.0240, 0.022, 0.032, 38.0, []),
    ("verify_sign_warn_ped", "traffic_sign", "sign_warn_ped_tw.obj", "MOTC Warning Pedestrian / School (注意行人/當心兒童)", "Art. 46", "neg_z_ped", 0.0240, 0.022, 0.036, 40.0, []),
    ("verify_sign_warn_signal", "traffic_sign", "sign_warn_signal_tw.obj", "MOTC Warning Signal Ahead (注意號誌)", "Art. 47", "neg_z", 0.0240, 0.022, 0.034, 38.0, []),
    ("verify_sign_guide_crossing", "traffic_sign", "sign_guide_crossing_tw.obj", "MOTC Guide Pedestrian Crossing (行人穿越道)", "Art. 114", "neg_z", 0.0240, 0.022, 0.032, 38.0, []),
    ("verify_sign_chevron_delin", "traffic_sign", "sign_chevron_hazard_tw.obj", "MOTC Refuge-Island Hazard Chevron & Delineators (危險標記+回復式導桿)", "Art. 137", "neg_z", 0.0090, 0.020, 0.055, 46.0, ["delineator_post_tw.obj"]),
    ("verify_convex_mirror", "traffic_sign", "convex_mirror_tw.obj", "Blind-Corner Orange-Hooded Convex Mirror (凸面鏡)", "Street Prop", "neg_z", 0.0240, 0.022, 0.036, 40.0, []),
    ("verify_speed_camera", "traffic_sign", "speed_camera_tw.obj", "Fixed Speed Enforcement Camera Pole (測速照相桿)", "Enforcement", "neg_z", 0.0250, 0.022, 0.052, 45.0, []),
    ("verify_signal_controller", "traffic_sign", "signal_controller_box.obj", "MOTC Art. 225 Stainless Signal Controller Cabinet (號誌控制器箱)", "Art. 225", "neg_z", 0.0080, 0.011, 0.036, 42.0, []),
    ("verify_prop_traffic_signal", "traffic_sign", "traffic_signal_assembly.obj", "Cantilever Traffic Signal & Bilingual Street Sign (懸臂號誌+雙語路名牌)", "Art. 194", "neg_x_34", 0.0440, 0.026, 0.105, 50.0, ["street_sign_face.obj"]),
    ("verify_sign_road_name_cantilever", "traffic_sign", "street_sign_face.obj", "Cantilever LED Bilingual Road-Name Sign (懸臂雙語路名牌)", "Art. 103", "sign_face_cant", 0.0525, 0.0510, 0.027, 42.0, []),
    ("verify_sign_road_name_lamp", "traffic_sign", "street_lamp_sign_face.obj", "Street-Lamp Clamped Bilingual Road-Name Sign (路燈桿附掛路名牌)", "Taipei Policy", "sign_face_lamp", 0.0315, 0.0310, 0.017, 40.0, []),
    ("verify_prop_ped_signal", "traffic_sign", "pedestrian_signal_post.obj", "Dual-Panel Pedestrian Signal Post (行人專用號誌)", "Art. 207", "neg_x_34", 0.0240, 0.020, 0.048, 44.0, []),
    ("verify_overhead_gantry", "traffic_sign", "overhead_gantry_sign.obj", "Emerald Overhead Arterial Directional Gantry (門架式方向指示標誌)", "Art. 103", "neg_x", 0.0560, 0.032, 0.190, 52.0, []),

    # --- C. Transit & Pedestrian Infrastructure (9 views, 9 OBJ files) ---
    ("verify_prop_mrt_canopy", "transit_prop", "mrt_entrance_canopy.obj", "Taipei MRT Curved Glass Canopy Exit (拱型玻璃捷運出入口)", "MRT Exit", "neg_x_34", 0.0180, 0.022, 0.105, 48.0, []),
    ("verify_prop_mrt_box", "transit_prop", "mrt_exit_box_canopy.obj", "Taipei MRT Cantilevered Box Pavilion Exit (方盒型捷運出入口)", "MRT Exit", "neg_x_34", 0.0190, 0.022, 0.105, 48.0, []),
    ("verify_prop_mrt_open_stair", "transit_prop", "mrt_exit_open_stair.obj", "Taipei MRT Open-Air Sunken Stairwell Exit (露天階梯捷運出入口)", "MRT Exit", "neg_x_34", 0.0170, 0.024, 0.095, 48.0, []),
    ("verify_prop_mrt_elevator", "transit_prop", "mrt_exit_elevator.obj", "Taipei MRT Accessible Glass Elevator Kiosk (捷運無障礙電梯)", "MRT Exit", "neg_z_34", 0.0200, 0.020, 0.080, 46.0, []),
    ("verify_prop_bus_island", "transit_prop", "bus_island_station.obj", "Dedicated Bus-Lane Median Island Station (公車專用道候車亭)", "Transit", "side_best2", 0.0160, 0.024, 0.165, 52.0, []),
    ("verify_prop_bus_shelter", "transit_prop", "bus_shelter_unit.obj", "Cantilevered Steel & Glass Bus Shelter (玻璃公車候車亭)", "Transit", "neg_z_34", 0.0130, 0.018, 0.072, 46.0, []),
    ("verify_prop_bus_pole", "transit_prop", "bus_stop_pole.obj", "Smart E-Paper Solar Bus Stop Pole (智慧電子紙公車站牌)", "Transit", "best4", 0.0170, 0.018, 0.045, 42.0, []),
    ("verify_prop_overpass_stair", "transit_prop", "overpass_stair_tower.obj", "Pedestrian Overpass Access Staircase (人行天橋階梯)", "Pedestrian", "side_best2", 0.0280, 0.028, 0.135, 50.0, []),
    ("verify_prop_ped_underpass", "transit_prop", "ped_underpass_entry.obj", "Pedestrian Underpass Portal (人行地下道入口)", "Pedestrian", "neg_x_34", 0.0150, 0.020, 0.082, 48.0, []),

    # --- D. Vehicles & Micromobility (8 views, 8 OBJ files) ---
    ("verify_prop_city_bus", "vehicle_prop", "city_bus_taipei.obj", "Taipei Low-Floor City Bus (低地板市區公車, 11.2 m)", "Vehicle", "pos_x_34", 0.0160, 0.024, 0.135, 48.0, []),
    ("verify_prop_taxi", "vehicle_prop", "sedan_taxi_taipei.obj", "Taipei Yellow Taxi Sedan (計程車小黃)", "Vehicle", "pos_x_34", 0.0085, 0.016, 0.068, 44.0, []),
    ("verify_prop_sedan", "vehicle_prop", "sedan_car_taipei.obj", "Silver Passenger Sedan (自小客車)", "Vehicle", "pos_x_34", 0.0085, 0.016, 0.068, 44.0, []),
    ("verify_prop_suv", "vehicle_prop", "suv_van_taipei.obj", "Compact SUV / Utility Van (休旅車/廂型車)", "Vehicle", "pos_x_34", 0.0100, 0.018, 0.072, 44.0, []),
    ("verify_prop_ambulance", "vehicle_prop", "civic_ambulance_taipei.obj", "Emergency Ambulance (救護車, 5.2 m)", "Emergency", "pos_x_34", 0.0110, 0.019, 0.080, 44.0, []),
    ("verify_prop_scooter", "vehicle_prop", "scooter_taipei.obj", "Taiwanese Commuter Scooter (機車)", "Vehicle", "pos_x_34", 0.0065, 0.014, 0.036, 40.0, []),
    ("verify_prop_scooter_row", "vehicle_prop", "scooter_row_taipei.obj", "Curbside Row of 4 Parked Scooters (機車停放列)", "Micromobility", "neg_z_34", 0.0060, 0.017, 0.056, 46.0, []),
    ("verify_prop_youbike", "vehicle_prop", "youbike_rack_unit.obj", "YouBike 2.0 Bike-Share Dock (微笑單車租賃站)", "Micromobility", "side_best2", 0.0060, 0.016, 0.056, 44.0, []),

    # --- E. Street Furniture & Lighting (11 views, 13 OBJ files) ---
    ("verify_prop_street_lamp", "street_furniture", "street_lamp_assembly.obj", "Gooseneck LED Street Lamp & Clamped Road-Name Sign (路燈+路名牌)", "Lighting", "lamp_sign", 0.0440, 0.028, 0.115, 50.0, ["street_lamp_sign_frame.obj", "street_lamp_sign_face.obj"]),
    ("verify_prop_median_lamp", "street_furniture", "street_lamp_median_assembly.obj", "Dual-Arm Median LED Street Lamp (中央分隔島雙臂路燈)", "Lighting", "side_best2", 0.0460, 0.028, 0.145, 52.0, []),
    ("verify_prop_park_lamp", "street_furniture", "park_lamp_globe.obj", "Dual-Globe Park Path Lamp (公園雙球型景觀燈)", "Lighting", "best4", 0.0210, 0.018, 0.068, 46.0, []),
    ("verify_prop_bollard", "street_furniture", "bollard_post.obj", "Reflective Stainless Sidewalk Bollard (反光不鏽鋼車阻)", "Furniture", "best4", 0.0050, 0.011, 0.026, 38.0, []),
    ("verify_prop_barrier_rail", "street_furniture", "street_barrier_rail.obj", "Galvanized Sidewalk Guardrail (人行道防護欄杆)", "Furniture", "side_best2", 0.0050, 0.014, 0.050, 44.0, []),
    ("verify_prop_hydrant", "street_furniture", "hydrant_taipei.obj", "Crimson Taipei Fire Hydrant (消防栓)", "Utility", "best4", 0.0048, 0.011, 0.026, 38.0, []),
    ("verify_prop_postbox", "street_furniture", "postbox_taipei.obj", "Red & Green Twin Post Mailbox (雙色郵筒)", "Furniture", "neg_z_34", 0.0080, 0.014, 0.036, 42.0, []),
    ("verify_prop_trash_bin", "street_furniture", "trash_bin_taipei.obj", "Dual-Compartment Sidewalk Trash Bin (雙格分類垃圾桶)", "Furniture", "best4", 0.0060, 0.013, 0.032, 42.0, []),
    ("verify_prop_utility_box", "street_furniture", "utility_box_taipei.obj", "Sage-Green Sidewalk Transformer Cabinet (台電變電箱)", "Utility", "best4", 0.0075, 0.014, 0.038, 42.0, []),
    ("verify_prop_park_bench", "street_furniture", "park_bench_taipei.obj", "Wood-Slat & Cast-Iron Park Bench (公園長椅)", "Furniture", "neg_z_34", 0.0048, 0.013, 0.042, 42.0, []),
    ("verify_prop_park_pavilion", "street_furniture", "park_pavilion_unit.obj", "Octagonal Taiwanese Park Gazebo (公園八角涼亭)", "Park", "best4", 0.0240, 0.022, 0.135, 48.0, []),

    # --- F. Civic & Institutional Frontages (5 views, 5 OBJ files) ---
    ("verify_prop_school_gate", "civic_prop", "civic_school_gate.obj", "Brick & Granite School Gate (學校校門)", "Civic", "neg_z_34", 0.0200, 0.022, 0.105, 48.0, []),
    ("verify_prop_hospital_sign", "civic_prop", "civic_hospital_sign.obj", "Hospital Cross Totem & Drop-Off Canopy (醫院標誌雨庇)", "Civic", "neg_z_34", 0.0220, 0.022, 0.095, 48.0, []),
    ("verify_prop_police_totem", "civic_prop", "civic_police_totem.obj", "Police Station Beacon Totem & Header (警察局標誌燈柱)", "Civic", "neg_z_34", 0.0200, 0.020, 0.080, 46.0, []),
    ("verify_prop_fire_bay", "civic_prop", "civic_fire_bay.obj", "Crimson Fire Station Bay Portal (消防隊車庫門面)", "Civic", "neg_z_34", 0.0210, 0.022, 0.095, 48.0, []),
    ("verify_prop_elder_care", "civic_prop", "civic_elder_care_canopy.obj", "Accessible Elder-Care Center Canopy (長照日照中心雨庇)", "Civic", "neg_z_34", 0.0170, 0.020, 0.085, 46.0, []),
    ("verify_prop_underground_parking", "civic_prop", "underground_parking_entry.obj", "Underground Parking Ramp Portal (地下停車場入口)", "Parking", "neg_z_34", 0.0170, 0.022, 0.105, 48.0, []),
    ("verify_prop_church_facade", "civic_prop", "civic_church_facade.obj", "Christian Church Entrance Frontage & Cross (教會入口立面)", "Civic", "neg_z_34", 0.0260, 0.024, 0.110, 48.0, []),
    ("verify_prop_doorplate_tw", "civic_prop", "doorplate_taipei_green.obj", "Taipei Emerald-Green Enamel Doorplate (臺北市綠底門牌)", "Address", "neg_z", 0.0235, 0.0235, 0.020, 38.0, []),

    # --- G. Commercial Storefronts, Architectural & Rooftop Props (11 views, 13 OBJ files) ---
    ("verify_prop_qilou_arcade", "commercial_arch_prop", "shopfront_arcade_unit.obj", "Taipei Qilou Covered Arcade Bay (騎樓店面單元)", "Architecture", "neg_z_34", 0.0190, 0.020, 0.125, 50.0, []),
    ("verify_prop_shop_awning", "commercial_arch_prop", "shop_awning_unit.obj", "Striped Retractable Storefront Awning (條紋遮雨棚)", "Commercial", "neg_z_34", 0.0250, 0.020, 0.088, 46.0, []),
    ("verify_prop_store_conv", "commercial_arch_prop", "storefront_convenience.obj", "Generic Tri-Stripe Convenience Store Fascia (超商招牌)", "Commercial", "neg_z_34", 0.0330, 0.022, 0.095, 46.0, []),
    ("verify_prop_store_pharm", "commercial_arch_prop", "storefront_pharmacy.obj", "Generic Pharmacy Fascia with Cross Relief (藥局招牌)", "Commercial", "neg_z_34", 0.0330, 0.022, 0.092, 46.0, []),
    ("verify_prop_store_bank", "commercial_arch_prop", "storefront_bank_fascia.obj", "Architectural Navy & Gold Bank Fascia (銀行招牌)", "Commercial", "neg_z_34", 0.0340, 0.022, 0.100, 46.0, []),
    ("verify_prop_sign_horiz", "commercial_arch_prop", "storefront_sign_horiz.obj", "Horizontal 1F Commercial Fascia Sign (橫式店面招牌)", "Commercial", "neg_z_34", 0.0370, 0.022, 0.088, 46.0, []),
    ("verify_prop_sign_vert", "commercial_arch_prop", "vertical_sign_unit.obj", "Projecting Vertical Backlit Signboard & Frame (直立式燈箱招牌)", "Commercial", "neg_z_side", 0.0000, -0.002, 0.068, 44.0, ["vertical_sign_frame.obj"]),
    ("verify_prop_balcony_ac", "commercial_arch_prop", "balcony_bay_unit.obj", "Apartment Balcony Bay & Split-AC Condenser (陽台+冷氣室外機)", "Architecture", "neg_z_ac", 0.0060, 0.002, 0.068, 44.0, ["ac_unit_taipei.obj"]),
    ("verify_prop_potted_plants", "commercial_arch_prop", "potted_plants_tw.obj", "Doorstep Potted-Plant Cluster (騎樓/門前盆栽組)", "Street Prop", "neg_z_34", 0.0055, 0.014, 0.034, 42.0, []),
    ("verify_prop_water_tank", "commercial_arch_prop", "rooftop_water_tank.obj", "Stainless Rooftop Water Tank (不鏽鋼水塔)", "Rooftop", "best4_roof", 0.0120, 0.028, 0.062, 42.0, []),
    ("verify_prop_rooftop_hvac", "commercial_arch_prop", "rooftop_hvac_unit.obj", "Commercial Rooftop Chiller & Cooling Fans (屋頂冰水冷氣主機)", "Rooftop", "best4_roof", 0.0085, 0.044, 0.092, 46.0, []),

    # --- H. Trees & Urban Greenery (4 views, 4 OBJ files) ---
    ("verify_prop_tree_banyan", "greenery_prop", "tree_banyan_assembly.obj", "Composite Taipei Banyan Boulevard Tree (榕樹行道樹)", "Greenery", "best4", 0.0320, 0.024, 0.145, 48.0, []),
    ("verify_prop_tree_camphor", "greenery_prop", "tree_camphor_tall.obj", "Tall Boulevard Camphor Tree (樟樹)", "Greenery", "best4", 0.0380, 0.026, 0.160, 48.0, []),
    ("verify_prop_tree_palm", "greenery_prop", "tree_palm_taipei.obj", "Taipei Royal Palm Boulevard Tree (大王椰子)", "Greenery", "best4", 0.0380, 0.026, 0.160, 48.0, []),
    ("verify_prop_planter_hedge", "greenery_prop", "planter_hedge_unit.obj", "Granite Median / Sidewalk Shrub Planter (花台綠籬)", "Greenery", "side_best2", 0.0070, 0.018, 0.082, 46.0, []),

    # --- I. Chained-Brand Storefronts & Service Stations (11 views, 11 OBJ files, Zero-Trademark) ---
    ("verify_brand_cvs_bluegreen", "brand_prop", "storefront_cvs_bluegreen.obj", "Blue/White/Green Convenience Store Fascia (藍白綠超商招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.095, 46.0, []),
    ("verify_brand_cvs_redwhite", "brand_prop", "storefront_cvs_redwhite.obj", "Crimson/White Convenience Store Fascia (紅白超商招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.095, 46.0, []),
    ("verify_brand_supermarket", "brand_prop", "storefront_supermarket.obj", "Royal-Blue Supermarket Fascia (藍底超市招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.110, 48.0, []),
    ("verify_brand_drugstore_coral", "brand_prop", "storefront_drugstore_coral.obj", "Coral/White Drugstore Fascia (珊瑚紅藥妝招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.095, 46.0, []),
    ("verify_brand_cafe_green", "brand_prop", "storefront_cafe_green.obj", "Forest-Green Coffee Chain Fascia (森林綠咖啡招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.095, 46.0, []),
    ("verify_brand_cafe_amber", "brand_prop", "storefront_cafe_amber.obj", "Amber/Espresso Coffee Chain Fascia (琥珀咖啡招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.092, 46.0, []),
    ("verify_brand_tea_shop", "brand_prop", "storefront_tea_shop.obj", "Yellow/Navy Hand-Shaken Tea Fascia (黃藍手搖飲招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.090, 46.0, []),
    ("verify_brand_fastfood", "brand_prop", "storefront_fastfood.obj", "Crimson/Gold Fast-Food Fascia (紅金速食招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.100, 46.0, []),
    ("verify_brand_eatery_chain", "brand_prop", "storefront_eatery_chain.obj", "Terracotta/Cream Chain Eatery Fascia (陶紅連鎖餐飲招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.092, 46.0, []),
    ("verify_brand_telecom_3c", "brand_prop", "storefront_telecom_3c.obj", "Blue/Orange Telecom & 3C Chain Fascia (藍橘電信3C招牌)", "OSM Brand", "neg_z_34", 0.0365, 0.022, 0.095, 46.0, []),
    ("verify_brand_fuel_canopy", "brand_prop", "fuel_canopy_tw.obj", "Taipei Service-Station Canopy & Twin Pump Islands (加油站雨棚與油島)", "OSM Brand", "best4", 0.0220, 0.024, 0.145, 50.0, []),
]


def _local_dir_to_world(ry_deg: float, lx: float, lz: float) -> tuple[float, float]:
    rad = math.radians(ry_deg)
    s, c = math.sin(rad), math.cos(rad)
    return _norm2(lx * c + lz * s, -lx * s + lz * c)


def _candidate_view_dirs(ry_deg: float, mode: str) -> list[tuple[tuple[float, float], tuple[float, float]]]:
    """Return list of (cam_from_dir, right_dir) unit vectors in world XZ."""
    pairs: list[tuple[float, float]] = []
    if mode == "neg_z":
        pairs = [(0.10, -0.995)]
    elif mode == "neg_x":
        pairs = [(-0.995, -0.10)]
    elif mode in ("sign_face_cant", "sign_face_lamp"):
        pairs = [(-1.0, 0.0), (1.0, 0.0)]
    elif mode == "neg_z_34":
        pairs = [(0.54, -0.84), (-0.54, -0.84)]
    elif mode == "neg_z_ac":
        pairs = [(-0.56, -0.83)]
    elif mode == "neg_z_ped":
        pairs = [(-0.48, -0.88)]
    elif mode == "neg_z_side":
        pairs = [(0.74, -0.67), (-0.74, -0.67)]
    elif mode == "neg_x_34":
        pairs = [(-0.78, -0.62), (-0.78, 0.62)]
    elif mode == "pos_x_34":
        pairs = [(0.74, 0.67), (0.74, -0.67)]
    elif mode == "lamp_sign":
        pairs = [(0.76, -0.65), (-0.76, -0.65)]
    elif mode == "side_best2":
        pairs = [(0.42, 0.91), (-0.42, -0.91)]
    elif mode in ("best4", "best4_roof"):
        pairs = [(0.707, -0.707), (-0.707, -0.707), (0.707, 0.707), (-0.707, 0.707)]
    else:
        raise ValueError(f"Unknown angle_mode: {mode}")
    out = []
    for lx, lz in pairs:
        fx, fz = _local_dir_to_world(ry_deg, lx, lz)
        rx, rz = -fz, fx
        out.append(((fx, fz), (rx, rz)))
    return out


def _find_prop_view(world: SpatialWorld, spec: tuple, pick_rank: int) -> dict:
    vid, cat, prop_name, title, ref, angle_mode, tgt_y_off, eye_y_off, dist, fov, extra_targets = spec
    items = world.by_prop.get(prop_name, [])
    if not items:
        raise RuntimeError(f"Zero instances found for {prop_name}!")

    is_roof = angle_mode == "best4_roof"
    is_wall_mounted = prop_name in ("vertical_sign_unit.obj", "balcony_bay_unit.obj", "storefront_sign_horiz.obj",
                                    "storefront_convenience.obj", "storefront_pharmacy.obj", "storefront_bank_fascia.obj",
                                    "shop_awning_unit.obj", "shopfront_arcade_unit.obj", "civic_fire_bay.obj",
                                    "civic_elder_care_canopy.obj", "civic_school_gate.obj", "civic_hospital_sign.obj",
                                    "civic_police_totem.obj", "civic_church_facade.obj", "doorplate_taipei_green.obj")
    ignore_names = {prop_name} | set(extra_targets)
    if prop_name == "overhead_gantry_sign.obj":
        ignore_names.update({"traffic_signal_assembly.obj", "street_sign_face.obj"})
    if prop_name == "shopfront_arcade_unit.obj":
        ignore_names.update({"storefront_sign_horiz.obj", "storefront_convenience.obj", "storefront_pharmacy.obj",
                             "storefront_bank_fascia.obj", "shop_awning_unit.obj", "vertical_sign_unit.obj", "vertical_sign_frame.obj"})
    if is_wall_mounted:
        ignore_names.update({"shopfront_arcade_unit.obj", "potted_plants_tw.obj", "vertical_sign_frame.obj",
                             "vertical_sign_unit.obj", "balcony_bay_unit.obj", "ac_unit_taipei.obj"})

    max_scan = 260
    stride = max(1, len(items) // max_scan)
    cands: list[tuple[float, dict]] = []

    for idx in range(0, len(items), stride):
        x, y, z, ry = items[idx]
        dist_center = math.hypot(x, z)
        if dist_center > 78.0:
            continue

        # Co-located requirements
        if vid == "verify_sign_warn_ped":
            ignore_names.add("civic_school_gate.obj")
        elif vid == "verify_sign_chevron_delin":
            if world.nearby_prop_count("delineator_post_tw.obj", x, z, 0.10) < 2:
                continue
        elif vid == "verify_prop_street_lamp":
            if world.nearby_prop_nearest("street_lamp_sign_face.obj", x, z, 0.002) is None:
                continue
        elif vid == "verify_prop_traffic_signal":
            if world.nearby_prop_nearest("street_sign_face.obj", x, z, 0.002) is None:
                continue
        elif vid == "verify_prop_balcony_ac":
            if world.nearby_prop_nearest("ac_unit_taipei.obj", x, z, 0.025) is None:
                continue
        elif vid == "verify_prop_park_lamp":
            if y > 0.14 or dist_center > 28.0:
                continue
        elif vid == "verify_prop_church_facade":
            if world.nearby_prop_count("underground_parking_entry.obj", x, z, 0.16) > 0:
                continue
        elif vid == "verify_prop_doorplate_tw":
            # Require a real building wall directly behind (+local Z) AND open sunlit wall (no dark arcade ceiling)
            if world.nearby_prop_nearest("shopfront_arcade_unit.obj", x, z, 0.08) is not None:
                continue
            rad_d = math.radians(ry)
            bx_d = x + 0.048 * math.sin(rad_d)
            bz_d = z + 0.048 * math.cos(rad_d)
            if not world.near_building(bx_d, bz_d, y + tgt_y_off, pad=0.015):
                continue

        tgt = (x, y + tgt_y_off, z)
        if angle_mode in ("sign_face_cant", "sign_face_lamp"):
            lz_off = -0.0320 if angle_mode == "sign_face_cant" else -0.0064
            rad_y = math.radians(ry)
            ox = lz_off * math.sin(rad_y)
            oz = lz_off * math.cos(rad_y)
            tgt = (x + ox, y + tgt_y_off, z + oz)
            ignore_names.update({"traffic_signal_assembly.obj", "street_lamp_assembly.obj", "street_lamp_sign_frame.obj", "street_sign_blade.obj"})
        best_dir = None
        for (fx, fz), (rx, rz) in _candidate_view_dirs(ry, angle_mode):
            eye = (tgt[0] + fx * dist, y + eye_y_off, tgt[2] + fz * dist)
            if world.near_building(eye[0], eye[2], eye[1], pad=0.014 if is_roof else 0.006):
                continue
            if not world.los_clear_buildings(eye, tgt, pad=0.004 if not is_wall_mounted else 0.002,
                                             skip_last_m=4.0 if (is_wall_mounted or is_roof) else 0.0):
                continue
            if vid == "verify_prop_church_facade":
                edge_l = (tgt[0] - rx * 0.028, tgt[1], tgt[2] - rz * 0.028)
                edge_r = (tgt[0] + rx * 0.028, tgt[1], tgt[2] + rz * 0.028)
                if (not world.los_clear_buildings(eye, tgt, pad=0.002, skip_last_m=1.2)
                        or not world.los_clear_buildings(eye, edge_l, pad=0.002, skip_last_m=1.2)
                        or not world.los_clear_buildings(eye, edge_r, pad=0.002, skip_last_m=1.2)):
                    continue
            clutter = world.count_clutter_in_ray(eye, tgt, ignore_pt=(x, z), ignore_names=ignore_names,
                                                 r_mult=0.75 if is_wall_mounted else 0.90)
            if best_dir is None or clutter < best_dir[0]:
                best_dir = (clutter, eye, (fx, fz), (rx, rz))
        if best_dir is None:
            continue

        clutter, eye, (fx, fz), (rx, rz) = best_dir
        via_pen = 6.0 if (not is_roof and world.near_viaduct(x, z, dist_m=14.0)) else 0.0
        back_pen = 0.0
        if not is_wall_mounted and not is_roof:
            back_pt = (x - fx * 0.10, y + tgt_y_off, z - fz * 0.10)
            back_pen = 0.8 if world.near_building(back_pt[0], back_pt[2], back_pt[1], pad=0.0) else 0.0
        score = clutter + via_pen + back_pen + 0.008 * dist_center
        sun = _norm3((0.72 * fx + 0.36 * rx, 0.59, 0.72 * fz + 0.36 * rz))
        lat, lon = world_xz_to_wgs84(x, z)
        if angle_mode in ("sign_face_cant", "sign_face_lamp"):
            item_out_extra = {"width": 640, "height": 360, "spp": 48}
        else:
            item_out_extra = {}
        cands.append((score, {
            "id": vid,
            "title": title,
            "category": cat,
            "article": ref,
            "targets": [prop_name, *extra_targets],
            **item_out_extra,
            "world_xz": [round(x, 4), round(z, 4)],
            "wgs84": [round(lat, 6), round(lon, 6)],
            "sun": [round(sun[0], 4), round(sun[1], 4), round(sun[2], 4)],
            "camera": {
                "mode": "look_at",
                "eye": [round(eye[0], 4), round(eye[1], 4), round(eye[2], 4)],
                "target": [round(tgt[0], 4), round(tgt[1], 4), round(tgt[2], 4)],
                "fov": fov,
            },
            "_score": round(score, 3),
        }))

    if not cands:
        raise RuntimeError(f"No unobstructed candidates found for {vid} ({prop_name})!")
    cands.sort(key=lambda t: t[0])
    chosen_idx = min(pick_rank, len(cands) - 1)
    chosen = dict(cands[chosen_idx][1])
    score = chosen.pop("_score")
    chosen["candidate_rank"] = chosen_idx
    chosen["candidate_count"] = len(cands)
    print(f"  [{cat:10s}] {vid:28s} rank={chosen_idx}/{len(cands):3d} score={score:5.2f} xz=({chosen['world_xz'][0]:+.2f},{chosen['world_xz'][1]:+.2f})")
    return chosen


# ---------------------------------------------------------------------------
# Road marking finders (mirrors src/io/ground_gen.cpp predicates EXACTLY)
# ---------------------------------------------------------------------------

def _seg_turn_max_deg(pts: list[tuple[float, float]], i: int) -> float:
    n = len(pts)
    worst = 0.0
    if i > 0:
        ax, az = pts[i][0] - pts[i - 1][0], pts[i][1] - pts[i - 1][1]
        bx, bz = pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]
        la, lb = math.hypot(ax, az), math.hypot(bx, bz)
        if la > 1e-4 and lb > 1e-4:
            dot = max(-1.0, min(1.0, (ax * bx + az * bz) / (la * lb)))
            worst = max(worst, math.degrees(math.acos(dot)))
    if i + 2 < n:
        ax, az = pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]
        bx, bz = pts[i + 2][0] - pts[i + 1][0], pts[i + 2][1] - pts[i + 1][1]
        la, lb = math.hypot(ax, az), math.hypot(bx, bz)
        if la > 1e-4 and lb > 1e-4:
            dot = max(-1.0, min(1.0, (ax * bx + az * bz) / (la * lb)))
            worst = max(worst, math.degrees(math.acos(dot)))
    return worst


def _make_mark_view(
    world: SpatialWorld,
    vid: str,
    title: str,
    article: str,
    targets: list[str],
    tx: float,
    tz: float,
    ux: float,
    uz: float,
    eye_back_m: float,
    eye_up_m: float,
    lat_m: float,
    fov: float,
) -> tuple[float, dict] | None:
    ty = world.rtg.sample_y(tx, tz) + 0.002
    rx, rz = -uz, ux
    ex = tx + ux * (eye_back_m * 0.01) + rx * (lat_m * 0.01)
    ez = tz + uz * (eye_back_m * 0.01) + rz * (lat_m * 0.01)
    ey = world.rtg.sample_y(ex, ez) + (eye_up_m * 0.01)
    tgt = (tx, ty, tz)
    eye = (ex, ey, ez)
    if world.near_building(ex, ez, ey, pad=0.024):
        return None
    if not world.los_clear_buildings(eye, tgt, pad=0.010):
        return None
    sun = _norm3((0.42 * ux + 0.30 * rx, 0.85, 0.42 * uz + 0.30 * rz))
    clutter = world.count_clutter_in_ray(eye, tgt, ignore_names=set(), r_mult=0.95)
    via_pen = 22.0 if (world.near_viaduct(tx, tz, dist_m=18.0) or world.near_viaduct(ex, ez, dist_m=14.0)) else 0.0
    dist_center = math.hypot(tx, tz)
    score = clutter + via_pen + 0.008 * dist_center
    lat, lon = world_xz_to_wgs84(tx, tz)
    return (score, {
        "id": vid,
        "title": title,
        "category": "road_marking",
        "article": article,
        "targets": targets,
        "width": 640,
        "height": 360,
        "spp": 48,
        "bounces": 3,
        "ground_res": 4096,
        "world_xz": [round(tx, 4), round(tz, 4)],
        "wgs84": [round(lat, 6), round(lon, 6)],
        "sun": [round(sun[0], 4), round(sun[1], 4), round(sun[2], 4)],
        "camera": {
            "mode": "look_at",
            "eye": [round(ex, 4), round(ey, 4), round(ez, 4)],
            "target": [round(tx, 4), round(ty, 4), round(tz, 4)],
            "fov": fov,
        },
        "_score": round(score, 3),
    })


def _pick(vid: str, cands: list[tuple[float, dict]], pick_rank: int) -> dict:
    if not cands:
        raise RuntimeError(f"No unobstructed candidates found for {vid}!")
    cands.sort(key=lambda t: t[0])
    chosen_idx = min(pick_rank, len(cands) - 1)
    chosen = dict(cands[chosen_idx][1])
    score = chosen.pop("_score")
    chosen["candidate_rank"] = chosen_idx
    chosen["candidate_count"] = len(cands)
    print(f"  [road_mark ] {vid:28s} rank={chosen_idx}/{len(cands):3d} score={score:5.2f} xz=({chosen['world_xz'][0]:+.2f},{chosen['world_xz'][1]:+.2f})")
    return chosen


def find_all_marking_views(world: SpatialWorld, juncs: list[dict], overrides: dict[str, int]) -> list[dict]:
    rtg = world.rtg
    junc_cell = 0.60
    junc_grid: dict[tuple[int, int], list[tuple[float, float, float]]] = collections.defaultdict(list)
    for jc in juncs:
        cr = (jc["apron_m"] + 14.5) * 0.01
        junc_grid[_cell(jc["wx"], jc["wz"], junc_cell)].append((jc["wx"], jc["wz"], cr))

    def near_corner_seg(ax: float, az: float, bx: float, bz: float) -> bool:
        cx0, cz0 = _cell(min(ax, bx) - 0.5, min(az, bz) - 0.5, junc_cell)
        cx1, cz1 = _cell(max(ax, bx) + 0.5, max(az, bz) + 0.5, junc_cell)
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for jx, jz, cr in junc_grid.get((cx, cz), ()):
                    cr2 = cr * cr
                    if (ax - jx) ** 2 + (az - jz) ** 2 <= cr2 or (bx - jx) ** 2 + (bz - jz) ** 2 <= cr2:
                        return True
        return False

    c_major, c_approach, c_oneway, c_yield, c_minor = [], [], [], [], []
    for jc in juncs:
        cx, cz = jc["wx"], jc["wz"]
        if math.hypot(cx, cz) > 65.0:
            continue
        max_c, ap = jc["max_c"], jc["apron_m"]
        for ang, wm, cls, ow, owd in jc["arms"]:
            ux, uz = math.cos(ang), math.sin(ang)
            hw_m = max(5.0, wm * 0.5)
            if max_c >= 4 and not ow and hw_m >= 9.0 and len(c_major) < 120:
                tx, tz = cx + ux * (ap + 5.8) * 0.01, cz + uz * (ap + 5.8) * 0.01
                mv = _make_mark_view(world, "verify_mark_major_intersection",
                    "Major Divided Arterial Crossing (Crosswalk, Refuge Island, V-Nose, Hook-Turn, Scooter Box)",
                    "Art. 170/171/174-2/185/191",
                    ["crosswalk_setback", "refuge_island", "channelizing_chevron_v_nose", "hook_turn_box", "scooter_waiting_box", "stop_line", "tactile_curb_strip", "drain_grate_tex"],
                    tx, tz, ux, uz, eye_back_m=18.5, eye_up_m=15.5, lat_m=1.2, fov=52.0)
                if mv: c_major.append(mv)
            if max_c >= 4 and not ow and wm >= 14.0 and len(c_approach) < 120:
                tx, tz = cx + ux * (ap + 22.0) * 0.01, cz + uz * (ap + 22.0) * 0.01
                mv = _make_mark_view(world, "verify_mark_approach_lanes",
                    "Wide Arterial Approach Markings (Arrows, 禁行機車, 慢, Speed-Reduction Bars)",
                    "Art. 159/163/167/178/188",
                    ["no_lane_change_line", "lane_arrow_left", "lane_arrow_straight_right", "no_moto_stencil", "slow_stencil", "speed_reduction_bars", "double_yellow_centerline", "white_edge_line"],
                    tx, tz, ux, uz, eye_back_m=19.0, eye_up_m=15.0, lat_m=-2.2, fov=50.0)
                if mv: c_approach.append(mv)
            if max_c >= 3 and ow and owd < 0 and wm >= 12.0 and len(c_oneway) < 120:
                tx, tz = cx + ux * (ap + 18.0) * 0.01, cz + uz * (ap + 18.0) * 0.01
                mv = _make_mark_view(world, "verify_mark_oneway_lanes",
                    "Three-Lane One-Way Approach (All 3 Lane Arrows & Centered 禁行機車)",
                    "Art. 163/167/178/188",
                    ["lane_arrow_left", "lane_arrow_straight", "lane_arrow_straight_right", "no_moto_stencil_3lane", "slow_stencil", "inner_white_edge_line"],
                    tx, tz, ux, uz, eye_back_m=17.5, eye_up_m=14.0, lat_m=0.0, fov=50.0)
                if mv: c_oneway.append(mv)
            if max_c >= 3 and cls < max_c and cls >= 2 and not (ow and owd > 0) and len(c_yield) < 120:
                tx, tz = cx + ux * (ap + 11.4) * 0.01, cz + uz * (ap + 11.4) * 0.01
                mv = _make_mark_view(world, "verify_mark_yield_triangles",
                    "Inverted White Yield Triangles (讓路線) & Red Corner Curb",
                    "Art. 168/172",
                    ["yield_triangles_inverted", "stop_line", "scooter_waiting_box", "red_corner_curb"],
                    tx, tz, ux, uz, eye_back_m=10.5, eye_up_m=8.5, lat_m=-1.2, fov=48.0)
                if mv: c_yield.append(mv)
            if max_c == 2 and not (ow and owd > 0) and len(c_minor) < 120:
                tx, tz = cx + ux * (ap + 3.0) * 0.01, cz + uz * (ap + 3.0) * 0.01
                mv = _make_mark_view(world, "verify_mark_minor_junction",
                    "Unsignalized Minor Junction (黃色網狀線, 慢, 視覺化減速標線)",
                    "Art. 159-1/163/173",
                    ["yellow_crisscross_box", "slow_stencil", "optical_speed_reduction_bars"],
                    tx, tz, ux, uz, eye_back_m=15.0, eye_up_m=12.5, lat_m=0.8, fov=52.0)
                if mv: c_minor.append(mv)

    # Spatial grid of all surface road segments so mid-block markings aren't masked by overlapping carriageways/bikeways
    rd_cs = 0.35
    rd_grid: dict[tuple[int, int], list[tuple[int, float, float, float, float, float]]] = collections.defaultdict(list)
    for r_i, (po, pc, rcls, rfl, rwm) in enumerate(rtg.roads):
        if (rfl & 1) != 0 or pc < 2 or rcls == 7:
            continue
        rhw = (max(1.75, min(2.4, rwm * 0.5)) if (rfl & 8) == 0 else max(1.25, min(2.0, rwm * 0.5))) if rcls == 8 else max(2.2 if rcls <= 1 else 2.5, rwm * 0.5)
        rpts = rtg.pts[po : po + pc]
        for j in range(pc - 1):
            ax_r, az_r = rpts[j]
            bx_r, bz_r = rpts[j + 1]
            cx0, cz0 = _cell(min(ax_r, bx_r) - 0.16, min(az_r, bz_r) - 0.16, rd_cs)
            cx1, cz1 = _cell(max(ax_r, bx_r) + 0.16, max(az_r, bz_r) + 0.16, rd_cs)
            rec_r = (r_i, ax_r, az_r, bx_r, bz_r, rhw)
            for cz_r in range(cz0, cz1 + 1):
                for cx_r in range(cx0, cx1 + 1):
                    rd_grid[(cx_r, cz_r)].append(rec_r)

    def has_other_road_near(my_ri: int, px: float, pz: float, lim_m: float) -> bool:
        lim_w = lim_m * 0.01
        cx0, cz0 = _cell(px - lim_w, pz - lim_w, rd_cs)
        cx1, cz1 = _cell(px + lim_w, pz + lim_w, rd_cs)
        for cz_r in range(cz0, cz1 + 1):
            for cx_r in range(cx0, cx1 + 1):
                for r_i, ax_r, az_r, bx_r, bz_r, rhw in rd_grid.get((cx_r, cz_r), ()):
                    if r_i == my_ri:
                        continue
                    d_m = math.sqrt(_dist_seg_sq(px, pz, ax_r, az_r, bx_r, bz_r)) * 100.0
                    if d_m < lim_m + rhw:
                        return True
        return False

    c_bus, c_park, c_ycurb, c_green, c_bike_u, c_bike_r = [], [], [], [], [], []
    for rd_idx, (pt_off, pt_cnt, cls, flags, width_m) in enumerate(rtg.roads):
        if (flags & 1) != 0 or pt_cnt < 2:
            continue
        my_id = (rd_idx % 65534) + 1
        oneway = (flags & 2) != 0
        is_urban_red = (flags & 8) != 0
        if cls == 8:
            half_w_m = max(1.75, min(2.4, width_m * 0.5)) if not is_urban_red else max(1.25, min(2.0, width_m * 0.5))
        else:
            half_w_m = max(2.2 if cls <= 1 else 2.5, width_m * 0.5)
        pts = rtg.pts[pt_off : pt_off + pt_cnt]
        for i in range(pt_cnt - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
            if math.hypot(mx, mz) > 68.0:
                continue
            dx, dz = bx - ax, bz - az
            dlen = math.hypot(dx, dz)
            len_m = dlen * 100.0
            if len_m < 18.0:
                continue
            if pt_cnt >= 3 and _seg_turn_max_deg(pts, i) > 3.2:
                continue
            ux, uz = dx / dlen, dz / dlen
            if (cls == 3 or cls == 4) and not oneway and half_w_m >= 6.5 and 26.0 <= len_m <= 180.0 and (my_id % 7) == 2 and len(c_bus) < 80:
                if has_other_road_near(rd_idx, mx, mz, half_w_m + 3.0):
                    continue
                mv = _make_mark_view(world, "verify_mark_bus_stop_bay",
                    "Curbside Bus Stop Bay (公車停靠區, 15×3 m) & Storm-Drain / Manhole",
                    "Art. 177",
                    ["bus_stop_bay_15x3m", "double_yellow_centerline", "white_edge_line", "drain_grate_tex", "manhole_cover_tex"],
                    mx, mz, ux, uz, eye_back_m=15.0, eye_up_m=11.5, lat_m=half_w_m * 0.45, fov=52.0)
                if mv: c_bus.append(mv)
            if cls == 2 and half_w_m >= 5.2 and len_m >= 20.0 and (my_id % 4) == 2 and not near_corner_seg(ax, az, bx, bz) and len(c_park) < 80:
                if has_other_road_near(rd_idx, mx, mz, half_w_m + 2.5):
                    continue
                mv = _make_mark_view(world, "verify_mark_parking_bays",
                    "Parallel Car & Scooter Parking Bays (汽車/機車停車格) & Dashed Yellow Centerline",
                    "Art. 165/190",
                    ["car_parking_bays_2.1x5.5m", "scooter_parking_bays_1x2m", "dashed_yellow_centerline"],
                    mx, mz, ux, uz, eye_back_m=14.0, eye_up_m=12.0, lat_m=0.0, fov=54.0)
                if mv: c_park.append(mv)
            if cls == 2 and not oneway and half_w_m >= 4.0 and len_m >= 22.0 and (my_id % 4) == 1 and not near_corner_seg(ax, az, bx, bz) and len(c_ycurb) < 80:
                mv = _make_mark_view(world, "verify_mark_yellow_curb",
                    "Mid-Block Yellow Loading Curb (黃線), Dashed Yellow Centerline & Drainage",
                    "Art. 165/169",
                    ["yellow_loading_curb", "dashed_yellow_centerline", "drain_grate_tex", "manhole_cover_tex"],
                    mx, mz, ux, uz, eye_back_m=12.5, eye_up_m=9.0, lat_m=0.0, fov=50.0)
                if mv: c_ycurb.append(mv)
            if cls == 1 and half_w_m >= 3.2 and len_m >= 20.0 and math.hypot(mx, mz) <= 32.0 and world.rtg.sample_y(mx, mz) >= 0.05 and len(c_green) < 80:
                if has_other_road_near(rd_idx, mx, mz, half_w_m + 2.0):
                    continue
                mv = _make_mark_view(world, "verify_mark_green_walkway",
                    "Marked Green Pedestrian Walkway (標線型人行道) & Red Curb",
                    "Taipei Policy / Art. 168",
                    ["green_marked_walkway", "white_border_10cm", "red_curb_line"],
                    mx, mz, ux, uz, eye_back_m=11.0, eye_up_m=8.0, lat_m=0.5, fov=50.0)
                if mv: c_green.append(mv)
            if cls == 8 and is_urban_red and len_m >= 24.0 and len(c_bike_u) < 80:
                mv = _make_mark_view(world, "verify_mark_bikeway_urban",
                    "Urban Terracotta Bikeway (市區自行車道)",
                    "Taipei Bikeway",
                    ["bikeway_terracotta", "white_border_and_dashes"],
                    mx, mz, ux, uz, eye_back_m=12.0, eye_up_m=8.0, lat_m=0.5, fov=48.0)
                if mv: c_bike_u.append(mv)
            if cls == 8 and not is_urban_red and len_m >= 30.0 and len(c_bike_r) < 80:
                mv = _make_mark_view(world, "verify_mark_bikeway_riverside",
                    "4.0 m Riverside Asphalt Bikeway (河濱自行車道)",
                    "Taipei Riverside",
                    ["bikeway_riverside_4m", "yellow_center_dashes"],
                    mx, mz, ux, uz, eye_back_m=14.0, eye_up_m=9.0, lat_m=0.5, fov=48.0)
                if mv: c_bike_r.append(mv)

    return [
        _pick("verify_mark_major_intersection", c_major, overrides.get("verify_mark_major_intersection", 0)),
        _pick("verify_mark_approach_lanes", c_approach, overrides.get("verify_mark_approach_lanes", 0)),
        _pick("verify_mark_oneway_lanes", c_oneway, overrides.get("verify_mark_oneway_lanes", 0)),
        _pick("verify_mark_yield_triangles", c_yield, overrides.get("verify_mark_yield_triangles", 0)),
        _pick("verify_mark_minor_junction", c_minor, overrides.get("verify_mark_minor_junction", 0)),
        _pick("verify_mark_bus_stop_bay", c_bus, overrides.get("verify_mark_bus_stop_bay", 0)),
        _pick("verify_mark_parking_bays", c_park, overrides.get("verify_mark_parking_bays", 0)),
        _pick("verify_mark_yellow_curb", c_ycurb, overrides.get("verify_mark_yellow_curb", 0)),
        _pick("verify_mark_green_walkway", c_green, overrides.get("verify_mark_green_walkway", 0)),
        _pick("verify_mark_bikeway_urban", c_bike_u, overrides.get("verify_mark_bikeway_urban", 0)),
        _pick("verify_mark_bikeway_riverside", c_bike_r, overrides.get("verify_mark_bikeway_riverside", 0)),
    ]


def _render_gallery_markdown(views: list[dict]) -> str:
    from tools.goto_view import GalleryView, camera_dict_to_orbit, format_gallery_view_footer

    by_cat: dict[str, list[dict]] = collections.defaultdict(list)
    for v in views:
        by_cat[v["category"]].append(v)

    lines = [
        f"### Complete Taipei City Baseline & Verification Catalog ({len(views)} In-City Views)",
        "",
        "*Deterministically located across the live 12-district Taipei City model by [`tools/taipei/find_verify_views.py`](../tools/taipei/find_verify_views.py) and replayed via [`assets/scenes/taipei_verify_views.json`](../assets/scenes/taipei_verify_views.json) (balanced visual-verification profile: props `480×270`, 32 SPP, 3 bounces, `--ground-res 2048`; road markings & road-name signs `640×360`, 48 SPP, 3 bounces). Covers **100% of placed prop types (85 `.obj` files across 81 views, incl. dedicated close-ups of both bilingual road-name sign faces, 11 zero-trademark chain-brand archetypes, underground parking, church facade & Taipei green doorplate)** plus **11 MOTC road-marking & ground-detail views** (accounting for all 100 `.obj` files in `assets/props/`: 85 placed + 10 composite sub-parts + 5 RTG1 texture-first ground details).*",
        "",
    ]
    for cat_key, cat_title in CATEGORY_ORDER:
        items = by_cat.get(cat_key, [])
        if not items:
            continue
        lines.append(f"#### {cat_title} ({len(items)} views)")
        lines.append("")
        lines.append("| View | View |")
        lines.append("| :---: | :---: |")
        for i in range(0, len(items), 2):
            row_cells = []
            for v in items[i : i + 2]:
                lat, lon = v["wgs84"]
                wx, wz = v["world_xz"]
                tgt, yaw, pitch, dist, fov = camera_dict_to_orbit(v["camera"])
                sun_t = tuple(float(c) for c in v["sun"]) if "sun" in v else None
                gv = GalleryView(
                    view_id=v["id"],
                    title=v["title"],
                    source="taipei_verify",
                    preset="taipei_city",
                    scene_arg="assets/taipei/taipei_city.rtp",
                    camera_raw=v["camera"],
                    target=tgt,
                    yaw=yaw,
                    pitch=pitch,
                    distance=dist,
                    fov=fov,
                    sun=sun_t,
                    sky=0.85,
                    sun_direct=3.4,
                    haze=0.0006,
                    exposure=1.0,
                    wgs84=(lat, lon),
                    world_xz=(wx, wz),
                )
                t_str = ", ".join(f"`{t}`" for t in v["targets"][:3])
                if len(v["targets"]) > 3:
                    t_str += f" (+{len(v['targets']) - 3})"
                cell = (
                    f"![{v['title']}](../render/current-images/{v['id']}.png)<br>"
                    f"**{v['title']}**<br>"
                    f"{t_str} · {v['article']}<br>"
                    f"{format_gallery_view_footer(gv)}"
                )
                row_cells.append(cell)
            if len(row_cells) == 1:
                row_cells.append("")
            lines.append(f"| {row_cells[0]} | {row_cells[1]} |")
        lines.append("")
    lines.append("*Composite sub-parts (assembled inside placed composites): `pole_base_plinth.obj`, `signal_lens.obj`, `street_lamp_arm.obj`, `street_lamp_pole.obj`, `street_sign_blade.obj`, `traffic_mast_cantilever.obj`, `traffic_signal_housing_3.obj`, `tree_canopy_unit.obj`, `tree_trunk_unit.obj`, `viaduct_pier_unit.obj`. Texture-first `RTG1` ground details (0 3D instances, baked in `ground_gen.cpp`): `drain_grate_unit.obj`, `lane_arrow_unit.obj`, `manhole_cover_unit.obj`, `tactile_tile_unit.obj`, `zebra_stripe_unit.obj`.*")
    return "\n".join(lines) + "\n"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Find unobstructed in-city verification views for all Taipei signs, road markings & props.")
    ap.add_argument("--out", default="assets/scenes/taipei_verify_views.json")
    ap.add_argument("--override", action="append", default=[], help="Override candidate rank: view_id=rank")
    ap.add_argument("--gallery-md", default="", help="Optional path to write generated Markdown gallery tables")
    args = ap.parse_args(argv)

    overrides = dict(DEFAULT_OVERRIDES)
    for ov in args.override:
        if "=" not in ov:
            raise ValueError(f"Invalid --override '{ov}' (expected view_id=rank)")
        k, v = ov.split("=", 1)
        overrides[k.strip()] = int(v.strip())

    t0 = time.monotonic()
    rtg = RtgData(ROOT / "assets" / "taipei" / "taipei_ground.rtg")
    world = SpatialWorld(rtg)
    nb = world.load_buildings(ROOT / "build" / "taipei" / "districts")
    nv = world.load_elevated(ROOT / "build" / "taipei" / "elevated_structures.scene")
    ni = world.load_instances(ROOT / "build" / "taipei" / "street_instances.scene")
    juncs = build_rtg_junctions(rtg)
    print(f"[find_verify_views] Loaded rtg={len(rtg.roads)} roads / {len(juncs)} juncs, bld={nb}, via_segs={nv}, inst={ni} in {time.monotonic()-t0:.2f}s")

    views_by_cat: dict[str, list[dict]] = collections.defaultdict(list)
    print(f"[find_verify_views] Selecting {len(PROP_SPECS)} prop close-ups (85 placed OBJ types):")
    for spec in PROP_SPECS:
        v = _find_prop_view(world, spec, overrides.get(spec[0], 0))
        views_by_cat[v["category"]].append(v)

    print("[find_verify_views] Selecting 11 road marking & ground detail oblique views:")
    views_by_cat["road_marking"].extend(find_all_marking_views(world, juncs, overrides))

    views: list[dict] = []
    for cat_key, _ in CATEGORY_ORDER:
        views.extend(views_by_cat.get(cat_key, []))

    out_path = ROOT / args.out
    out_path.parent.mkdir(parents=True, exist_ok=True)
    payload = {
        "version": 1,
        "description": "Deterministic in-city baseline/verification catalog for every MOTC traffic sign, road marking, and placed prop in Taipei City (92 views).",
        "defaults": {
            "scene_file": "build/taipei/taipei_city.rtp",
            "fallback_scene_file": "assets/taipei/taipei_city.rtb",
            "width": 480,
            "height": 270,
            "bounces": 3,
            "ground_res": 2048,
            "backend": "auto",
            "sky": 0.85,
            "sun_direct": 3.4,
            "haze": 0.0006,
            "exposure": 1.0,
        },
        "profiles": {
            "preview": {
                "spp": 16,
                "bounces": 2,
                "out_dir": "build/taipei/verify_previews",
            },
            "official": {
                "spp": 32,
                "bounces": 3,
                "out_dir": "render/current-images",
            },
        },
        "lighting_presets": {},
        "views": views,
    }
    out_path.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    if args.gallery_md:
        mp = pathlib.Path(args.gallery_md)
        if not mp.is_absolute():
            mp = ROOT / mp
        mp.parent.mkdir(parents=True, exist_ok=True)
        mp.write_text(_render_gallery_markdown(views), encoding="utf-8")
        print(f"[find_verify_views] Wrote gallery markdown -> {mp}")
    print(f"[find_verify_views] Wrote {out_path.relative_to(ROOT)} ({len(views)} views) in {time.monotonic()-t0:.2f}s")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
