#!/usr/bin/env python3
"""Generate a smooth downtown Taipei street-level First-Person View (FPV) tour
camera script (`assets/scenes/taipei_fpv_tour.json`).

Route (~1.42 km continuous street-level loop through Taipei's densest landmark
& street-sign corridor):
  1. Ren'ai Rd Sec. 4 (仁愛路四段, Eastbound x≈43.5 -> 47.05) — toward Taipei City Hall
  2. Shifu Rd (市府路, Southbound z≈11.20 -> 16.20) — past City Hall & Taipei 101 base
  3. Xinyi Rd Sec. 5 (信義路五段, Eastbound x≈47.03 -> 48.92) — along Taipei 101 south facade
  4. Songzhi Rd (松智路, Northbound z≈16.24 -> 12.20) — into the Xinyi skyscraper canyon

Zero external dependencies (Python stdlib only). Reuses exact OSM road centerlines
from `assets/taipei/road_labels.json`, triangulated terrain heights from
`build/taipei/terrain.obj`, building footprints from `build/taipei/districts/*.scene`,
and street-level prop clearance from `build/taipei/street_instances.scene`.
"""

from __future__ import annotations

import json
import math
import pathlib
import statistics
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT))

from tools.taipei.gen_wenhu_script import (  # noqa: E402
    SpatialTerrain,
    _centripetal_catmull_rom,
    _point_in_poly_2d,
    _pt_seg_dist2_2d,
    _sample_polyline_xz,
)

ROAD_LABELS_JSON = ROOT / "assets" / "taipei" / "road_labels.json"
TERRAIN_OBJ = ROOT / "build" / "taipei" / "terrain.obj"
DISTRICTS_DIR = ROOT / "build" / "taipei" / "districts"
ELEVATED_SCENE = ROOT / "build" / "taipei" / "elevated_structures.scene"
STREET_INSTANCES = ROOT / "build" / "taipei" / "street_instances.scene"
OUT_JSON = ROOT / "assets" / "scenes" / "taipei_fpv_tour.json"

# Right-hand travel lane offsets in world units (1.0 u = 100 m):
# wider boulevard Ren'ai Rd uses +5.5 m; Shifu / Xinyi / Songzhi use +4.5 m.
LANE_OFFSET_RENAI_U = 0.055
LANE_OFFSET_DEFAULT_U = 0.045
# Corner fillet radius at 90-degree intersections (~14 m).
CORNER_FILLET_R_U = 0.14
# Street-level FPV eye height above terrain (2.2 m: clear of curbs, below 3.15 m pole signs).
FPV_EYE_H_U = 0.022
FPV_MIN_EYE_H_U = 0.019

# Clearance radii (world units) for dense Catmull-Rom obstacle audit.
BLD_CLEAR_U = 0.042
PROP_CLEAR_U = 0.028
PIER_CLEAR_U = 0.048

# Flat ground-flush or overhead props that do NOT block street-level travel.
NON_BLOCKING_PROPS = frozenset({
    "lane_arrow_unit",
    "drain_grate_unit",
    "tactile_tile_unit",
    "street_sign_face",
    "street_sign_blade",
    "street_lamp_sign_face",
    "street_lamp_sign_frame",
    "crosswalk_unit",
    "manhole_unit",
    "manhole_cover_unit",
    "curb_unit",
})


