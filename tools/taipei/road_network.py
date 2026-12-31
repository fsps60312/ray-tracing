"""Generic OSM surface-street topology graph & city-wide 3D arterial road builder.

Zero external dependencies. Works identically for ANY city/district OSM road dataset:
  - Extracts real intersections with true OSM compass-angle RoadArms
  - Merges split dual-carriageway crossings cleanly
  - Emits terrain-hugging meter-tiled 3D arterial carriageways, curbs, sidewalks,
    medians, lane dashes, and intersection crosswalks into `roads_3d.obj`.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import math
import pathlib

from .geometry import ObjBuilder
from .loaders import MAJOR_RIVER_CHANNELS, RoadWay

# World-space UV tile scales (1.0 unit = 100 m)
UV_ASPHALT = 22.2   # 4.5 m tile
UV_PAVER = 41.7     # 2.4 m tile (30 cm sidewalk pavers)
UV_CURB = 31.2      # 3.2 m tile (80 cm granite curb stones)

CURB_H = 0.0020     # 20 cm raised curb
MARK_LIFT = 0.0005  # 5 cm marking lift above asphalt
SKIRT_DROP = 0.030  # 3.0 m terrain foundation skirt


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


def _ang_diff(a: float, b: float) -> float:
    d = abs(a - b) % (2.0 * math.pi)
    return min(d, 2.0 * math.pi - d)


def _cluster_arms(raw_arms: list[RoadArm], merge_deg: float = 28.0) -> list[RoadArm]:
    """Merge near-collinear outgoing road directions (e.g., divided dual carriageways)."""
    if not raw_arms:
        return []
    merge_rad = math.radians(merge_deg)
    # Sort descending by importance so primary arms anchor clusters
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
        # Weighted circular mean direction
        sx = sum(math.cos(a.angle_rad) * (a.hw_class + 1) for a in cl)
        sz = sum(math.sin(a.angle_rad) * (a.hw_class + 1) for a in cl)
        ang = math.atan2(sz, sx)
        ux, uz = math.cos(ang), math.sin(ang)
        max_cls = max(a.hw_class for a in cl)
        # Divided carriageways combine width slightly when two parallel oneway ways merge
        oneway_cnt = sum(1 for a in cl if a.oneway)
        if len(cl) >= 2 and oneway_cnt >= 2:
            width_m = min(38.0, sum(a.width_m for a in cl[:2]) + 3.0)
            has_median = True
            oneway = False
        else:
            width_m = max(a.width_m for a in cl)
            has_median = any(a.has_median for a in cl) or width_m >= 22.0
            oneway = all(a.oneway for a in cl)
        # Keep the longest representative polyline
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
    """Extract canonical merged intersections from raw OSM road polylines."""
    # Spatial hash at 5 m (0.05 unit) resolution
    cell = 0.05
    buckets: dict[tuple[int, int], list[RoadArm]] = {}
    pts_sum: dict[tuple[int, int], list[float]] = {}

    def add_arm(kx: int, kz: int, x: float, z: float, dx: float, dz: float, rw: RoadWay, tail_pts: list[tuple[float, float]]) -> None:
        elen = math.hypot(dx, dz)
        if elen < 0.03:  # ignore stub < 3 m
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
        if rw.hw_class < min_hw_class or rw.hw_class >= 6 or (rw.flags & 1) != 0:
            continue
        pts = rw.pts_xz
        n = len(pts)
        for i in range(n):
            x, z = pts[i]
            kx = int(round(x / cell))
            kz = int(round(z / cell))
            if i + 1 < n:
                nx, nz = pts[i + 1]
                # Look ahead up to ~18 m for a stable direction vector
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

    # Step 1: Identify raw junction buckets
    raw_junc: list[tuple[float, float, float, list[RoadArm]]] = []
    for key, arms in buckets.items():
        if len(arms) < 2:
            continue
        # Pool arms from direct 1-cell neighbors only if key itself looks busy
        clustered = _cluster_arms(arms, merge_deg=26.0)
        if not _is_true_junction(clustered):
            continue
        sx, sz, sc = pts_sum[key]
        cx, cz = sx / sc, sz / sc
        score = sum(a.hw_class * 10.0 + a.width_m for a in clustered)
        raw_junc.append((score, cx, cz, clustered))

    raw_junc.sort(key=lambda t: t[0], reverse=True)

    # Step 2: Merge dual-carriageway sibling nodes within 34 m (0.34 world units)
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
            # Prefer major junctions near target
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


def _emit_road_strip(
    ob: ObjBuilder,
    mat: str,
    ax: float,
    az: float,
    bx: float,
    bz: float,
    ya: float,
    yb: float,
    ux_n: float,
    uz_n: float,
    s0: float,
    s1: float,
    uv_scale: float,
    s_dist: float,
    seg_len: float,
) -> None:
    p0 = (ax + ux_n * s0, ya, az + uz_n * s0)
    p1 = (ax + ux_n * s1, ya, az + uz_n * s1)
    p2 = (bx + ux_n * s1, yb, bz + uz_n * s1)
    p3 = (bx + ux_n * s0, yb, bz + uz_n * s0)
    u0 = s0 * uv_scale
    u1 = s1 * uv_scale
    v0 = s_dist * uv_scale
    v1 = (s_dist + seg_len) * uv_scale
    ob.add_quad(mat, p0, p1, p2, p3, (u0, v0), (u1, v0), (u1, v1), (u0, v1), (0, 1, 0))


def build_city_arterial_roads_obj(
    out_dir: pathlib.Path,
    roads: list[RoadWay],
    intersections: list[Intersection],
    hero_clear_zones: list[tuple[float, float, float]],
    mesh_y,
    profile: str,
) -> int:
    """Emit terrain-hugging 3D arterial roads + arterial crosswalks across all 12 districts."""
    ob = ObjBuilder("taipei_city.mtl", xz_decimals=3, y_decimals=4)
    min_cls = 4 if profile == "showcase" else 3
    eps = 0.14 if profile == "showcase" else 0.10
    max_seg = 1.00 if profile == "showcase" else 0.70
    road_lift = 0.0085
    # Slight class-based elevation stagger avoids z-fighting when two arterials overlap outside hero zones
    cls_lift = {3: 0.0000, 4: 0.0006, 5: 0.0012}

    def in_hero_zone(x: float, z: float) -> bool:
        for hx, hz, hr in hero_clear_zones:
            if math.hypot(x - hx, z - hz) < hr:
                return True
        return False

    for rw in roads:
        if rw.hw_class < min_cls or rw.hw_class >= 6 or (rw.flags & 1) != 0:
            continue
        if len(rw.pts_xz) < 2:
            continue
        pts = _split_long_segs(_simplify_poly(rw.pts_xz, eps), max_seg)
        hw = max(0.045, (rw.width_m * 0.5) / 100.0)
        sw_w = 0.036 if rw.hw_class >= 4 else 0.026
        lift = road_lift + cls_lift.get(rw.hw_class, 0.0)
        s_dist = 0.0

        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            seg_len = math.hypot(dx, dz)
            if seg_len < 0.02:
                continue
            mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
            if _near_river(mx, mz, pad=0.10) or in_hero_zone(mx, mz):
                s_dist += seg_len
                continue
            ux_n, uz_n = -dz / seg_len, dx / seg_len
            ya = mesh_y(ax, az) + lift
            yb = mesh_y(bx, bz) + lift

            # Asphalt carriageway
            _emit_road_strip(ob, "taipei_asphalt", ax, az, bx, bz, ya, yb, ux_n, uz_n, -hw, hw, UV_ASPHALT, s_dist, seg_len)

            # Raised sidewalks on primary/trunk boulevards (full profile also adds secondary)
            if rw.hw_class >= 4 or (profile == "full" and rw.hw_class == 3):
                _emit_road_strip(ob, "taipei_sidewalk", ax, az, bx, bz, ya + CURB_H, yb + CURB_H, ux_n, uz_n, hw, hw + sw_w, UV_PAVER, s_dist, seg_len)
                _emit_road_strip(ob, "taipei_sidewalk", ax, az, bx, bz, ya + CURB_H, yb + CURB_H, ux_n, uz_n, -hw - sw_w, -hw, UV_PAVER, s_dist, seg_len)
                # Subtle granite curb skirts
                if profile == "full" or rw.hw_class >= 4:
                    p0 = (ax + ux_n * hw, ya - 0.008, az + uz_n * hw)
                    p1 = (bx + ux_n * hw, yb - 0.008, bz + uz_n * hw)
                    p2 = (bx + ux_n * hw, yb + CURB_H, bz + uz_n * hw)
                    p3 = (ax + ux_n * hw, ya + CURB_H, az + uz_n * hw)
                    ob.add_quad("taipei_curb", p0, p1, p2, p3)
                    q0 = (ax - ux_n * hw, ya + CURB_H, az - uz_n * hw)
                    q1 = (bx - ux_n * hw, yb + CURB_H, bz - uz_n * hw)
                    q2 = (bx - ux_n * hw, yb - 0.008, bz - uz_n * hw)
                    q3 = (ax - ux_n * hw, ya - 0.008, az - uz_n * hw)
                    ob.add_quad("taipei_curb", q0, q1, q2, q3)

            # Centerline / raised median curb
            if (rw.flags & 4) != 0 and hw >= 0.085:
                _emit_road_strip(ob, "taipei_curb", ax, az, bx, bz, ya + CURB_H, yb + CURB_H, ux_n, uz_n, -0.009, 0.009, UV_CURB, s_dist, seg_len)
            elif (rw.flags & 2) == 0:
                _emit_road_strip(ob, "taipei_road_yellow", ax, az, bx, bz, ya + MARK_LIFT, yb + MARK_LIFT, ux_n, uz_n, -0.0020, 0.0020, 1.0, s_dist, seg_len)

            # Dashed lane dividers on wide boulevards
            if hw >= 0.070 and seg_len >= 0.14:
                lane_off = hw * 0.50
                for side in (-1.0, 1.0):
                    lo = side * lane_off
                    _emit_road_strip(ob, "taipei_road_white", ax + dx * 0.25, az + dz * 0.25, ax + dx * 0.72, az + dz * 0.72,
                                     ya + (yb - ya) * 0.25 + MARK_LIFT, ya + (yb - ya) * 0.72 + MARK_LIFT,
                                     ux_n, uz_n, lo - 0.0009, lo + 0.0009, 1.0, s_dist, seg_len * 0.47)
            s_dist += seg_len

    # Lightweight city-wide emerald-green crosswalk pads + white zebra bars at major intersections
    max_xwalks = 100 if profile == "showcase" else 240
    added = 0
    for j in intersections:
        if added >= max_xwalks:
            break
        cx, cz = j.center_xz
        if _near_river(cx, cz, pad=0.12) or in_hero_zone(cx, cz):
            continue
        if max(a.hw_class for a in j.arms) < 4:
            continue
        cy = mesh_y(cx, cz) + road_lift + 0.0018
        for arm in j.arms:
            if arm.hw_class < 3:
                continue
            ux, uz = arm.dir_xz
            rx, rz = -uz, ux
            hw = max(0.045, (arm.width_m * 0.5) / 100.0)
            d_in = 0.095
            d_out = 0.130
            p0 = (cx + ux * d_in - rx * hw, cy, cz + uz * d_in - rz * hw)
            p1 = (cx + ux * d_in + rx * hw, cy, cz + uz * d_in + rz * hw)
            p2 = (cx + ux * d_out + rx * hw, cy, cz + uz * d_out + rz * hw)
            p3 = (cx + ux * d_out - rx * hw, cy, cz + uz * d_out - rz * hw)
            ob.add_quad("taipei_road_green", p0, p1, p2, p3, (0, 0), (1, 0), (1, 1), (0, 1), (0, 1, 0))
            n_stripes = max(3, min(10, int((hw * 2.0) / 0.018)))
            for si in range(n_stripes):
                ft = -0.84 + 1.68 * ((si + 0.5) / n_stripes)
                sw = 0.0045
                s0 = ft * hw - sw
                s1 = ft * hw + sw
                q0 = (cx + ux * (d_in + 0.003) + rx * s0, cy + 0.0003, cz + uz * (d_in + 0.003) + rz * s0)
                q1 = (cx + ux * (d_in + 0.003) + rx * s1, cy + 0.0003, cz + uz * (d_in + 0.003) + rz * s1)
                q2 = (cx + ux * (d_out - 0.003) + rx * s1, cy + 0.0003, cz + uz * (d_out - 0.003) + rz * s1)
                q3 = (cx + ux * (d_out - 0.003) + rx * s0, cy + 0.0003, cz + uz * (d_out - 0.003) + rz * s0)
                ob.add_quad("taipei_road_white", q0, q1, q2, q3, (0, 0), (1, 0), (1, 1), (0, 1), (0, 1, 0))
        added += 1

    return ob.write(
        out_dir / "roads_3d.obj",
        f"Taipei City generic 3D arterial road network ({profile}) + {added} crosswalk junctions — © OpenStreetMap contributors",
    )
