"""Generic OSM surface-street topology graph & city-wide 3D road/viaduct builder.

Zero external dependencies. Works identically for ANY city/district OSM road dataset:
  - Extracts real intersections with true OSM compass-angle RoadArms
  - Merges split dual-carriageway crossings cleanly
  - Emits terrain-conforming 3D roads (ALL hw_class 0..6) with texture-baked lane/edge/
    crosswalk/stop-bar markings (ZERO fragile floating paint quads!)
  - Emits continuous shared-vertex mitered ribbons with left/right edge terrain clamping
  - Emits terrain-following 2-ring upgraded intersection aprons & exact circle-clipped arms
  - Emits elevated expressways/bridges (layer >= 1) as 3D box-girder viaducts with smooth
    transition ramps and TLAS/BLAS pier placements.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import math
import pathlib

from .bridges import is_excluded_by_bridge
from .geometry import ObjBuilder
from .loaders import MAJOR_RIVER_CHANNELS, RoadWay

# World-space UV tile scales (1.0 unit = 100 m)
UV_ASPHALT = 22.2     # 4.5 m tile
UV_PAVER = 41.7       # 2.4 m tile (30 cm sidewalk pavers)
UV_CURB = 31.2        # 3.2 m tile (80 cm granite curb stones)
UV_ROAD_V = 8.333     # 12.0 m longitudinal tile for lane dashes

UV_MIN = 0.008        # inset away from [0, 1] edges so fract() never wraps across atlas tiles
UV_MAX = 0.992

CURB_H = 0.0020       # 20 cm raised curb
SKIRT_DROP = 0.025    # 2.5 m outer curb foundation skirt
ROAD_LIFT = 0.0085    # 85 cm above coarse DEM mesh surface
APRON_LIFT = 0.0098   # 98 cm above DEM mesh surface (wins over cls_lift <= 0.0012 at junctions)
CLS_LIFT: dict[int, float] = {
    0: 0.0000,
    1: 0.0001,
    2: 0.0004,
    3: 0.0008,
    4: 0.0012,
    5: 0.0016,
    6: 0.0018,
}


@dataclass
class RoadArm:
    """Single outgoing road arm radiating from an intersection center."""
    angle_rad: float           # atan2(dz, dx) pointing AWAY from center
    dir_xz: tuple[float, float]
    width_m: float
    hw_class: int              # 2=tertiary, 3=secondary, 4=primary, 5=trunk
    has_median: bool
    oneway: bool
    polyline_pts: list[tuple[float, float]] = field(default_factory=list)


@dataclass
class Intersection:
    """Canonical road intersection merged from real OSM ways."""
    center_xz: tuple[float, float]
    arms: list[RoadArm]        # sorted CCW by angle_rad
    score: float               # importance score (sum of arm hw_class & widths)


@dataclass
class IntersectionApron:
    """Resolved 3D geometry record for an upgraded intersection (shared with prop populator)."""
    junc: Intersection
    cx: float
    cz: float
    apron_r: float
    max_hw: float
    y_apron: float
    y_sw_apron: float
    apron_skirt: float


def _ang_diff(a: float, b: float) -> float:
    d = abs(a - b) % (2.0 * math.pi)
    return min(d, 2.0 * math.pi - d)


def _cluster_arms(raw_arms: list[RoadArm], merge_deg: float = 28.0) -> list[RoadArm]:
    """Merge near-collinear outgoing road directions (e.g., divided dual carriageways)."""
    if not raw_arms:
        return []
    merge_rad = math.radians(merge_deg)
    ordered = sorted(raw_arms, key=lambda a: (a.hw_class, a.width_m), reverse=True)
    clusters: list[list[RoadArm]] = []
    for arm in ordered:
        matched = False
        for cl in clusters:
            if _ang_diff(arm.angle_rad, cl[0].angle_rad) <= merge_rad:
                cl.append(arm)
                matched = True
                break
        if not matched:
            clusters.append([arm])

    merged: list[RoadArm] = []
    for cl in clusters:
        sx = sum(math.cos(a.angle_rad) * (a.hw_class + 1) for a in cl)
        sz = sum(math.sin(a.angle_rad) * (a.hw_class + 1) for a in cl)
        ang = math.atan2(sz, sx)
        ux, uz = math.cos(ang), math.sin(ang)
        max_cls = max(a.hw_class for a in cl)
        oneway_cnt = sum(1 for a in cl if a.oneway)
        if len(cl) >= 2 and oneway_cnt >= 2:
            width_m = min(38.0, sum(a.width_m for a in cl[:2]) + 3.0)
            has_median = True
            oneway = False
        else:
            width_m = max(a.width_m for a in cl)
            has_median = any(a.has_median for a in cl) or width_m >= 22.0
            oneway = all(a.oneway for a in cl)
        best_poly = max((a.polyline_pts for a in cl), key=len, default=[])
        merged.append(RoadArm(
            angle_rad=ang,
            dir_xz=(ux, uz),
            width_m=width_m,
            hw_class=max_cls,
            has_median=has_median,
            oneway=oneway,
            polyline_pts=best_poly,
        ))
    merged.sort(key=lambda a: a.angle_rad)
    return merged


def _is_true_junction(arms: list[RoadArm]) -> bool:
    if len(arms) >= 3:
        return True
    if len(arms) == 2:
        d = math.degrees(_ang_diff(arms[0].angle_rad, arms[1].angle_rad))
        return 25.0 <= d <= 155.0
    return False


def build_road_graph(roads: list[RoadWay], min_hw_class: int = 2) -> list[Intersection]:
    """Extract canonical merged surface intersections from raw OSM road polylines."""
    cell = 0.05
    buckets: dict[tuple[int, int], list[RoadArm]] = {}
    pts_sum: dict[tuple[int, int], list[float]] = {}

    def add_arm(kx: int, kz: int, x: float, z: float, dx: float, dz: float, rw: RoadWay, tail_pts: list[tuple[float, float]]) -> None:
        elen = math.hypot(dx, dz)
        if elen < 0.03:
            return
        ang = math.atan2(dz, dx)
        key = (kx, kz)
        buckets.setdefault(key, []).append(RoadArm(
            angle_rad=ang,
            dir_xz=(dx / elen, dz / elen),
            width_m=rw.width_m,
            hw_class=rw.hw_class,
            has_median=(rw.flags & 4) != 0,
            oneway=(rw.flags & 2) != 0,
            polyline_pts=tail_pts,
        ))
        acc = pts_sum.get(key)
        if acc is None:
            pts_sum[key] = [x, z, 1.0]
        else:
            acc[0] += x
            acc[1] += z
            acc[2] += 1.0

    for rw in roads:
        if rw.is_tunnel or rw.hw_class < min_hw_class or rw.hw_class >= 6 or (rw.flags & 1) != 0 or rw.layer > 0:
            continue
        pts = rw.pts_xz
        n = len(pts)
        for i in range(n):
            x, z = pts[i]
            kx = int(round(x / cell))
            kz = int(round(z / cell))
            if i + 1 < n:
                nx, nz = pts[i + 1]
                tx, tz = nx, nz
                for j in range(i + 1, min(n, i + 4)):
                    tx, tz = pts[j]
                    if math.hypot(tx - x, tz - z) >= 0.14:
                        break
                add_arm(kx, kz, x, z, tx - x, tz - z, rw, pts[i : min(n, i + 12)])
            if i > 0:
                px, pz = pts[i - 1]
                tx, tz = px, pz
                for j in range(i - 1, max(-1, i - 4), -1):
                    tx, tz = pts[j]
                    if math.hypot(tx - x, tz - z) >= 0.14:
                        break
                add_arm(kx, kz, x, z, tx - x, tz - z, rw, list(reversed(pts[max(0, i - 11) : i + 1])))

    raw_junc: list[tuple[float, float, float, list[RoadArm]]] = []
    for key, arms in buckets.items():
        if len(arms) < 2:
            continue
        clustered = _cluster_arms(arms, merge_deg=26.0)
        if not _is_true_junction(clustered):
            continue
        sx, sz, sc = pts_sum[key]
        cx, cz = sx / sc, sz / sc
        score = sum(a.hw_class * 10.0 + a.width_m for a in clustered)
        raw_junc.append((score, cx, cz, clustered))

    raw_junc.sort(key=lambda t: t[0], reverse=True)

    merge_r = 0.34
    grid_r = 0.40
    spatial: dict[tuple[int, int], list[int]] = {}
    groups: list[tuple[float, float, float, list[RoadArm]]] = []
    for score, cx, cz, arms in raw_junc:
        gx, gz = int(math.floor(cx / grid_r)), int(math.floor(cz / grid_r))
        hit_idx = -1
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for idx in spatial.get((gx + dx, gz + dz), ()):
                    _, ox, oz, _ = groups[idx]
                    if math.hypot(cx - ox, cz - oz) <= merge_r:
                        hit_idx = idx
                        break
                if hit_idx >= 0:
                    break
            if hit_idx >= 0:
                break
        if hit_idx >= 0:
            oscore, ox, oz, oarms = groups[hit_idx]
            w0, w1 = max(oscore, 1.0), max(score, 1.0)
            ncx = (ox * w0 + cx * w1) / (w0 + w1)
            ncz = (oz * w0 + cz * w1) / (w0 + w1)
            groups[hit_idx] = (oscore + score * 0.25, ncx, ncz, oarms + arms)
        else:
            groups.append((score, cx, cz, list(arms)))
            spatial.setdefault((gx, gz), []).append(len(groups) - 1)

    out: list[Intersection] = []
    for _, cx, cz, all_arms in groups:
        final_arms = _cluster_arms(all_arms, merge_deg=30.0)
        if not _is_true_junction(final_arms):
            continue
        score = sum(a.hw_class * 12.0 + a.width_m for a in final_arms)
        out.append(Intersection(center_xz=(cx, cz), arms=final_arms, score=score))
    out.sort(key=lambda j: j.score, reverse=True)
    return out


def find_nearest_intersection(
    intersections: list[Intersection],
    target_xz: tuple[float, float],
    max_dist: float = 1.5,
    min_arms: int = 3,
) -> Intersection | None:
    tx, tz = target_xz
    best: Intersection | None = None
    best_key = (1e9, 1e9)
    for j in intersections:
        if len(j.arms) < min_arms:
            continue
        d = math.hypot(j.center_xz[0] - tx, j.center_xz[1] - tz)
        if d <= max_dist:
            rank = (d - min(0.18, j.score * 0.0005), -j.score)
            if rank < best_key:
                best_key = rank
                best = j
    if best is None and min_arms > 2:
        return find_nearest_intersection(intersections, target_xz, max_dist=max_dist, min_arms=2)
    return best


def _simplify_poly(pts: list[tuple[float, float]], eps: float) -> list[tuple[float, float]]:
    if len(pts) <= 2:
        return pts
    keep = [False] * len(pts)
    keep[0] = True
    keep[-1] = True
    stack = [(0, len(pts) - 1)]
    eps2 = eps * eps
    while stack:
        a, b = stack.pop()
        if b - a <= 1:
            continue
        ax, az = pts[a]
        bx, bz = pts[b]
        dx, dz = bx - ax, bz - az
        l2 = dx * dx + dz * dz
        best_d2 = -1.0
        best_i = -1
        for i in range(a + 1, b):
            px, pz = pts[i]
            if l2 < 1e-12:
                d2 = (px - ax) ** 2 + (pz - az) ** 2
            else:
                t = max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / l2))
                d2 = (px - (ax + t * dx)) ** 2 + (pz - (az + t * dz)) ** 2
            if d2 > best_d2:
                best_d2 = d2
                best_i = i
        if best_d2 > eps2 and best_i >= 0:
            keep[best_i] = True
            stack.append((a, best_i))
            stack.append((best_i, b))
    return [pts[i] for i, k in enumerate(keep) if k]


def _split_long_segs(pts: list[tuple[float, float]], max_len: float) -> list[tuple[float, float]]:
    if len(pts) < 2:
        return pts
    out = [pts[0]]
    for i in range(len(pts) - 1):
        ax, az = pts[i]
        bx, bz = pts[i + 1]
        d = math.hypot(bx - ax, bz - az)
        if d > max_len:
            steps = int(math.ceil(d / max_len))
            for s in range(1, steps):
                t = s / steps
                out.append((ax + (bx - ax) * t, az + (bz - az) * t))
        out.append((bx, bz))
    return out


def _clean_polyline(pts: list[tuple[float, float]], min_step: float = 0.012) -> list[tuple[float, float]]:
    if not pts:
        return []
    out = [pts[0]]
    for p in pts[1:]:
        if math.hypot(p[0] - out[-1][0], p[1] - out[-1][1]) >= min_step:
            out.append(p)
    return out


def _near_river(x: float, z: float, pad: float = 0.08) -> bool:
    for pts, hw in MAJOR_RIVER_CHANNELS:
        lim = hw + pad
        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            l2 = dx * dx + dz * dz
            if l2 < 1e-8:
                continue
            t = max(0.0, min(1.0, ((x - ax) * dx + (z - az) * dz) / l2))
            if math.hypot(x - (ax + t * dx), z - (az + t * dz)) < lim:
                return True
    return False


def _emit_curb_wall(
    ob: ObjBuilder,
    mat: str,
    p0: tuple[float, float],
    p1: tuple[float, float],
    y_bot0: float,
    y_top0: float,
    y_bot1: float,
    y_top1: float,
) -> None:
    dx, dz = p1[0] - p0[0], p1[1] - p0[1]
    elen = math.hypot(dx, dz)
    if elen < 1e-5:
        return
    ob.add_quad(
        mat,
        (p0[0], y_bot0, p0[1]),
        (p1[0], y_bot1, p1[1]),
        (p1[0], y_top1, p1[1]),
        (p0[0], y_top0, p0[1]),
        (0, 0), (elen * UV_CURB, 0), (elen * UV_CURB, 1), (0, 1),
    )


def _compute_miter_offsets(
    pts: list[tuple[float, float]],
    offset_l: float,
    offset_r: float,
    max_miter_mult: float = 2.2,
) -> tuple[list[tuple[float, float]], list[tuple[float, float]]]:
    """Compute continuous left (-right) and right (+right) mitered vertex chains for a polyline."""
    n = len(pts)
    left_pts: list[tuple[float, float]] = []
    right_pts: list[tuple[float, float]] = []
    if n < 2:
        return left_pts, right_pts

    # Precompute unit right normals for each segment: r = (-dz, dx)
    seg_r: list[tuple[float, float]] = []
    for i in range(n - 1):
        dx = pts[i + 1][0] - pts[i][0]
        dz = pts[i + 1][1] - pts[i][1]
        elen = math.hypot(dx, dz)
        if elen < 1e-7:
            seg_r.append(seg_r[-1] if seg_r else (1.0, 0.0))
        else:
            seg_r.append((-dz / elen, dx / elen))

    for i in range(n):
        if i == 0:
            mx, mz = seg_r[0]
            scale = 1.0
        elif i == n - 1:
            mx, mz = seg_r[-1]
            scale = 1.0
        else:
            r0x, r0z = seg_r[i - 1]
            r1x, r1z = seg_r[i]
            bx, bz = r0x + r1x, r0z + r1z
            bl = math.hypot(bx, bz)
            if bl < 1e-4:
                mx, mz = r1x, r1z
                scale = 1.0
            else:
                mx, mz = bx / bl, bz / bl
                denom = mx * r1x + mz * r1z
                if denom < 1.0 / max_miter_mult:
                    scale = max_miter_mult
                else:
                    scale = min(max_miter_mult, 1.0 / denom)
        px, pz = pts[i]
        left_pts.append((px + mx * offset_l * scale, pz + mz * offset_l * scale))
        right_pts.append((px + mx * offset_r * scale, pz + mz * offset_r * scale))
    return left_pts, right_pts


def _clip_segment_outside_circles(
    ax: float, az: float, bx: float, bz: float,
    circles: list[tuple[float, float, float]],
) -> list[tuple[float, float]]:
    """Return sorted [t0, t1] outside intervals in [0, 1] for segment AB against exclusion circles."""
    if not circles:
        return [(0.0, 1.0)]
    dx, dz = bx - ax, bz - az
    a_coef = dx * dx + dz * dz
    if a_coef < 1e-10:
        return []
    blocked: list[tuple[float, float]] = []
    for cx, cz, r in circles:
        fx, fz = ax - cx, az - cz
        b_coef = 2.0 * (fx * dx + fz * dz)
        c_coef = fx * fx + fz * fz - r * r
        disc = b_coef * b_coef - 4.0 * a_coef * c_coef
        if disc <= 0.0:
            continue
        sd = math.sqrt(disc)
        t0 = (-b_coef - sd) / (2.0 * a_coef)
        t1 = (-b_coef + sd) / (2.0 * a_coef)
        lo = max(0.0, t0)
        hi = min(1.0, t1)
        if hi > lo + 1e-5:
            blocked.append((lo, hi))
    if not blocked:
        return [(0.0, 1.0)]
    blocked.sort()
    merged: list[tuple[float, float]] = [blocked[0]]
    for lo, hi in blocked[1:]:
        if lo <= merged[-1][1] + 1e-5:
            merged[-1] = (merged[-1][0], max(merged[-1][1], hi))
        else:
            merged.append((lo, hi))
    out: list[tuple[float, float]] = []
    cur = 0.0
    for lo, hi in merged:
        if lo > cur + 1e-4:
            out.append((cur, lo))
        cur = max(cur, hi)
    if cur < 1.0 - 1e-4:
        out.append((cur, 1.0))
    return out


def _clip_polyline_outside_aprons(
    pts: list[tuple[float, float]],
    apron_grid: dict[tuple[int, int], list[IntersectionApron]],
    grid_cell: float,
    xw_approach_len: float,
) -> list[list[tuple[float, float]]]:
    """Analytically split a polyline at upgraded apron+crosswalk boundaries (zero gaps!)."""
    if len(pts) < 2 or not apron_grid:
        return [pts]
    chains: list[list[tuple[float, float]]] = []
    cur: list[tuple[float, float]] = []

    for i in range(len(pts) - 1):
        ax, az = pts[i]
        bx, bz = pts[i + 1]
        min_x, max_x = min(ax, bx), max(ax, bx)
        min_z, max_z = min(az, bz), max(az, bz)
        gx0 = int(math.floor(min_x / grid_cell)) - 1
        gx1 = int(math.floor(max_x / grid_cell)) + 1
        gz0 = int(math.floor(min_z / grid_cell)) - 1
        gz1 = int(math.floor(max_z / grid_cell)) + 1
        seen: set[int] = set()
        circles: list[tuple[float, float, float]] = []
        for gz in range(gz0, gz1 + 1):
            for gx in range(gx0, gx1 + 1):
                for ap in apron_grid.get((gx, gz), ()):
                    aid = id(ap)
                    if aid in seen:
                        continue
                    seen.add(aid)
                    # Tuck 50 cm cleanly under the textured crosswalk approach strip
                    rc = ap.apron_r + xw_approach_len - 0.005
                    if (ap.cx + rc >= min_x and ap.cx - rc <= max_x
                            and ap.cz + rc >= min_z and ap.cz - rc <= max_z):
                        circles.append((ap.cx, ap.cz, rc))
        intervals = _clip_segment_outside_circles(ax, az, bx, bz, circles)
        for t0, t1 in intervals:
            p0 = (ax + (bx - ax) * t0, az + (bz - az) * t0)
            p1 = (ax + (bx - ax) * t1, az + (bz - az) * t1)
            if math.hypot(p1[0] - p0[0], p1[1] - p0[1]) < 0.015:
                continue
            if cur and math.hypot(p0[0] - cur[-1][0], p0[1] - cur[-1][1]) < 1e-3:
                cur.append(p1)
            else:
                if len(cur) >= 2:
                    chains.append(cur)
                cur = [p0, p1]
    if len(cur) >= 2:
        chains.append(cur)
    return chains


def _choose_road_mat(rw: RoadWay) -> str:
    oneway = (rw.flags & 2) != 0
    if rw.hw_class <= 1:
        return "taipei_road_local"
    if rw.hw_class == 2:
        if oneway:
            return "taipei_road_oneway"
        return "taipei_road_local" if rw.width_m < 11.5 else "taipei_road_arterial_2way"
    if rw.hw_class >= 6:
        return "taipei_road_expressway"
    return "taipei_road_oneway" if oneway else "taipei_road_arterial_2way"


def _emit_miter_ribbon(
    ob: ObjBuilder,
    mat: str,
    left_pts: list[tuple[float, float]],
    right_pts: list[tuple[float, float]],
    y_left: list[float],
    y_right: list[float],
    s_cum: list[float],
    u0: float,
    u1: float,
    v_scale: float,
    flip_down: bool = False,
) -> None:
    for i in range(len(left_pts) - 1):
        p0 = (left_pts[i][0], y_left[i], left_pts[i][1])
        p1 = (right_pts[i][0], y_right[i], right_pts[i][1])
        p2 = (right_pts[i + 1][0], y_right[i + 1], right_pts[i + 1][1])
        p3 = (left_pts[i + 1][0], y_left[i + 1], left_pts[i + 1][1])
        v0 = s_cum[i] * v_scale
        v1 = s_cum[i + 1] * v_scale
        if flip_down:
            ob.add_quad(mat, p3, p2, p1, p0, (u0, v1), (u1, v1), (u1, v0), (u0, v0))
        else:
            ob.add_quad(mat, p0, p1, p2, p3, (u0, v0), (u1, v0), (u1, v1), (u0, v1))


def build_city_arterial_roads_obj(
    out_dir: pathlib.Path,
    roads: list[RoadWay],
    intersections: list[Intersection],
    mesh_y,
    profile: str,
    rules: dict | None = None,
) -> tuple[int, list[IntersectionApron], list[tuple[float, float, float, float]]]:
    """Emit terrain-conforming 3D roads (hw_class 0..6), sloped intersections & elevated viaducts.

    Returns (tri_count, upgraded_aprons, viaduct_piers) where each pier is (x, y_top, z, rot_y_deg).
    """
    r = rules or {}
    curb_h = float(r.get("curb_h_m", 0.20)) / 100.0
    sw_depth = float(r.get("sidewalk_depth_m", 6.0)) / 100.0
    xw_w = float(r.get("crosswalk_width_m", 4.0)) / 100.0
    xw_approach_len = xw_w + 0.028  # ~6.8 m baked crosswalk + stop bar approach
    skirt_drop = float(r.get("skirt_drop_m", 4.0)) / 100.0
    skirt_drop = min(skirt_drop, SKIRT_DROP)
    inter_min_hw = int(r.get("intersection_min_hw", {}).get(profile, 4 if profile == "showcase" else 3))
    max_upgraded = int(r.get("max_upgraded_intersections", {}).get(profile, 400 if profile == "showcase" else 1200))

    ob = ObjBuilder("taipei_city.mtl", xz_decimals=3, y_decimals=4)

    if profile == "full":
        eps_map = {0: 0.18, 1: 0.16, 2: 0.12, 3: 0.08, 4: 0.08, 5: 0.08, 6: 0.10}
        max_seg_map = {0: 1.20, 1: 1.00, 2: 0.80, 3: 0.55, 4: 0.55, 5: 0.55, 6: 0.75}
        pier_spacing = 0.34
    else:
        eps_map = {0: 0.25, 1: 0.22, 2: 0.16, 3: 0.12, 4: 0.10, 5: 0.10, 6: 0.14}
        max_seg_map = {0: 1.60, 1: 1.40, 2: 1.10, 3: 0.85, 4: 0.80, 5: 0.80, 6: 1.00}
        pier_spacing = 0.50

    def y_apron_at(x: float, z: float) -> float:
        return mesh_y(x, z) + APRON_LIFT

    def y_sw_at(x: float, z: float) -> float:
        return mesh_y(x, z) + APRON_LIFT + curb_h

    # 1. Terrain-conforming 2-ring upgraded intersections across ALL 12 districts (ZERO flat cliffs!)
    aprons: list[IntersectionApron] = []
    apron_grid: dict[tuple[int, int], list[IntersectionApron]] = {}
    grid_cell = 0.60
    for j in intersections:
        if len(aprons) >= max_upgraded:
            break
        if len(j.arms) < 3 or max(a.hw_class for a in j.arms) < inter_min_hw:
            continue
        cx, cz = j.center_xz
        if _near_river(cx, cz, pad=0.12):
            continue
        max_hw = max(max(0.055, (a.width_m * 0.5) / 100.0) for a in j.arms)
        apron_r = max_hw + 0.042
        y_center = y_apron_at(cx, cz)
        ap = IntersectionApron(j, cx, cz, apron_r, max_hw, y_center, y_center + curb_h, skirt_drop)
        aprons.append(ap)
        pad_r = apron_r + xw_approach_len + 0.02
        for gz in range(int(math.floor((cz - pad_r) / grid_cell)), int(math.floor((cz + pad_r) / grid_cell)) + 1):
            for gx in range(int(math.floor((cx - pad_r) / grid_cell)), int(math.floor((cx + pad_r) / grid_cell)) + 1):
                apron_grid.setdefault((gx, gz), []).append(ap)

        # Watertight 2-ring 24-gon asphalt disc hugging terrain curvature with PLANAR UVs
        n_disc = 24
        disc_r = math.hypot(apron_r, max_hw) + 0.008
        mid_r = disc_r * 0.50
        c_uv = (cx * UV_ASPHALT, cz * UV_ASPHALT)
        center_v = (cx, y_center, cz)
        for i in range(n_disc):
            a0 = (i / n_disc) * 2.0 * math.pi
            a1 = ((i + 1) / n_disc) * 2.0 * math.pi
            ca0, sa0 = math.cos(a0), math.sin(a0)
            ca1, sa1 = math.cos(a1), math.sin(a1)
            mx0, mz0 = cx + ca0 * mid_r, cz + sa0 * mid_r
            mx1, mz1 = cx + ca1 * mid_r, cz + sa1 * mid_r
            ox0, oz0 = cx + ca0 * disc_r, cz + sa0 * disc_r
            ox1, oz1 = cx + ca1 * disc_r, cz + sa1 * disc_r
            ym0, ym1 = y_apron_at(mx0, mz0), y_apron_at(mx1, mz1)
            yo0, yo1 = y_apron_at(ox0, oz0), y_apron_at(ox1, oz1)
            # Inner fan (true geometric normal)
            ob.add_tri(
                "taipei_asphalt",
                center_v, (mx1, ym1, mz1), (mx0, ym0, mz0),
                c_uv, (mx1 * UV_ASPHALT, mz1 * UV_ASPHALT), (mx0 * UV_ASPHALT, mz0 * UV_ASPHALT),
            )
            # Outer ring (true geometric normal)
            ob.add_quad(
                "taipei_asphalt",
                (mx0, ym0, mz0), (mx1, ym1, mz1), (ox1, yo1, oz1), (ox0, yo0, oz0),
                (mx0 * UV_ASPHALT, mz0 * UV_ASPHALT), (mx1 * UV_ASPHALT, mz1 * UV_ASPHALT),
                (ox1 * UV_ASPHALT, oz1 * UV_ASPHALT), (ox0 * UV_ASPHALT, oz0 * UV_ASPHALT),
            )
            _emit_curb_wall(ob, "taipei_curb", (ox1, oz1), (ox0, oz0), yo1 - skirt_drop, yo1, yo0 - skirt_drop, yo0)

        # Corner sidewalk plazas + ONE texture-baked crosswalk approach strip per arm (0 floating decals!)
        arms = j.arms
        for ai in range(len(arms)):
            a_cur = arms[ai]
            a_nxt = arms[(ai + 1) % len(arms)]
            ang0 = math.atan2(a_cur.dir_xz[1], a_cur.dir_xz[0])
            ang1 = math.atan2(a_nxt.dir_xz[1], a_nxt.dir_xz[0])
            d_ang = (ang1 - ang0) % (2.0 * math.pi)
            hw_c = max(0.055, (a_cur.width_m * 0.5) / 100.0)
            uxc, uzc = a_cur.dir_xz
            rxc, rzc = -uzc, uxc
            if 0.15 < d_ang < math.pi * 0.95:
                hw_n = max(0.055, (a_nxt.width_m * 0.5) / 100.0)
                uxn, uzn = a_nxt.dir_xz
                rxn, rzn = -uzn, uxn
                pi0 = (cx + uxc * apron_r + rxc * hw_c, cz + uzc * apron_r + rzc * hw_c)
                po0 = (cx + uxc * apron_r + rxc * (hw_c + sw_depth), cz + uzc * apron_r + rzc * (hw_c + sw_depth))
                pi1 = (cx + uxn * apron_r - rxn * hw_n, cz + uzn * apron_r - rzn * hw_n)
                po1 = (cx + uxn * apron_r - rxn * (hw_n + sw_depth), cz + uzn * apron_r - rzn * (hw_n + sw_depth))
                yi0, yo0 = y_sw_at(*pi0), y_sw_at(*po0)
                yi1, yo1 = y_sw_at(*pi1), y_sw_at(*po1)
                ob.add_quad(
                    "taipei_sidewalk",
                    (pi0[0], yi0, pi0[1]), (pi1[0], yi1, pi1[1]),
                    (po1[0], yo1, po1[1]), (po0[0], yo0, po0[1]),
                    (pi0[0] * UV_PAVER, pi0[1] * UV_PAVER),
                    (pi1[0] * UV_PAVER, pi1[1] * UV_PAVER),
                    (po1[0] * UV_PAVER, po1[1] * UV_PAVER),
                    (po0[0] * UV_PAVER, po0[1] * UV_PAVER),
                )
                _emit_curb_wall(ob, "taipei_curb", pi0, pi1, yi0 - skirt_drop, yi0, yi1 - skirt_drop, yi1)
                _emit_curb_wall(ob, "taipei_curb", po1, po0, yo1 - skirt_drop, yo1, yo0 - skirt_drop, yo0)

            # Single texture-baked crosswalk + stop bar + red curb approach strip
            s0 = apron_r
            s1 = apron_r + xw_approach_len
            q0 = (cx + uxc * s0 - rxc * hw_c, cz + uzc * s0 - rzc * hw_c)
            q1 = (cx + uxc * s0 + rxc * hw_c, cz + uzc * s0 + rzc * hw_c)
            q2 = (cx + uxc * s1 + rxc * hw_c, cz + uzc * s1 + rzc * hw_c)
            q3 = (cx + uxc * s1 - rxc * hw_c, cz + uzc * s1 - rzc * hw_c)
            xw_mat = "taipei_road_crosswalk_oneway" if a_cur.oneway else "taipei_road_crosswalk"
            ob.add_quad(
                xw_mat,
                (q0[0], y_apron_at(*q0), q0[1]),
                (q1[0], y_apron_at(*q1), q1[1]),
                (q2[0], y_apron_at(*q2), q2[1]),
                (q3[0], y_apron_at(*q3), q3[1]),
                (UV_MIN, UV_MIN), (UV_MAX, UV_MIN), (UV_MAX, UV_MAX), (UV_MIN, UV_MAX),
            )
            # Flanking sidewalk extensions beside the crosswalk approach (matched width, flush with plaza)
            for side in (-1.0, 1.0):
                t_in = side * hw_c
                t_out = side * (hw_c + sw_depth)
                ta, tb = (t_in, t_out) if side > 0.0 else (t_out, t_in)
                sp0 = (cx + uxc * s0 + rxc * ta, cz + uzc * s0 + rzc * ta)
                sp1 = (cx + uxc * s0 + rxc * tb, cz + uzc * s0 + rzc * tb)
                sp2 = (cx + uxc * s1 + rxc * tb, cz + uzc * s1 + rzc * tb)
                sp3 = (cx + uxc * s1 + rxc * ta, cz + uzc * s1 + rzc * ta)
                ob.add_quad(
                    "taipei_sidewalk",
                    (sp0[0], y_sw_at(*sp0), sp0[1]),
                    (sp1[0], y_sw_at(*sp1), sp1[1]),
                    (sp2[0], y_sw_at(*sp2), sp2[1]),
                    (sp3[0], y_sw_at(*sp3), sp3[1]),
                    (sp0[0] * UV_PAVER, sp0[1] * UV_PAVER),
                    (sp1[0] * UV_PAVER, sp1[1] * UV_PAVER),
                    (sp2[0] * UV_PAVER, sp2[1] * UV_PAVER),
                    (sp3[0] * UV_PAVER, sp3[1] * UV_PAVER),
                )
                in_a = (cx + uxc * s0 + rxc * t_in, cz + uzc * s0 + rzc * t_in)
                in_b = (cx + uxc * s1 + rxc * t_in, cz + uzc * s1 + rzc * t_in)
                if side > 0.0:
                    _emit_curb_wall(ob, "taipei_curb", in_a, in_b, y_apron_at(*in_a) - 0.008, y_sw_at(*in_a), y_apron_at(*in_b) - 0.008, y_sw_at(*in_b))
                else:
                    _emit_curb_wall(ob, "taipei_curb", in_b, in_a, y_apron_at(*in_b) - 0.008, y_sw_at(*in_b), y_apron_at(*in_a) - 0.008, y_sw_at(*in_a))

    # Spatial index of hw_class >= 3 surface segments (for dual-carriageway & crossing sidewalk suppression)
    # and surface road endpoints (for smooth viaduct transition ramps).
    seg_cell = 0.35
    major_seg_grid: dict[tuple[int, int], list[tuple[int, float, float, float, float, float, int, bool]]] = {}
    surf_end_cells: set[tuple[int, int]] = set()
    end_cell = 0.12
    for rid, rw in enumerate(roads):
        if rw.is_tunnel or rw.hw_class > 6 or len(rw.pts_xz) < 2:
            continue
        is_elev = rw.layer > 0 or (rw.flags & 1) != 0
        if is_elev:
            continue
        for ep in (rw.pts_xz[0], rw.pts_xz[-1]):
            surf_end_cells.add((int(math.floor(ep[0] / end_cell)), int(math.floor(ep[1] / end_cell))))
        if rw.hw_class < 3:
            continue
        hw = max(0.035, (rw.width_m * 0.5) / 100.0)
        oneway = (rw.flags & 2) != 0
        for i in range(len(rw.pts_xz) - 1):
            ax, az = rw.pts_xz[i]
            bx, bz = rw.pts_xz[i + 1]
            dx, dz = bx - ax, bz - az
            slen = math.hypot(dx, dz)
            if slen < 0.02:
                continue
            mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
            rec = (rid, mx, mz, dx / slen, dz / slen, hw, rw.hw_class, oneway)
            for gz in range(int(math.floor((min(az, bz) - hw - 0.12) / seg_cell)), int(math.floor((max(az, bz) + hw + 0.12) / seg_cell)) + 1):
                for gx in range(int(math.floor((min(ax, bx) - hw - 0.12) / seg_cell)), int(math.floor((max(ax, bx) + hw + 0.12) / seg_cell)) + 1):
                    major_seg_grid.setdefault((gx, gz), []).append(rec)

    def touches_surface(pt: tuple[float, float]) -> bool:
        gx, gz = int(math.floor(pt[0] / end_cell)), int(math.floor(pt[1] / end_cell))
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                if (gx + dx, gz + dz) in surf_end_cells:
                    return True
        return False

    def suppress_sidewalk_at(rid: int, mx: float, mz: float, ux: float, uz: float, hw: float, hw_cls: int, oneway: bool) -> bool:
        gx, gz = int(math.floor(mx / seg_cell)), int(math.floor(mz / seg_cell))
        for orid, omx, omz, oux, ouz, ohw, ocls, oow in major_seg_grid.get((gx, gz), ()):
            if orid == rid:
                continue
            d = math.hypot(mx - omx, mz - omz)
            dotp = abs(ux * oux + uz * ouz)
            # Suppress inner sidewalk between parallel split one-way dual carriageways
            if oneway and oow and dotp > 0.70 and d < hw + ohw + 0.09:
                return True
            # Suppress sidewalk slicing across a higher-or-equal-class crossing street
            if ocls >= hw_cls and dotp < 0.65 and d < ohw + 0.015:
                return True
        return False

    # 2. Emit ALL hw_class 0..6 surface roads + elevated viaducts (layer >= 1 / bridge=yes)
    viaduct_piers: list[tuple[float, float, float, float]] = []

    for rid, rw in enumerate(roads):
        if rw.is_tunnel or rw.hw_class > 6 or len(rw.pts_xz) < 2:
            continue
        is_elev = rw.layer > 0 or (rw.flags & 1) != 0
        eps = eps_map[rw.hw_class]
        max_seg = max_seg_map[rw.hw_class]
        min_hw = 0.035 if rw.hw_class >= 2 else 0.025
        hw = max(min_hw, (rw.width_m * 0.5) / 100.0)
        oneway = (rw.flags & 2) != 0
        mat_road = _choose_road_mat(rw)
        sw_w = 0.032 if rw.hw_class >= 4 else (0.024 if rw.hw_class == 3 else 0.018)
        want_sw = (not is_elev) and (
            (rw.hw_class >= 4) or (profile == "full" and rw.hw_class in (2, 3)) or (profile == "showcase" and rw.hw_class == 3)
        )
        want_curb = (not is_elev) and (rw.hw_class >= 4 or (profile == "full" and rw.hw_class == 3))
        want_median = (not is_elev) and (not oneway) and ((rw.flags & 4) != 0) and hw >= 0.085

        raw_pts = _clean_polyline(_split_long_segs(_simplify_poly(rw.pts_xz, eps), max_seg))
        if len(raw_pts) < 2:
            continue

        if is_elev:
            # Elevated expressway / viaduct / bridge box-girder + smooth ramps + piers
            ramp_start = touches_surface(raw_pts[0])
            ramp_end = touches_surface(raw_pts[-1])
            target_off = max(1, rw.layer) * 0.065
            ramp_len = 0.35

            # Split around hand-crafted river bridges so hero spans are never double-drawn
            chains: list[list[tuple[float, float]]] = []
            cur_c: list[tuple[float, float]] = []
            for i in range(len(raw_pts) - 1):
                ax, az = raw_pts[i]
                bx, bz = raw_pts[i + 1]
                mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
                if is_excluded_by_bridge(mx, mz, extra_pad=0.08):
                    if len(cur_c) >= 2:
                        chains.append(cur_c)
                    cur_c = []
                else:
                    if not cur_c:
                        cur_c = [(ax, az), (bx, bz)]
                    else:
                        cur_c.append((bx, bz))
            if len(cur_c) >= 2:
                chains.append(cur_c)

            for pts in chains:
                n = len(pts)
                if n < 2:
                    continue
                s_cum = [0.0]
                for i in range(n - 1):
                    s_cum.append(s_cum[-1] + math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]))
                tot_len = s_cum[-1]
                if tot_len < 0.03:
                    continue
                deck_offs: list[float] = []
                for s in s_cum:
                    f = 1.0
                    if ramp_start and s < ramp_len:
                        t = s / ramp_len
                        f = min(f, t * t * (3.0 - 2.0 * t))
                    if ramp_end and (tot_len - s) < ramp_len:
                        t = (tot_len - s) / ramp_len
                        f = min(f, t * t * (3.0 - 2.0 * t))
                    deck_offs.append(ROAD_LIFT + (target_off - ROAD_LIFT) * f)

                left_pts, right_pts = _compute_miter_offsets(pts, -hw, hw)
                y_l = [mesh_y(pts[i][0], pts[i][1]) + deck_offs[i] for i in range(n)]
                y_r = list(y_l)
                _emit_miter_ribbon(ob, mat_road, left_pts, right_pts, y_l, y_r, s_cum, UV_MIN, UV_MAX, UV_ROAD_V)
                # Underside box-girder soffit
                y_lb = [y - 0.015 for y in y_l]
                y_rb = [y - 0.015 for y in y_r]
                _emit_miter_ribbon(ob, "taipei_bridge_deck", left_pts, right_pts, y_lb, y_rb, s_cum, 0.0, 1.0, 2.0, flip_down=True)
                # Side concrete fascias & Jersey barriers
                for i in range(n - 1):
                    _emit_curb_wall(ob, "taipei_curb", right_pts[i], right_pts[i + 1], y_rb[i], y_r[i] + 0.009, y_rb[i + 1], y_r[i + 1] + 0.009)
                    _emit_curb_wall(ob, "taipei_curb", left_pts[i + 1], left_pts[i], y_lb[i + 1], y_l[i + 1] + 0.009, y_lb[i], y_l[i] + 0.009)

                # Collect TLAS/BLAS pier placements along elevated span
                next_p = pier_spacing * 0.5
                for i in range(n - 1):
                    seg_s0, seg_s1 = s_cum[i], s_cum[i + 1]
                    if seg_s1 <= seg_s0 + 1e-5:
                        continue
                    ax, az = pts[i]
                    bx, bz = pts[i + 1]
                    dx, dz = bx - ax, bz - az
                    slen = seg_s1 - seg_s0
                    rx, rz = -dz / slen, dx / slen
                    rot_y = math.degrees(math.atan2(-rz, rx))
                    while next_p <= seg_s1:
                        t = (next_p - seg_s0) / slen
                        px = ax + dx * t
                        pz = az + dz * t
                        doff = deck_offs[i] + (deck_offs[i + 1] - deck_offs[i]) * t
                        if doff >= 0.032 and not _near_river(px, pz, pad=0.05):
                            viaduct_piers.append((px, mesh_y(px, pz) + doff - 0.015, pz, rot_y))
                        next_p += pier_spacing
            continue

        # Surface road: exact circle-clipping at upgraded intersections (zero gaps!)
        chains = _clip_polyline_outside_aprons(raw_pts, apron_grid, grid_cell, xw_approach_len)
        lift = ROAD_LIFT + CLS_LIFT.get(rw.hw_class, 0.0)
        max_tilt = 0.12 * (2.0 * hw)

        for pts in chains:
            pts = _clean_polyline(pts, min_step=0.010)
            n = len(pts)
            if n < 2:
                continue
            s_cum = [0.0]
            for i in range(n - 1):
                s_cum.append(s_cum[-1] + math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]))
            if s_cum[-1] < 0.02:
                continue

            left_pts, right_pts = _compute_miter_offsets(pts, -hw, hw)
            y_l: list[float] = []
            y_r: list[float] = []
            for i in range(n):
                yc = mesh_y(pts[i][0], pts[i][1]) + lift
                yl_raw = mesh_y(left_pts[i][0], left_pts[i][1]) + lift
                yr_raw = mesh_y(right_pts[i][0], right_pts[i][1]) + lift
                yl_c = max(yc - max_tilt, min(yc + max_tilt, yl_raw))
                yr_c = max(yc - max_tilt, min(yc + max_tilt, yr_raw))
                # Never dip below sampled terrain edge
                y_l.append(max(yl_c, yl_raw))
                y_r.append(max(yr_c, yr_raw))

            # Carriageway ribbon (skip segments deep inside major rivers)
            for i in range(n - 1):
                mx = 0.5 * (pts[i][0] + pts[i + 1][0])
                mz = 0.5 * (pts[i][1] + pts[i + 1][1])
                if _near_river(mx, mz, pad=0.08):
                    continue
                p0 = (left_pts[i][0], y_l[i], left_pts[i][1])
                p1 = (right_pts[i][0], y_r[i], right_pts[i][1])
                p2 = (right_pts[i + 1][0], y_r[i + 1], right_pts[i + 1][1])
                p3 = (left_pts[i + 1][0], y_l[i + 1], left_pts[i + 1][1])
                v0 = s_cum[i] * UV_ROAD_V
                v1 = s_cum[i + 1] * UV_ROAD_V
                ob.add_quad(mat_road, p0, p1, p2, p3, (UV_MIN, v0), (UV_MAX, v0), (UV_MAX, v1), (UV_MIN, v1))

            # Motorway concrete Jersey side barriers
            if rw.hw_class == 6:
                for i in range(n - 1):
                    mx = 0.5 * (pts[i][0] + pts[i + 1][0])
                    mz = 0.5 * (pts[i][1] + pts[i + 1][1])
                    if _near_river(mx, mz, pad=0.08):
                        continue
                    _emit_curb_wall(ob, "taipei_curb", right_pts[i], right_pts[i + 1], y_r[i] - 0.008, y_r[i] + 0.009, y_r[i + 1] - 0.008, y_r[i + 1] + 0.009)
                    _emit_curb_wall(ob, "taipei_curb", left_pts[i + 1], left_pts[i], y_l[i + 1] - 0.008, y_l[i + 1] + 0.009, y_l[i] - 0.008, y_l[i] + 0.009)
                continue

            # Mitered sidewalks with dual-carriageway & crossing suppression
            if want_sw:
                sw_lo, sw_lo_out = _compute_miter_offsets(pts, -hw, -(hw + sw_w))
                sw_ro, sw_ro_out = _compute_miter_offsets(pts, hw, hw + sw_w)
                for i in range(n - 1):
                    dx = pts[i + 1][0] - pts[i][0]
                    dz = pts[i + 1][1] - pts[i][1]
                    slen = math.hypot(dx, dz)
                    if slen < 0.02:
                        continue
                    ux, uz = dx / slen, dz / slen
                    mx = 0.5 * (pts[i][0] + pts[i + 1][0])
                    mz = 0.5 * (pts[i][1] + pts[i + 1][1])
                    if _near_river(mx, mz, pad=0.08):
                        continue
                    v0, v1 = s_cum[i] * UV_PAVER, s_cum[i + 1] * UV_PAVER
                    # Right sidewalk (+r)
                    rmx = 0.5 * (sw_ro[i][0] + sw_ro[i + 1][0])
                    rmz = 0.5 * (sw_ro[i][1] + sw_ro[i + 1][1])
                    if not suppress_sidewalk_at(rid, rmx, rmz, ux, uz, hw, rw.hw_class, oneway):
                        ob.add_quad(
                            "taipei_sidewalk",
                            (sw_ro[i][0], y_r[i] + curb_h, sw_ro[i][1]),
                            (sw_ro_out[i][0], y_r[i] + curb_h, sw_ro_out[i][1]),
                            (sw_ro_out[i + 1][0], y_r[i + 1] + curb_h, sw_ro_out[i + 1][1]),
                            (sw_ro[i + 1][0], y_r[i + 1] + curb_h, sw_ro[i + 1][1]),
                            (hw * UV_PAVER, v0), ((hw + sw_w) * UV_PAVER, v0),
                            ((hw + sw_w) * UV_PAVER, v1), (hw * UV_PAVER, v1),
                        )
                        if want_curb:
                            _emit_curb_wall(ob, "taipei_curb", sw_ro[i], sw_ro[i + 1], y_r[i] - 0.008, y_r[i] + curb_h, y_r[i + 1] - 0.008, y_r[i + 1] + curb_h)
                    # Left sidewalk (-r)
                    lmx = 0.5 * (sw_lo[i][0] + sw_lo[i + 1][0])
                    lmz = 0.5 * (sw_lo[i][1] + sw_lo[i + 1][1])
                    if not suppress_sidewalk_at(rid, lmx, lmz, ux, uz, hw, rw.hw_class, oneway):
                        ob.add_quad(
                            "taipei_sidewalk",
                            (sw_lo_out[i][0], y_l[i] + curb_h, sw_lo_out[i][1]),
                            (sw_lo[i][0], y_l[i] + curb_h, sw_lo[i][1]),
                            (sw_lo[i + 1][0], y_l[i + 1] + curb_h, sw_lo[i + 1][1]),
                            (sw_lo_out[i + 1][0], y_l[i + 1] + curb_h, sw_lo_out[i + 1][1]),
                            (-(hw + sw_w) * UV_PAVER, v0), (-hw * UV_PAVER, v0),
                            (-hw * UV_PAVER, v1), (-(hw + sw_w) * UV_PAVER, v1),
                        )
                        if want_curb:
                            _emit_curb_wall(ob, "taipei_curb", sw_lo[i + 1], sw_lo[i], y_l[i + 1] - 0.008, y_l[i + 1] + curb_h, y_l[i] - 0.008, y_l[i] + curb_h)

            # Raised concrete median curb only on wide undivided boulevards
            if want_median:
                ml_pts, mr_pts = _compute_miter_offsets(pts, -0.009, 0.009)
                ym = [0.5 * (y_l[i] + y_r[i]) + curb_h for i in range(n)]
                _emit_miter_ribbon(ob, "taipei_curb", ml_pts, mr_pts, ym, ym, s_cum, 0.0, 1.0, UV_CURB)

    tris = ob.write(
        out_dir / "roads_3d.obj",
        f"Taipei City generic 3D road network hw 0..6 + viaducts ({profile}) + {len(aprons)} sloped intersections — © OpenStreetMap contributors",
    )
    return tris, aprons, viaduct_piers