class LocalBuildings:
    """Spatial index of building footprints within the downtown tour bounding box."""

    def __init__(self, districts_dir: pathlib.Path, bbox: tuple[float, float, float, float], cell: float = 1.0) -> None:
        self.cell = cell
        self.grid: dict[tuple[int, int], list[tuple[float, float, float, float, list[tuple[float, float]]]]] = {}
        self.count = 0
        bx0, bx1, bz0, bz1 = bbox
        for name in ("daan", "xinyi"):
            sp = districts_dir / f"{name}.scene"
            if not sp.exists():
                continue
            with sp.open("r", encoding="utf-8", errors="ignore") as f:
                for line in f:
                    if not line.startswith("building "):
                        continue
                    try:
                        pts_pos = line.index(" pts ") + 5
                        pts_str = line[pts_pos:].strip()
                    except ValueError:
                        continue
                    poly: list[tuple[float, float]] = []
                    minx = minz = 1e9
                    maxx = maxz = -1e9
                    for tok in pts_str.split(";"):
                        if not tok:
                            continue
                        xs, zs = tok.split(",")
                        x, z = float(xs), float(zs)
                        poly.append((x, z))
                        if x < minx: minx = x
                        if x > maxx: maxx = x
                        if z < minz: minz = z
                        if z > maxz: maxz = z
                    if len(poly) < 3 or maxx < bx0 or minx > bx1 or maxz < bz0 or minz > bz1:
                        continue
                    rec = (minx, minz, maxx, maxz, poly)
                    cx0, cx1 = int(math.floor(minx / cell)), int(math.floor(maxx / cell))
                    cz0, cz1 = int(math.floor(minz / cell)), int(math.floor(maxz / cell))
                    for cz in range(cz0, cz1 + 1):
                        for cx in range(cx0, cx1 + 1):
                            self.grid.setdefault((cx, cz), []).append(rec)
                    self.count += 1

    def nearest_hit(self, x: float, z: float, pad: float) -> tuple[bool, float, float]:
        """Return (hit, push_dx, push_dz) pointing away from the closest obstructing building."""
        cx0, cx1 = int(math.floor((x - pad) / self.cell)), int(math.floor((x + pad) / self.cell))
        cz0, cz1 = int(math.floor((z - pad) / self.cell)), int(math.floor((z + pad) / self.cell))
        pad2 = pad * pad
        seen: set[int] = set()
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for rec in self.grid.get((cx, cz), ()):
                    rid = id(rec)
                    if rid in seen:
                        continue
                    seen.add(rid)
                    minx, minz, maxx, maxz, poly = rec
                    if not ((minx - pad) <= x <= (maxx + pad) and (minz - pad) <= z <= (maxz + pad)):
                        continue
                    inside = _point_in_poly_2d(x, z, poly)
                    best_d2 = 1e9
                    best_vx = best_vz = 0.0
                    n = len(poly)
                    for i in range(n):
                        ax, az = poly[i]
                        bx, bz = poly[(i + 1) % n]
                        d2 = _pt_seg_dist2_2d(x, z, ax, az, bx, bz)
                        if d2 < best_d2:
                            best_d2 = d2
                            ex, ez = bx - ax, bz - az
                            l2 = ex * ex + ez * ez
                            t = 0.0 if l2 < 1e-12 else max(0.0, min(1.0, ((x - ax) * ex + (z - az) * ez) / l2))
                            best_vx = ax + t * ex
                            best_vz = az + t * ez
                    if inside or best_d2 < pad2:
                        dx, dz = x - best_vx, z - best_vz
                        ln = math.hypot(dx, dz)
                        if inside:
                            dx, dz = -dx, -dz
                        if ln < 1e-6:
                            return True, 1.0, 0.0
                        return True, dx / ln, dz / ln
        return False, 0.0, 0.0


class LocalProps:
    """Spatial index of street-level prop bases (poles, trees, bollards, scooters, cars)."""

    def __init__(self, scene_path: pathlib.Path, bbox: tuple[float, float, float, float], cell: float = 0.5) -> None:
        self.cell = cell
        self.grid: dict[tuple[int, int], list[tuple[float, float, str, float]]] = {}
        self.count = 0
        bx0, bx1, bz0, bz1 = bbox
        with scene_path.open("r", encoding="utf-8", errors="ignore") as f:
            for line in f:
                if not line.startswith("instance "):
                    continue
                toks = line.split()
                mesh = pathlib.Path(toks[1]).stem
                if mesh in NON_BLOCKING_PROPS:
                    continue
                try:
                    pi = toks.index("pos")
                    x, z = float(toks[pi + 1]), float(toks[pi + 3])
                except (ValueError, IndexError):
                    continue
                if not (bx0 <= x <= bx1 and bz0 <= z <= bz1):
                    continue
                if "tree" in mesh:
                    rad = 0.032
                elif "car" in mesh or "bus" in mesh or "van" in mesh or "taxi" in mesh:
                    rad = 0.034
                elif "shelter" in mesh:
                    rad = 0.038
                elif "bollard" in mesh:
                    rad = 0.018
                elif "scooter" in mesh:
                    rad = 0.024
                else:
                    rad = PROP_CLEAR_U
                cx, cz = int(math.floor(x / cell)), int(math.floor(z / cell))
                self.grid.setdefault((cx, cz), []).append((x, z, mesh, rad))
                self.count += 1

    def nearest_hit(self, x: float, z: float) -> tuple[bool, float, float, str, float]:
        cx, cz = int(math.floor(x / self.cell)), int(math.floor(z / self.cell))
        best_pen = 0.0
        best_res = (False, 0.0, 0.0, "", 0.0)
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for px, pz, mesh, rad in self.grid.get((cx + dx, cz + dz), ()):
                    vx, vz = x - px, z - pz
                    dist = math.hypot(vx, vz)
                    pen = rad - dist
                    if pen > best_pen:
                        best_pen = pen
                        if dist < 1e-6:
                            best_res = (True, 1.0, 0.0, mesh, pen)
                        else:
                            best_res = (True, vx / dist, vz / dist, mesh, pen)
        return best_res


