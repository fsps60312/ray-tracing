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
    oneway_dir: int = 0  # 0=two-way, +1=outgoing from center, -1=incoming toward center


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
        has_out = any(a.oneway and a.oneway_dir > 0 for a in cl)
        has_in = any(a.oneway and a.oneway_dir < 0 for a in cl)
        if len(cl) >= 2 and oneway_cnt >= 2 and has_out and has_in:
            width_m = min(38.0, sum(a.width_m for a in cl[:2]) + 3.0)
            has_median = True
            oneway = False
            oneway_dir = 0
        elif oneway_cnt == len(cl) and (has_out != has_in):
            width_m = max(a.width_m for a in cl)
            has_median = any(a.has_median for a in cl) or width_m >= 22.0
            oneway = True
            oneway_dir = 1 if has_out else -1
        else:
            width_m = max(a.width_m for a in cl)
            has_median = any(a.has_median for a in cl) or width_m >= 22.0
            oneway = False
            oneway_dir = 0
        best_poly = max((a.polyline_pts for a in cl), key=len, default=[])
        merged.append(RoadArm(
            angle_rad=ang,
            dir_xz=(ux, uz),
            width_m=width_m,
            hw_class=max_cls,
            has_median=has_median,
            oneway=oneway,
            polyline_pts=best_poly,
            oneway_dir=oneway_dir,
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
    """Extract canonical merged surface intersections using exact OSM shared node IDs when available."""
    cell = 0.05
    buckets: dict[tuple[int, int, int], list[RoadArm]] = {}
    pts_sum: dict[tuple[int, int, int], list[float]] = {}
    key_adj: dict[tuple[int, int, int], set[tuple[int, int, int]]] = {}

    def add_arm(
        key: tuple[int, int, int],
        x: float,
        z: float,
        dx: float,
        dz: float,
        rw: RoadWay,
        tail_pts: list[tuple[float, float]],
        ow_dir: int,
    ) -> None:
        elen = math.hypot(dx, dz)
        if elen < 0.03:
            return
        ang = math.atan2(dz, dx)
        buckets.setdefault(key, []).append(RoadArm(
            angle_rad=ang,
            dir_xz=(dx / elen, dz / elen),
            width_m=rw.width_m,
            hw_class=rw.hw_class,
            has_median=(rw.flags & 4) != 0,
            oneway=(rw.flags & 2) != 0,
            polyline_pts=tail_pts,
            oneway_dir=ow_dir,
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
        has_nids = len(rw.node_ids) == n
        is_ow = (rw.flags & 2) != 0
        v_keys: list[tuple[int, int, int]] = []
        for i in range(n):
            x, z = pts[i]
            if has_nids:
                key = (1, rw.node_ids[i], 0)
            else:
                key = (0, int(round(x / cell)), int(round(z / cell)))
            v_keys.append(key)
            if i + 1 < n:
                nx, nz = pts[i + 1]
                tx, tz = nx, nz
                for j in range(i + 1, min(n, i + 4)):
                    tx, tz = pts[j]
                    if math.hypot(tx - x, tz - z) >= 0.14:
                        break
                add_arm(key, x, z, tx - x, tz - z, rw, pts[i : min(n, i + 12)], 1 if is_ow else 0)
            if i > 0:
                px, pz = pts[i - 1]
                tx, tz = px, pz
                for j in range(i - 1, max(-1, i - 4), -1):
                    tx, tz = pts[j]
                    if math.hypot(tx - x, tz - z) >= 0.14:
                        break
                add_arm(key, x, z, tx - x, tz - z, rw, list(reversed(pts[max(0, i - 11) : i + 1])), -1 if is_ow else 0)
        # Track short direct road links (<= 34 m) so dual-carriageway box nodes merge ONLY if connected
        for i in range(n - 1):
            if math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]) <= 0.34:
                ka, kb = v_keys[i], v_keys[i + 1]
                if ka != kb:
                    key_adj.setdefault(ka, set()).add(kb)
                    key_adj.setdefault(kb, set()).add(ka)

    raw_junc: list[tuple[float, float, float, list[RoadArm], tuple[int, int, int]]] = []
    for key, arms in buckets.items():
        if len(arms) < 2:
            continue
        clustered = _cluster_arms(arms, merge_deg=26.0)
        if not _is_true_junction(clustered):
            continue
        sx, sz, sc = pts_sum[key]
        cx, cz = sx / sc, sz / sc
        score = sum(a.hw_class * 10.0 + a.width_m for a in clustered)
        raw_junc.append((score, cx, cz, clustered, key))

    raw_junc.sort(key=lambda t: t[0], reverse=True)

    merge_r_conn = 0.32
    merge_r_close = 0.14
    grid_r = 0.40
    spatial: dict[tuple[int, int], list[int]] = {}
    groups: list[tuple[float, float, float, list[RoadArm], set[tuple[int, int, int]]]] = []
    for score, cx, cz, arms, k_id in raw_junc:
        gx, gz = int(math.floor(cx / grid_r)), int(math.floor(cz / grid_r))
        hit_idx = -1
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for idx in spatial.get((gx + dx, gz + dz), ()):
                    _, ox, oz, _, ok_set = groups[idx]
                    d = math.hypot(cx - ox, cz - oz)
                    connected = any(k_id in key_adj.get(ok, ()) for ok in ok_set)
                    if (connected and d <= merge_r_conn) or d <= merge_r_close:
                        hit_idx = idx
                        break
                if hit_idx >= 0:
                    break
            if hit_idx >= 0:
                break
        if hit_idx >= 0:
            oscore, ox, oz, oarms, ok_set = groups[hit_idx]
            w0, w1 = max(oscore, 1.0), max(score, 1.0)
            ncx = (ox * w0 + cx * w1) / (w0 + w1)
            ncz = (oz * w0 + cz * w1) / (w0 + w1)
            ok_set.add(k_id)
            groups[hit_idx] = (oscore + score * 0.25, ncx, ncz, oarms + arms, ok_set)
        else:
            groups.append((score, cx, cz, list(arms), {k_id}))
            spatial.setdefault((gx, gz), []).append(len(groups) - 1)

    out: list[Intersection] = []
    for _, cx, cz, all_arms, _ in groups:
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

    # 1. Resolve canonical intersection records at exact terrain height (ZERO 3D surface discs!).
    # Surface roads, sidewalks, curbs, crosswalks & lane markings are synthesized directly into
    # the terrain texture by the 2-level RTG1 detail rasterizer (zero floating seam/overlap bugs!).
    aprons: list[IntersectionApron] = []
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
        y_center = mesh_y(cx, cz)
        aprons.append(IntersectionApron(j, cx, cz, apron_r, max_hw, y_center, y_center, 0.0))

    # Surface road endpoints (for smooth viaduct layer 1 -> 0 transition ramps).
    surf_end_cells: set[tuple[int, int]] = set()
    end_cell = 0.12
    for rw in roads:
        if rw.is_tunnel or rw.hw_class > 6 or len(rw.pts_xz) < 2:
            continue
        is_elev = rw.layer > 0 or (rw.flags & 1) != 0
        if is_elev:
            continue
        for ep in (rw.pts_xz[0], rw.pts_xz[-1]):
            surf_end_cells.add((int(math.floor(ep[0] / end_cell)), int(math.floor(ep[1] / end_cell))))

    def touches_surface(pt: tuple[float, float]) -> bool:
        gx, gz = int(math.floor(pt[0] / end_cell)), int(math.floor(pt[1] / end_cell))
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                if (gx + dx, gz + dz) in surf_end_cells:
                    return True
        return False

    # 2. Emit ONLY elevated expressways, viaducts & bridges (layer >= 1 / bridge=yes) as 3D meshes.
    viaduct_piers: list[tuple[float, float, float, float]] = []

    for rid, rw in enumerate(roads):
        if rw.is_tunnel or rw.hw_class > 6 or len(rw.pts_xz) < 2:
            continue
        is_elev = rw.layer > 0 or (rw.flags & 1) != 0
        if not is_elev:
            continue
        eps = eps_map[rw.hw_class]
        max_seg = max_seg_map[rw.hw_class]
        min_hw = 0.035 if rw.hw_class >= 2 else 0.025
        hw = max(min_hw, (rw.width_m * 0.5) / 100.0)
        mat_road = _choose_road_mat(rw)

        raw_pts = _clean_polyline(_split_long_segs(_simplify_poly(rw.pts_xz, eps), max_seg))
        if len(raw_pts) < 2:
            continue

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
                deck_offs.append(0.002 + (target_off - 0.002) * f)

            left_pts, right_pts = _compute_miter_offsets(pts, -hw, hw)
            y_l = [mesh_y(pts[i][0], pts[i][1]) + deck_offs[i] for i in range(n)]
            y_r = list(y_l)
            _emit_miter_ribbon(ob, mat_road, left_pts, right_pts, y_l, y_r, s_cum, UV_MIN, UV_MAX, UV_ROAD_V)
            y_lb = [y - 0.015 for y in y_l]
            y_rb = [y - 0.015 for y in y_r]
            _emit_miter_ribbon(ob, "taipei_bridge_deck", left_pts, right_pts, y_lb, y_rb, s_cum, 0.0, 1.0, 2.0, flip_down=True)
            for i in range(n - 1):
                _emit_curb_wall(ob, "taipei_curb", right_pts[i], right_pts[i + 1], y_rb[i], y_r[i] + 0.009, y_rb[i + 1], y_r[i + 1] + 0.009)
                _emit_curb_wall(ob, "taipei_curb", left_pts[i + 1], left_pts[i], y_lb[i + 1], y_l[i + 1] + 0.009, y_lb[i], y_l[i] + 0.009)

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

    # Elevated viaducts are synthesized on the fly via elevated_structures.scene + proc_mesh.cpp.
    del ob, out_dir, profile
    return 0, aprons, viaduct_piers