class LocalPiers:
    """Spatial index of elevated skybridge/viaduct pillar bases from elevated_structures.scene."""

    def __init__(self, scene_path: pathlib.Path, bbox: tuple[float, float, float, float], cell: float = 0.5) -> None:
        self.cell = cell
        self.grid: dict[tuple[int, int], list[tuple[float, float, float]]] = {}
        self.count = 0
        if not scene_path.exists():
            return
        bx0, bx1, bz0, bz1 = bbox
        with scene_path.open("r", encoding="utf-8", errors="ignore") as f:
            for line in f:
                if not line.startswith("pillar "):
                    continue
                toks = line.split()
                try:
                    pi = toks.index("pos")
                    x, z = float(toks[pi + 1]), float(toks[pi + 3])
                except (ValueError, IndexError):
                    continue
                if not (bx0 <= x <= bx1 and bz0 <= z <= bz1):
                    continue
                cx, cz = int(math.floor(x / cell)), int(math.floor(z / cell))
                self.grid.setdefault((cx, cz), []).append((x, z, PIER_CLEAR_U))
                self.count += 1

    def nearest_hit(self, x: float, z: float) -> tuple[bool, float, float, float]:
        cx, cz = int(math.floor(x / self.cell)), int(math.floor(z / self.cell))
        best_pen = 0.0
        best_res = (False, 0.0, 0.0, 0.0)
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for px, pz, rad in self.grid.get((cx + dx, cz + dz), ()):
                    vx, vz = x - px, z - pz
                    dist = math.hypot(vx, vz)
                    pen = rad - dist
                    if pen > best_pen:
                        best_pen = pen
                        if dist < 1e-6:
                            best_res = (True, 1.0, 0.0, pen)
                        else:
                            best_res = (True, vx / dist, vz / dist, pen)
        return best_res


def _load_road_segments(road_labels_path: pathlib.Path) -> dict[str, list[list[tuple[float, float]]]]:
    data = json.loads(road_labels_path.read_text(encoding="utf-8"))
    names = data["names"]
    lines = data["lines"]
    by_nid: dict[int, list[list[tuple[float, float]]]] = {}
    i = 0
    while i < len(lines):
        nid, n = lines[i], lines[i + 1]
        pts = [(lines[i + 2 + 2 * k] / 100.0, lines[i + 3 + 2 * k] / 100.0) for k in range(n)]
        i += 2 + 2 * n
        by_nid.setdefault(nid, []).append(pts)

    target_names = ("仁愛路四段", "市府路", "信義路五段", "松智路")
    out: dict[str, list[list[tuple[float, float]]]] = {}
    for target in target_names:
        segs: list[list[tuple[float, float]]] = []
        for nid, nm_list in enumerate(names):
            if any(s == target for s in nm_list):
                segs.extend(by_nid.get(nid, []))
        out[target] = segs
    return out


def _nearest_x_on_polyline(z_val: float, poly: list[tuple[float, float]]) -> float:
    return min(poly, key=lambda p: abs(p[1] - z_val))[0]


def _nearest_z_on_polyline(x_val: float, poly: list[tuple[float, float]]) -> float:
    return min(poly, key=lambda p: abs(p[0] - x_val))[1]


def _build_osm_leg_points(segs_by_name: dict[str, list[list[tuple[float, float]]]]) -> list[tuple[float, float]]:
    """Extract and chain the exact OSM corner intersections for the 4-leg downtown loop."""
    renai_segs = segs_by_name["仁愛路四段"]
    shifu_segs = segs_by_name["市府路"]
    xinyi_segs = segs_by_name["信義路五段"]
    songzhi_segs = segs_by_name["松智路"]

    # Collect exact intersection vertices from the OSM road graph.
    def find_shared(a_segs, b_segs, tol: float = 0.08) -> tuple[float, float]:
        best = None
        best_d = 1e9
        for sa in a_segs:
            for ax, az in sa:
                for sb in b_segs:
                    for bx, bz in sb:
                        d = math.hypot(ax - bx, az - bz)
                        if d < best_d:
                            best_d = d
                            best = (0.5 * (ax + bx), 0.5 * (az + bz))
        if best is None or best_d > tol:
            raise RuntimeError(f"Could not find shared OSM intersection node (min_d={best_d:.3f})")
        return best

    c1 = find_shared(renai_segs, shifu_segs)     # Ren'ai Rd x Shifu Rd (~47.05, 11.20)
    c2 = find_shared(shifu_segs, xinyi_segs)     # Shifu Rd x Xinyi Rd (~47.03, 16.20)
    c3 = find_shared(xinyi_segs, songzhi_segs)   # Xinyi Rd x Songzhi Rd (~48.92, 16.24)

    # Start on Ren'ai Rd Sec. 4 eastbound carriageway ~355 m west of Shifu Rd.
    renai_pts = [p for s in renai_segs for p in s if 43.3 <= p[0] <= 47.06 and 11.12 <= p[1] <= 11.25]
    renai_start_z = _nearest_z_on_polyline(43.50, renai_pts) if renai_pts else c1[1] - 0.07
    p_start = (43.50, renai_start_z)

    # End on Songzhi Rd ~400 m north of Xinyi Rd in the skyscraper canyon.
    songzhi_pts = [p for s in songzhi_segs for p in s if 48.8 <= p[0] <= 49.1 and 11.9 <= p[1] <= 16.25]
    songzhi_end_x = _nearest_x_on_polyline(12.20, songzhi_pts) if songzhi_pts else c3[0] + 0.03
    p_end = (songzhi_end_x, 12.20)

    return [p_start, c1, c2, c3, p_end]


def _fillet_polyline(
    corners: list[tuple[float, float]],
    radius: float = CORNER_FILLET_R_U,
    arc_steps: int = 8,
    straight_step: float = 0.14,
) -> tuple[list[tuple[float, float]], list[bool]]:
    """Replace sharp 90-degree corners with smooth circular arc fillets and resample."""
    pts: list[tuple[float, float]] = []
    is_turn: list[bool] = []

    def append_pt(x: float, z: float, turn: bool) -> None:
        if pts and math.hypot(x - pts[-1][0], z - pts[-1][1]) < 1e-4:
            return
        pts.append((x, z))
        is_turn.append(turn)

    def append_line(a: tuple[float, float], b: tuple[float, float], step: float) -> None:
        length = math.hypot(b[0] - a[0], b[1] - a[1])
        n = max(1, int(math.ceil(length / step)))
        for k in range(n + 1):
            t = k / n
            append_pt(a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, False)

    cur = corners[0]
    for i in range(1, len(corners) - 1):
        p_prev = corners[i - 1]
        p_cur = corners[i]
        p_next = corners[i + 1]

        d1x, d1z = p_cur[0] - p_prev[0], p_cur[1] - p_prev[1]
        l1 = math.hypot(d1x, d1z)
        u1x, u1z = d1x / l1, d1z / l1

        d2x, d2z = p_next[0] - p_cur[0], p_next[1] - p_cur[1]
        l2 = math.hypot(d2x, d2z)
        u2x, u2z = d2x / l2, d2z / l2

        dot = max(-0.999, min(0.999, u1x * u2x + u1z * u2z))
        ang = math.acos(dot)  # turn deflection angle
        half_deflect = 0.5 * ang
        tangent_dist = radius * math.tan(half_deflect)
        max_td = 0.42 * min(l1, l2)
        eff_r = radius
        if tangent_dist > max_td:
            tangent_dist = max_td
            eff_r = tangent_dist / max(math.tan(half_deflect), 1e-4)

        t_in = (p_cur[0] - u1x * tangent_dist, p_cur[1] - u1z * tangent_dist)
        t_out = (p_cur[0] + u2x * tangent_dist, p_cur[1] + u2z * tangent_dist)

        append_line(cur, t_in, straight_step)

        # Cross product determines left vs right turn in XZ plane (+Y up).
        cross = u1x * u2z - u1z * u2x
        sign = 1.0 if cross >= 0.0 else -1.0
        n1x, n1z = -sign * u1z, sign * u1x
        cx, cz = t_in[0] + n1x * eff_r, t_in[1] + n1z * eff_r

        a0 = math.atan2(t_in[1] - cz, t_in[0] - cx)
        a1 = math.atan2(t_out[1] - cz, t_out[0] - cx)
        da = a1 - a0
        while da > math.pi:
            da -= 2.0 * math.pi
        while da < -math.pi:
            da += 2.0 * math.pi

        for k in range(1, arc_steps):
            a = a0 + da * (k / arc_steps)
            append_pt(cx + math.cos(a) * eff_r, cz + math.sin(a) * eff_r, True)
        append_pt(t_out[0], t_out[1], True)
        cur = t_out

    append_line(cur, corners[-1], straight_step)
    return pts, is_turn


def _offset_right_lane(
    pts: list[tuple[float, float]],
) -> list[tuple[float, float]]:
    out: list[tuple[float, float]] = []
    n = len(pts)
    for i in range(n):
        p_prev = pts[max(0, i - 1)]
        p_next = pts[min(n - 1, i + 1)]
        tx, tz = p_next[0] - p_prev[0], p_next[1] - p_prev[1]
        tl = math.hypot(tx, tz)
        if tl < 1e-8:
            out.append(pts[i])
            continue
        tx /= tl
        tz /= tl
        # Right-hand normal in (+X East, +Y Up, -Z North) frame: (-tz, tx).
        rx, rz = -tz, tx
        off = LANE_OFFSET_RENAI_U if (pts[i][0] < 46.92 and pts[i][1] < 12.0) else LANE_OFFSET_DEFAULT_U
        out.append((pts[i][0] + rx * off, pts[i][1] + rz * off))
    return out


def _compute_speed_profile(
    pts_xz: list[tuple[float, float]],
    chord_half_u: float = 0.24,
    a_brake: float = 0.55,
    a_accel: float = 0.42,
) -> tuple[list[float], list[float], list[float]]:
    n = len(pts_xz)
    cum_s = [0.0]
    for i in range(1, n):
        cum_s.append(cum_s[-1] + math.hypot(pts_xz[i][0] - pts_xz[i - 1][0], pts_xz[i][1] - pts_xz[i - 1][1]))

    radii: list[float] = []
    v_lim: list[float] = []
    for i in range(n):
        p_prev = _sample_polyline_xz(pts_xz, cum_s, cum_s[i] - chord_half_u)
        p_cur = pts_xz[i]
        p_next = _sample_polyline_xz(pts_xz, cum_s, cum_s[i] + chord_half_u)
        ax, az = p_cur[0] - p_prev[0], p_cur[1] - p_prev[1]
        bx, bz = p_next[0] - p_cur[0], p_next[1] - p_cur[1]
        cx, cz = p_next[0] - p_prev[0], p_next[1] - p_prev[1]
        la, lb, lc = math.hypot(ax, az), math.hypot(bx, bz), math.hypot(cx, cz)
        if la < 1e-4 or lb < 1e-4 or lc < 1e-4:
            r_i = 1e4
        else:
            kappa = (2.0 * abs(ax * bz - az * bx)) / (la * lb * lc)
            r_i = 1.0 / max(kappa, 1e-5)
        radii.append(r_i)
        v_lim.append(min(1.0, max(0.28, math.sqrt(0.48 * r_i))))

    v = list(v_lim)
    for i in range(n - 2, -1, -1):
        ds = cum_s[i + 1] - cum_s[i]
        v[i] = min(v[i], math.sqrt(v[i + 1] * v[i + 1] + 2.0 * a_brake * ds))
    for i in range(1, n):
        ds = cum_s[i] - cum_s[i - 1]
        v[i] = min(v[i], math.sqrt(v[i - 1] * v[i - 1] + 2.0 * a_accel * ds))
    return v, v_lim, radii


def _leg_name(x: float, z: float) -> str:
    if x < 46.92 and z < 12.0:
        return "renai"
    if x < 47.40 and z >= 11.25 and z < 16.08:
        return "shifu"
    if x >= 47.00 and z >= 16.05 and x < 48.85:
        return "xinyi"
    return "songzhi"


def _smooth_1d(vals: list[float], passes: int = 3) -> list[float]:
    cur = list(vals)
    n = len(cur)
    for _ in range(passes):
        nxt = list(cur)
        for i in range(1, n - 1):
            nxt[i] = 0.25 * cur[i - 1] + 0.50 * cur[i] + 0.25 * cur[i + 1]
        cur = nxt
    return cur


def main() -> int:
    segs_by_name = _load_road_segments(ROAD_LABELS_JSON)
    corners = _build_osm_leg_points(segs_by_name)
    print(f"[gen_fpv] OSM loop corners: {[(round(x, 3), round(z, 3)) for x, z in corners]}")

    center_pts, is_turn = _fillet_polyline(corners, radius=CORNER_FILLET_R_U, arc_steps=8, straight_step=0.14)
    lane_pts = _offset_right_lane(center_pts)
    n = len(lane_pts)

    bbox = (
        min(p[0] for p in lane_pts) - 0.8,
        max(p[0] for p in lane_pts) + 0.8,
        min(p[1] for p in lane_pts) - 0.8,
        max(p[1] for p in lane_pts) + 0.8,
    )
    terrain = SpatialTerrain(TERRAIN_OBJ, cell=2.0)
    blds = LocalBuildings(DISTRICTS_DIR, bbox, cell=1.0)
    props = LocalProps(STREET_INSTANCES, bbox, cell=0.5)
    piers = LocalPiers(ELEVATED_SCENE, bbox, cell=0.5)
    print(f"[gen_fpv] Loaded local index: buildings={blds.count}, blocking_props={props.count}, piers={piers.count}")

    xs = [p[0] for p in lane_pts]
    zs = [p[1] for p in lane_pts]
    base_xs = list(xs)
    base_zs = list(zs)

    # Iteratively audit dense centripetal Catmull-Rom curve for building, prop & pier clearance.
    MAX_SHIFT_U = 0.115
    nudges = 0
    for iteration in range(24):
        hits = 0
        sample_ys = [terrain.sample_y(xs[i], zs[i]) + FPV_EYE_H_U for i in range(n)]
        for seg in range(n - 1):
            p1 = (xs[seg], sample_ys[seg], zs[seg])
            p2 = (xs[seg + 1], sample_ys[seg + 1], zs[seg + 1])
            p0 = (2 * p1[0] - p2[0], p1[1], 2 * p1[2] - p2[2]) if seg == 0 else (xs[seg - 1], sample_ys[seg - 1], zs[seg - 1])
            p3 = (2 * p2[0] - p1[0], p2[1], 2 * p2[2] - p1[2]) if seg + 2 >= n else (xs[seg + 2], sample_ys[seg + 2], zs[seg + 2])
            seg_len = math.hypot(p2[0] - p1[0], p2[2] - p1[2])
            steps = max(3, int(math.ceil(seg_len / 0.035)))
            for k in range(steps + 1):
                if seg > 0 and k == 0:
                    continue
                sx, _, sz = _centripetal_catmull_rom(p0, p1, p2, p3, k / steps)
                b_hit, bdx, bdz = blds.nearest_hit(sx, sz, BLD_CLEAR_U)
                pr_hit, prdx, prdz, pr_pen = piers.nearest_hit(sx, sz)
                p_hit, pdx, pdz, _pmesh, p_pen = props.nearest_hit(sx, sz)
                if not b_hit and not pr_hit and not p_hit:
                    continue
                hits += 1
                # Compute lateral nudge perpendicular to local tangent.
                tx, tz = p2[0] - p1[0], p2[2] - p1[2]
                tl = math.hypot(tx, tz)
                if tl < 1e-6:
                    continue
                nx, nz = -tz / tl, tx / tl
                # Prefer nudging north/left around curb-side cars when a single nudge gets trapped against bollards.
                if b_hit:
                    push_x, push_z, step_mag = bdx, bdz, 0.018
                elif pr_hit:
                    push_x, push_z, step_mag = prdx, prdz, max(0.016, pr_pen + 0.010)
                else:
                    push_x, push_z, step_mag = pdx, pdz, max(0.012, p_pen + 0.008)
                sign = 1.0 if (push_x * nx + push_z * nz) >= 0.0 else -1.0
                if (not b_hit and not pr_hit) and iteration >= 8:
                    sign = -1.0
                target_idx = seg if (k / steps) < 0.5 else seg + 1
                for di, w in ((-1, 0.45), (0, 1.0), (1, 0.45)):
                    j = target_idx + di
                    if 0 <= j < n:
                        cand_x = xs[j] + nx * sign * step_mag * w
                        cand_z = zs[j] + nz * sign * step_mag * w
                        shift = math.hypot(cand_x - base_xs[j], cand_z - base_zs[j])
                        if shift <= MAX_SHIFT_U:
                            xs[j] = cand_x
                            zs[j] = cand_z
                            nudges += 1
        if hits == 0:
            print(f"[gen_fpv] Obstacle audit converged clean on pass {iteration + 1} (nudges={nudges})")
            break
    else:
        print(f"[gen_fpv] WARN: audit reached max passes with remaining hits={hits}")

    # Final collision verification pass.
    raw_ys = [terrain.sample_y(xs[i], zs[i]) + FPV_EYE_H_U for i in range(n)]
    ys = _smooth_1d(raw_ys, passes=3)
    for i in range(n):
        ys[i] = max(ys[i], terrain.sample_y(xs[i], zs[i]) + FPV_MIN_EYE_H_U)

    final_bld_hits = 0
    final_prop_hits = 0
    final_pier_hits = 0
    prop_hit_samples: list[str] = []
    for seg in range(n - 1):
        p1 = (xs[seg], ys[seg], zs[seg])
        p2 = (xs[seg + 1], ys[seg + 1], zs[seg + 1])
        p0 = (2 * p1[0] - p2[0], p1[1], 2 * p1[2] - p2[2]) if seg == 0 else (xs[seg - 1], ys[seg - 1], zs[seg - 1])
        p3 = (2 * p2[0] - p1[0], p2[1], 2 * p2[2] - p1[2]) if seg + 2 >= n else (xs[seg + 2], ys[seg + 2], zs[seg + 2])
        seg_len = math.hypot(p2[0] - p1[0], p2[2] - p1[2])
        steps = max(3, int(math.ceil(seg_len / 0.035)))
        for k in range(steps + 1):
            if seg > 0 and k == 0:
                continue
            sx, _, sz = _centripetal_catmull_rom(p0, p1, p2, p3, k / steps)
            b_hit, _, _ = blds.nearest_hit(sx, sz, BLD_CLEAR_U)
            if b_hit:
                final_bld_hits += 1
            pr_hit, _, _, _ = piers.nearest_hit(sx, sz)
            if pr_hit:
                final_pier_hits += 1
            p_hit, _, _, pmesh, _ = props.nearest_hit(sx, sz)
            if p_hit:
                final_prop_hits += 1
                if len(prop_hit_samples) < 6:
                    prop_hit_samples.append(f"{pmesh}@({sx:.2f},{sz:.2f})")

    pts_xz = list(zip(xs, zs))
    total_len_u = sum(math.hypot(xs[i + 1] - xs[i], zs[i + 1] - zs[i]) for i in range(n - 1))
    speeds, _v_lims, _radii = _compute_speed_profile(pts_xz)

    # Smooth gaze pitch offset: slightly up along Shifu Rd & Xinyi Rd to frame Taipei 101.
    target_look_y = []
    for i in range(n):
        leg = _leg_name(xs[i], zs[i])
        if leg == "renai":
            target_look_y.append(0.012)
        elif leg == "shifu":
            target_look_y.append(0.048)
        elif leg == "xinyi":
            target_look_y.append(0.052)
        else:
            target_look_y.append(0.032)
    look_ys = _smooth_1d(target_look_y, passes=5)

    # Milestone labels placed once per leg transition.
    label_map = {
        0: "Ren'ai Rd Sec. 4 (Eastbound)",
    }
    prev_leg = "renai"
    for i in range(1, n):
        cur_leg = _leg_name(xs[i], zs[i])
        if cur_leg != prev_leg:
            if cur_leg == "shifu":
                label_map[i] = "Shifu Rd (Taipei City Hall & Taipei 101)"
            elif cur_leg == "xinyi":
                label_map[i] = "Xinyi Rd Sec. 5 (Taipei 101 South)"
            elif cur_leg == "songzhi":
                label_map[i] = "Songzhi Rd (Xinyi Skyscraper Canyon)"
            prev_leg = cur_leg

    # Smooth lighting transition from afternoon_sun (Ren'ai) -> bright xinyi_sun (Shifu/101/Songzhi).
    transition_idx = next((i for i in range(n) if _leg_name(xs[i], zs[i]) != "renai"), n)

    checkpoints: list[dict] = []
    for i in range(n):
        v_i = speeds[i]
        frac = max(0.0, min(1.0, (v_i - 0.28) / 0.72))
        look_ahead = round(0.28 + 0.47 * frac, 2)
        entry: dict = {}
        if i in label_map:
            entry["label"] = label_map[i]
        entry["eye"] = [round(xs[i], 3), round(ys[i], 3), round(zs[i], 3)]
        entry["speed_scale"] = round(v_i, 3)
        entry["look_ahead"] = look_ahead
        entry["look_offset"] = [0.0, round(look_ys[i], 4), 0.0]
        entry["lighting"] = "afternoon_sun" if i < transition_idx else "xinyi_sun"
        checkpoints.append(entry)

    script = {
        "version": 1,
        "name": "Taipei Downtown First-Person View (FPV) Tour",
        "scene_file": "build/taipei/taipei_city.rtp",
        "fallback_scene_file": "assets/taipei/taipei_city.rtb",
        "fps": 20,
        "width": 640,
        "height": 360,
        "spp": 16,
        "bounces": 6,
        "ground_res": 2048,
        "tri_budget": 1850000,
        "loop": False,
        "interpolation": "centripetal_catmull_rom",
        "duration": 32.0,
        "start_ease": 1.4,
        "end_ease": 1.8,
        "look_ahead": 0.65,
        "target_y_offset": 0.015,
        "fov": 62.0,
        "lighting_presets": {
            "afternoon_sun": {
                "sun": [-0.68, 0.52, -0.51],
                "sky": 0.72,
                "sun_direct": 3.4,
                "haze": 0.0010,
                "exposure": 1.0,
            },
            "xinyi_sun": {
                "sun": [-0.55, 0.58, -0.60],
                "sky": 0.85,
                "sun_direct": 3.5,
                "haze": 0.0011,
                "exposure": 1.12,
            },
        },
        "checkpoints": checkpoints,
    }
    OUT_JSON.write_text(json.dumps(script, indent=2) + "\n", encoding="utf-8")

    print(
        f"[gen_fpv] Wrote {OUT_JSON}: {len(checkpoints)} checkpoints, "
        f"len={total_len_u * 100.0 / 1000.0:.2f} km, y=[{min(ys):.3f}..{max(ys):.3f}], "
        f"speed=[{min(speeds):.3f}..{statistics.median(speeds):.3f}..{max(speeds):.3f}], "
        f"final_bld_hits={final_bld_hits}, final_prop_hits={final_prop_hits}, final_pier_hits={final_pier_hits}"
    )
    if prop_hit_samples:
        print(f"[gen_fpv] Remaining prop hit samples: {prop_hit_samples}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
