#!/usr/bin/env python3
"""Generate an exact end-to-end BR01 Taipei Zoo -> BR24 Nangang Exhibition Center
continuous camera checkpoint script (`assets/scenes/taipei_wenhu_line.json`).

Dynamically discovers and chains the real OSM `u_guideway` sweeps from
`build/taipei/elevated_structures.scene` by station proximity (no hardcoded line
numbers), hugs the elevated rails at real front-cab POV (`y_deck + 0.034`) right
through the open-ended 3D glass MRT station halls, bridges the two underground
tunnel sections (Fuzhou Mountain & Songshan/Dazhi) smoothly over terrain/buildings,
and computes a physics-based ATO curve slowdown profile (Menger curvature radius +
2-pass backward braking / forward acceleration kinematic envelope).
"""

from __future__ import annotations

import json
import math
import pathlib
import statistics
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
sys.path.insert(0, str(ROOT))

from tools.taipei.coords import wgs84_to_world_xz  # noqa: E402

ELEV_SCENE = ROOT / "build" / "taipei" / "elevated_structures.scene"
TERRAIN_OBJ = ROOT / "build" / "taipei" / "terrain.obj"
DISTRICTS_DIR = ROOT / "build" / "taipei" / "districts"
OUT_JSON = ROOT / "assets" / "scenes" / "taipei_wenhu_line.json"

STATIONS_WGS84: list[tuple[str, float, float]] = [
    ("BR01 Taipei Zoo", 24.9982, 121.5793),
    ("BR02 Muzha", 24.9983, 121.5731),
    ("BR03 Wanfang Comm", 24.9986, 121.5681),
    ("BR04 Wanfang Hosp", 24.9994, 121.5581),
    ("BR05 Xinhai", 25.0055, 121.5571),
    ("BR06 Linguang", 25.0185, 121.5588),
    ("BR07 Liuzhangli", 25.0238, 121.5531),
    ("BR08 Tech Bldg", 25.0261, 121.5434),
    ("BR09 Daan", 25.0330, 121.5435),
    ("BR10 Zhongxiao Fuxing", 25.0416, 121.5438),
    ("BR11 Nanjing Fuxing", 25.0523, 121.5441),
    ("BR12 Zhongshan JH", 25.0608, 121.5442),
    ("BR13 Songshan Airport", 25.0630, 121.5520),
    ("BR14 Dazhi", 25.0795, 121.5469),
    ("BR15 Jiannan Rd", 25.0849, 121.5556),
    ("BR16 Xihu", 25.0821, 121.5672),
    ("BR17 Gangqian", 25.0800, 121.5751),
    ("BR18 Wende", 25.0785, 121.5847),
    ("BR19 Neihu", 25.0837, 121.5944),
    ("BR20 Dahu Park", 25.0838, 121.6021),
    ("BR21 Huzhou", 25.0727, 121.6072),
    ("BR22 Donghu", 25.0672, 121.6115),
    ("BR23 Nangang Soft Park", 25.0599, 121.6159),
    ("BR24 Nangang Exhib", 25.0553, 121.6175),
]

# Surface alignment waypoints for the Songshan Airport / Keelung River / Dazhi tunnel.
# Endpoints are replaced with exact c2[-1] and c3[0] portal coords during generation.
SONGSHAN_DAZHI_MID_XZ: list[tuple[float, float]] = [
    (32.40, -18.25),
    (35.25, -16.98),
    (36.15, -19.30),
    (34.10, -24.60),
    (31.30, -30.50),
    (30.03, -35.23),
    (31.90, -40.70),
]

RELEVANT_DISTRICTS = ("wenshan", "daan", "xinyi", "songshan", "zhongshan", "neihu", "nangang")

# Real train front-cab eye height above concrete U-guideway deck:
# 3.4 m gives 1.8 m clear headroom under the open-ended glass station hall ribs (5.2 m).
CAB_HEIGHT_ABOVE_DECK = 0.034


def _parse_sweep_pts(line: str) -> list[tuple[float, float, float]]:
    pts_s = line.split(" pts ", 1)[1].strip()
    out: list[tuple[float, float, float]] = []
    for tok in pts_s.split(";"):
        if not tok:
            continue
        x, y, z = tok.split(",")
        out.append((float(x), float(y), float(z)))
    return out


def _min_dist_to_polyline(px: float, pz: float, pts: list[tuple[float, float, float]]) -> float:
    return min(math.hypot(x - px, z - pz) for x, _, z in pts)


def _polyline_len_xz(pts: list[tuple[float, float, float]]) -> float:
    return sum(math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][2] - pts[i][2]) for i in range(len(pts) - 1))


def _discover_corridor(
    all_sweeps: list[list[tuple[float, float, float]]],
    used: set[int],
    corridor_stations_xz: list[tuple[float, float]],
    name: str,
    max_seam: float = 0.45,
    extend_to_portal_xz: tuple[float, float] | None = None,
    trim_start: bool = False,
    trim_end: bool = False,
    start_hint_xz: tuple[float, float] | None = None,
) -> list[tuple[float, float, float]]:
    """Greedily discover and chain elevated `u_guideway` sweeps matching a station sequence."""
    start_xz = corridor_stations_xz[0]
    next_xz = corridor_stations_xz[1] if len(corridor_stations_xz) > 1 else corridor_stations_xz[-1]
    end_xz = extend_to_portal_xz if extend_to_portal_xz is not None else corridor_stations_xz[-1]

    # Pick unused sweep whose endpoint OR interior polyline is nearest start_xz and oriented toward next_xz.
    best_start_idx = -1
    best_start_rev = False
    best_start_score = 1e9
    for idx, pts in enumerate(all_sweeps):
        if idx in used or len(pts) < 2:
            continue
        d_s = math.hypot(pts[0][0] - start_xz[0], pts[0][2] - start_xz[1])
        d_e = math.hypot(pts[-1][0] - start_xz[0], pts[-1][2] - start_xz[1])
        d_poly = _min_dist_to_polyline(start_xz[0], start_xz[1], pts)
        if min(d_s, d_e) <= 1.25:
            for rev, d_ep, near_pt, far_pt in ((False, d_s, pts[0], pts[-1]), (True, d_e, pts[-1], pts[0])):
                d_far = math.hypot(far_pt[0] - next_xz[0], far_pt[2] - next_xz[1])
                d_near = math.hypot(near_pt[0] - next_xz[0], near_pt[2] - next_xz[1])
                # Strongly reject sweeps heading away from the corridor (e.g., depot spurs).
                heading_pen = 0.0 if d_far < d_near + 0.3 else 5.0
                score = d_ep + heading_pen
                if score < best_start_score:
                    best_start_score = score
                    best_start_idx = idx
                    best_start_rev = rev
        elif d_poly <= 1.0:
            # Sweep passes right through the first station from an upstream tunnel portal (e.g. BR15).
            d_far_f = math.hypot(pts[-1][0] - next_xz[0], pts[-1][2] - next_xz[1])
            d_far_r = math.hypot(pts[0][0] - next_xz[0], pts[0][2] - next_xz[1])
            rev = d_far_r < d_far_f
            score = d_poly + 0.8
            if score < best_start_score:
                best_start_score = score
                best_start_idx = idx
                best_start_rev = rev

    if best_start_idx < 0:
        raise RuntimeError(f"[gen_wenhu] Could not find starting u_guideway sweep for {name} near {start_xz}")

    used.add(best_start_idx)
    first_pts = list(all_sweeps[best_start_idx])
    if best_start_rev:
        first_pts.reverse()
    chain = list(first_pts)
    chained_ids = [best_start_idx]

    # Optionally extend backward from chain[0] toward a preceding tunnel portal (e.g. Fuzhou -> BR06).
    if start_hint_xz is not None:
        while True:
            head = chain[0]
            head_to_p = math.hypot(head[0] - start_hint_xz[0], head[2] - start_hint_xz[1])
            best_b = -1
            best_b_rev = False
            best_b_seam = 1e9
            for idx, pts in enumerate(all_sweeps):
                if idx in used or len(pts) < 2:
                    continue
                d0 = math.hypot(pts[0][0] - head[0], pts[0][2] - head[2])
                d1 = math.hypot(pts[-1][0] - head[0], pts[-1][2] - head[2])
                seam = d0 if d0 <= d1 else d1
                rev = d0 < d1  # far end becomes new head
                if seam > max_seam:
                    continue
                far_pt = pts[-1] if rev else pts[0]
                if math.hypot(far_pt[0] - start_hint_xz[0], far_pt[2] - start_hint_xz[1]) < head_to_p:
                    if seam < best_b_seam:
                        best_b_seam = seam
                        best_b = idx
                        best_b_rev = rev
            if best_b < 0:
                break
            used.add(best_b)
            prv = list(all_sweeps[best_b])
            if best_b_rev:
                prv.reverse()
            chain = (prv[:-1] + chain) if best_b_seam < 0.08 else (prv + chain)
            chained_ids.insert(0, best_b)

    def _dist_to_remaining(px: float, pz: float, progress_idx: int) -> float:
        rem = corridor_stations_xz[progress_idx:]
        if extend_to_portal_xz is not None:
            rem = rem + [extend_to_portal_xz]
        return min(math.hypot(sx - px, sz - pz) for sx, sz in rem)

    # Track furthest station reached along corridor.
    st_idx = 0
    while True:
        tail = chain[-1]
        best_s = st_idx
        for si in range(st_idx, len(corridor_stations_xz)):
            d = _min_dist_to_polyline(corridor_stations_xz[si][0], corridor_stations_xz[si][1], chain)
            if d < 0.85 and si >= best_s:
                best_s = si
        st_idx = best_s

        # Only stop early when we reach the target (and no portal extension is requested).
        d_end_tail = math.hypot(tail[0] - end_xz[0], tail[2] - end_xz[1])
        d_end_any = _min_dist_to_polyline(end_xz[0], end_xz[1], chain)
        if extend_to_portal_xz is None:
            if d_end_tail <= 0.45 or (st_idx == len(corridor_stations_xz) - 1 and d_end_any <= 0.45):
                break
        else:
            if d_end_tail <= 0.45:
                break

        target_si = min(st_idx + 1, len(corridor_stations_xz) - 1)
        tx, tz = end_xz if (extend_to_portal_xz is not None and st_idx == len(corridor_stations_xz) - 1) else corridor_stations_xz[target_si]
        tail_to_target = math.hypot(tail[0] - tx, tail[2] - tz)

        best_cand = -1
        best_cand_rev = False
        best_cand_seam = 1e9
        best_cand_key = (1e9, 1e9)
        for idx, pts in enumerate(all_sweeps):
            if idx in used or len(pts) < 2:
                continue
            d0 = math.hypot(pts[0][0] - tail[0], pts[0][2] - tail[2])
            d1 = math.hypot(pts[-1][0] - tail[0], pts[-1][2] - tail[2])
            seam = d0 if d0 <= d1 else d1
            rev = d1 < d0
            if seam > max_seam:
                continue
            far_pt = pts[0] if rev else pts[-1]
            d_far_target = math.hypot(far_pt[0] - tx, far_pt[2] - tz)
            d_far_rem = _dist_to_remaining(far_pt[0], far_pt[2], target_si)
            progress = d_far_target < tail_to_target + 0.65 or _min_dist_to_polyline(tx, tz, pts) < 0.70
            prog_pen = 0.0 if progress else 5.0
            key = (prog_pen + round(seam, 2) * 0.6 + d_far_rem * 0.15, seam)
            if key < best_cand_key:
                best_cand_key = key
                best_cand = idx
                best_cand_rev = rev
                best_cand_seam = seam

        if best_cand < 0:
            break
        if best_cand_key[0] >= 5.0 and (st_idx == len(corridor_stations_xz) - 1 or d_end_any <= 0.90):
            break

        used.add(best_cand)
        nxt = list(all_sweeps[best_cand])
        if best_cand_rev:
            nxt.reverse()
        if best_cand_seam < 0.08:
            chain.extend(nxt[1:])
        else:
            chain.extend(nxt)
        chained_ids.append(best_cand)

    if trim_start:
        d_start_idx = min(range(len(chain)), key=lambda i: math.hypot(chain[i][0] - corridor_stations_xz[0][0], chain[i][2] - corridor_stations_xz[0][1]))
        if d_start_idx > 0 and _polyline_len_xz(chain[: d_start_idx + 1]) < 1.5:
            chain = chain[d_start_idx:]

    if trim_end:
        d_end_idx = min(range(len(chain)), key=lambda i: math.hypot(chain[i][0] - corridor_stations_xz[-1][0], chain[i][2] - corridor_stations_xz[-1][1]))
        if d_end_idx < len(chain) - 1 and math.hypot(chain[d_end_idx][0] - corridor_stations_xz[-1][0], chain[d_end_idx][2] - corridor_stations_xz[-1][1]) <= 0.80:
            chain = chain[: d_end_idx + 1]

    print(
        f"[gen_wenhu] Discovered {name}: {len(chained_ids)} sweeps, {len(chain)} verts, "
        f"len={_polyline_len_xz(chain):.2f} u, start=({chain[0][0]:.2f},{chain[0][2]:.2f}) -> end=({chain[-1][0]:.2f},{chain[-1][2]:.2f})"
    )
    return chain


def _load_stations(lines: list[str]) -> list[tuple[float, float, float]]:
    """Return list of (x, z, roof_top_y) for all 3D elevated station halls."""
    stations: list[tuple[float, float, float]] = []
    for l in lines:
        if l.startswith("station pos "):
            toks = l.split()
            x, y, z, dh = float(toks[2]), float(toks[3]), float(toks[4]), float(toks[6])
            stations.append((x, z, y + dh + 0.072))
    return stations


class SpatialTerrain:
    def __init__(self, obj_path: pathlib.Path, cell: float = 2.0) -> None:
        self.cell = cell
        self.grid: dict[tuple[int, int], list[tuple[float, float, float]]] = {}
        with obj_path.open("r", encoding="utf-8", errors="ignore") as f:
            for line in f:
                if line.startswith("v "):
                    _, xs, ys, zs = line.split()
                    x, y, z = float(xs), float(ys), float(zs)
                    cx, cz = int(math.floor(x / cell)), int(math.floor(z / cell))
                    self.grid.setdefault((cx, cz), []).append((x, y, z))

    def sample_y(self, x: float, z: float) -> float:
        cx, cz = int(math.floor(x / self.cell)), int(math.floor(z / self.cell))
        best_d = 1e9
        best_y = 0.0
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for vx, vy, vz in self.grid.get((cx + dx, cz + dz), ()):
                    d = (vx - x) * (vx - x) + (vz - z) * (vz - z)
                    if d < best_d:
                        best_d = d
                        best_y = vy
        return best_y


def _point_in_poly_2d(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    inside = False
    n = len(poly)
    j = n - 1
    for i in range(n):
        xi, zi = poly[i]
        xj, zj = poly[j]
        if (zi > pz) != (zj > pz):
            x_int = (xj - xi) * (pz - zi) / (zj - zi + 1e-18) + xi
            if px < x_int:
                inside = not inside
        j = i
    return inside


def _pt_seg_dist2_2d(px: float, pz: float, ax: float, az: float, bx: float, bz: float) -> float:
    ex, ez = bx - ax, bz - az
    l2 = ex * ex + ez * ez
    if l2 < 1e-12:
        dx, dz = px - ax, pz - az
        return dx * dx + dz * dz
    t = max(0.0, min(1.0, ((px - ax) * ex + (pz - az) * ez) / l2))
    dx = px - (ax + t * ex)
    dz = pz - (az + t * ez)
    return dx * dx + dz * dz


class SpatialBuildings:
    def __init__(self, districts_dir: pathlib.Path, cell: float = 2.0) -> None:
        self.cell = cell
        self.grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, list[tuple[float, float]]]]] = {}
        self.count = 0
        for name in RELEVANT_DISTRICTS:
            sp = districts_dir / f"{name}.scene"
            if not sp.exists():
                continue
            with sp.open("r", encoding="utf-8", errors="ignore") as f:
                for line in f:
                    if not line.startswith("building "):
                        continue
                    try:
                        y1_pos = line.index(" y1 ") + 4
                        y1_end = line.index(" ", y1_pos)
                        y1 = float(line[y1_pos:y1_end])
                        pts_pos = line.index(" pts ") + 5
                        pts_str = line[pts_pos:].strip()
                    except ValueError:
                        continue
                    minx = minz = 1e9
                    maxx = maxz = -1e9
                    poly: list[tuple[float, float]] = []
                    for tok in pts_str.split(";"):
                        if not tok:
                            continue
                        xs, zs = tok.split(",")
                        x, z = float(xs), float(zs)
                        poly.append((x, z))
                        if x < minx:
                            minx = x
                        if x > maxx:
                            maxx = x
                        if z < minz:
                            minz = z
                        if z > maxz:
                            maxz = z
                    if minx > maxx or len(poly) < 3:
                        continue
                    rec = (minx, minz, maxx, maxz, y1, poly)
                    cx0, cx1 = int(math.floor(minx / cell)), int(math.floor(maxx / cell))
                    cz0, cz1 = int(math.floor(minz / cell)), int(math.floor(maxz / cell))
                    for cz in range(cz0, cz1 + 1):
                        for cx in range(cx0, cx1 + 1):
                            self.grid.setdefault((cx, cz), []).append(rec)
                    self.count += 1

    def max_y1_near(self, x: float, z: float, pad: float) -> float:
        cx0, cx1 = int(math.floor((x - pad) / self.cell)), int(math.floor((x + pad) / self.cell))
        cz0, cz1 = int(math.floor((z - pad) / self.cell)), int(math.floor((z + pad) / self.cell))
        pad2 = pad * pad
        max_y = -1e9
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for minx, minz, maxx, maxz, y1, poly in self.grid.get((cx, cz), ()):
                    if y1 <= max_y:
                        continue
                    if (minx - pad) <= x <= (maxx + pad) and (minz - pad) <= z <= (maxz + pad):
                        if _point_in_poly_2d(x, z, poly):
                            max_y = y1
                            continue
                        n = len(poly)
                        for i in range(n):
                            ax, az = poly[i]
                            bx, bz = poly[(i + 1) % n]
                            if _pt_seg_dist2_2d(x, z, ax, az, bx, bz) <= pad2:
                                max_y = y1
                                break
        return max_y


def _centripetal_catmull_rom(
    p0: tuple[float, float, float],
    p1: tuple[float, float, float],
    p2: tuple[float, float, float],
    p3: tuple[float, float, float],
    u: float,
) -> tuple[float, float, float]:
    def dist(a: tuple[float, float, float], b: tuple[float, float, float]) -> float:
        return math.sqrt((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2 + (b[2] - a[2]) ** 2)

    t0 = 0.0
    t1 = t0 + max(math.sqrt(dist(p0, p1)), 1e-4)
    t2 = t1 + max(math.sqrt(dist(p1, p2)), 1e-4)
    t3 = t2 + max(math.sqrt(dist(p2, p3)), 1e-4)
    t = t1 + (t2 - t1) * max(0.0, min(1.0, u))

    def mix(a: tuple[float, float, float], b: tuple[float, float, float], ta: float, tb: float):
        w0 = (tb - t) / (tb - ta)
        w1 = (t - ta) / (tb - ta)
        return (a[0] * w0 + b[0] * w1, a[1] * w0 + b[1] * w1, a[2] * w0 + b[2] * w1)

    a1 = mix(p0, p1, t0, t1)
    a2 = mix(p1, p2, t1, t2)
    a3 = mix(p2, p3, t2, t3)
    b1 = mix(a1, a2, t0, t2)
    b2 = mix(a2, a3, t1, t3)
    return mix(b1, b2, t1, t2)


def _turn_angle_deg(a: tuple[float, float], b: tuple[float, float], c: tuple[float, float]) -> float:
    vx1, vz1 = b[0] - a[0], b[1] - a[1]
    vx2, vz2 = c[0] - b[0], c[1] - b[1]
    l1 = math.hypot(vx1, vz1)
    l2 = math.hypot(vx2, vz2)
    if l1 < 1e-6 or l2 < 1e-6:
        return 0.0
    dot = max(-1.0, min(1.0, (vx1 * vx2 + vz1 * vz2) / (l1 * l2)))
    return math.degrees(math.acos(dot))


def _sample_polyline_xz(
    pts_xz: list[tuple[float, float]],
    cum_s: list[float],
    target_s: float,
) -> tuple[float, float]:
    if target_s <= 0.0:
        return pts_xz[0]
    if target_s >= cum_s[-1]:
        return pts_xz[-1]
    lo, hi = 0, len(cum_s) - 1
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if cum_s[mid] <= target_s:
            lo = mid
        else:
            hi = mid
    denom = max(cum_s[hi] - cum_s[lo], 1e-8)
    u = (target_s - cum_s[lo]) / denom
    ax, az = pts_xz[lo]
    bx, bz = pts_xz[hi]
    return (ax + (bx - ax) * u, az + (bz - az) * u)


def _compute_ato_speed_profile(
    cps_data: list[dict],
    chord_half_u: float = 0.45,
    a_brake: float = 0.20,
    a_accel: float = 0.16,
) -> tuple[list[float], list[float], list[float]]:
    """Compute Menger curvature radius R_i, raw limit v_lim, and 2-pass ATO speed profile."""
    n = len(cps_data)
    pts_xz = [(c["x"], c["z"]) for c in cps_data]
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
        la = math.hypot(ax, az)
        lb = math.hypot(bx, bz)
        lc = math.hypot(cx, cz)
        if la < 1e-4 or lb < 1e-4 or lc < 1e-4:
            r_i = 1e4
        else:
            area2 = abs(ax * bz - az * bx)
            kappa = (2.0 * area2) / (la * lb * lc)
            r_i = 1.0 / max(kappa, 1e-5)
        radii.append(r_i)
        if cps_data[i]["is_tunnel"]:
            v_lim.append(min(1.15, max(0.45, math.sqrt(0.11 * r_i))))
        else:
            v_lim.append(min(1.0, max(0.24, math.sqrt(0.085 * r_i))))

    v = list(v_lim)
    # Backward braking pass (smooth deceleration approaching sharp curves).
    for i in range(n - 2, -1, -1):
        ds = cum_s[i + 1] - cum_s[i]
        v[i] = min(v[i], math.sqrt(v[i + 1] * v[i + 1] + 2.0 * a_brake * ds))
    # Forward acceleration pass (smooth ramp-up exiting sharp curves).
    for i in range(1, n):
        ds = cum_s[i] - cum_s[i - 1]
        v[i] = min(v[i], math.sqrt(v[i - 1] * v[i - 1] + 2.0 * a_accel * ds))
    return v, v_lim, radii


def main() -> int:
    elev_lines = ELEV_SCENE.read_text(encoding="utf-8").splitlines()
    st_xz = [(name, *wgs84_to_world_xz(lat, lon)) for name, lat, lon in STATIONS_WGS84]

    # Dynamically parse all `sweep profile u_guideway` lines (zero hardcoded line numbers).
    all_sweeps = [_parse_sweep_pts(l) for l in elev_lines if l.startswith("sweep profile u_guideway ")]
    print(f"[gen_wenhu] Parsed {len(all_sweeps)} u_guideway sweeps from {ELEV_SCENE.name}")

    used_sweeps: set[int] = set()
    c1_st = [(x, z) for _, x, z in st_xz[0:5]]    # BR01..BR05
    c2_st = [(x, z) for _, x, z in st_xz[5:12]]   # BR06..BR12
    c3_st = [(x, z) for _, x, z in st_xz[14:24]]  # BR15..BR24

    c1 = _discover_corridor(all_sweeps, used_sweeps, c1_st, "Corridor 1 (BR01->BR05)", extend_to_portal_xz=c2_st[0])
    c2 = _discover_corridor(
        all_sweeps, used_sweeps, c2_st, "Corridor 2 (BR06->BR12)",
        start_hint_xz=(c1[-1][0], c1[-1][2]),
        extend_to_portal_xz=SONGSHAN_DAZHI_MID_XZ[0],
    )
    c3 = _discover_corridor(
        all_sweeps, used_sweeps, c3_st, "Corridor 3 (BR15->BR24)",
        start_hint_xz=SONGSHAN_DAZHI_MID_XZ[-1],
        trim_end=True,
    )

    len_c1, len_c2, len_c3 = _polyline_len_xz(c1), _polyline_len_xz(c2), _polyline_len_xz(c3)
    if not (28.0 <= len_c1 <= 42.0):
        raise RuntimeError(f"[gen_wenhu] Corridor 1 length {len_c1:.2f} u outside expected [28, 42]")
    if not (62.0 <= len_c2 <= 78.0):
        raise RuntimeError(f"[gen_wenhu] Corridor 2 length {len_c2:.2f} u outside expected [62, 78]")
    if not (88.0 <= len_c3 <= 106.0):
        raise RuntimeError(f"[gen_wenhu] Corridor 3 length {len_c3:.2f} u outside expected [88, 106]")

    # Combine raw polyline: (x, y_deck, z, is_tunnel, must_keep)
    raw: list[tuple[float, float, float, bool, bool]] = []
    for i, (x, y, z) in enumerate(c1):
        raw.append((x, y, z, False, i == 0 or i == len(c1) - 1))

    # Fuzhou Mountain Tunnel (BR05 -> BR06)
    f0, f1 = c1[-1], c2[0]
    for k in range(1, 4):
        frac = k / 4.0
        raw.append((
            f0[0] + (f1[0] - f0[0]) * frac,
            f0[1] + (f1[1] - f0[1]) * frac,
            f0[2] + (f1[2] - f0[2]) * frac,
            True,
            True,
        ))

    for i, (x, y, z) in enumerate(c2):
        raw.append((x, y, z, False, i == 0 or i == len(c2) - 1))

    # Songshan Airport & Keelung River / Dazhi Tunnel surface alignment (exact seams from c2[-1] to c3[0])
    for x, z in SONGSHAN_DAZHI_MID_XZ:
        raw.append((x, 0.25, z, True, True))

    for i, (x, y, z) in enumerate(c3):
        raw.append((x, y, z, False, i == 0 or i == len(c3) - 1))

    total_len_u = sum(math.hypot(raw[i + 1][0] - raw[i][0], raw[i + 1][2] - raw[i][2]) for i in range(len(raw) - 1))
    if not (235.0 <= total_len_u <= 260.0):
        raise RuntimeError(f"[gen_wenhu] Total length {total_len_u:.2f} u outside expected [235, 260]")

    # Mark vertices closest to each of the 24 stations as must_keep.
    for _, sx, sz in st_xz:
        best_i = min(range(len(raw)), key=lambda i: math.hypot(raw[i][0] - sx, raw[i][2] - sz))
        x, y, z, tun, _ = raw[best_i]
        raw[best_i] = (x, y, z, tun, True)

    # Dense curve checkpoint retention: < 0.5 m from concrete U-guideway centerline through curves.
    kept_idx: list[int] = [0]
    dist_since = 0.0
    for i in range(1, len(raw) - 1):
        ds = math.hypot(raw[i][0] - raw[i - 1][0], raw[i][2] - raw[i - 1][2])
        dist_since += ds
        must = raw[i][4]
        ang = _turn_angle_deg(
            (raw[kept_idx[-1]][0], raw[kept_idx[-1]][2]),
            (raw[i][0], raw[i][2]),
            (raw[i + 1][0], raw[i + 1][2]),
        )
        if must and dist_since >= 0.22:
            kept_idx.append(i)
            dist_since = 0.0
        elif ang >= 4.0 and dist_since >= 0.22:
            kept_idx.append(i)
            dist_since = 0.0
        elif dist_since >= 2.2:
            kept_idx.append(i)
            dist_since = 0.0
    kept_idx.append(len(raw) - 1)

    cps_data: list[dict] = []
    for k_i in kept_idx:
        x, y_deck, z, is_tun, _ = raw[k_i]
        cps_data.append({
            "raw_idx": k_i,
            "x": x,
            "y_deck": y_deck,
            "z": z,
            "is_tunnel": is_tun,
            "label": "",
        })
    for st_name, sx, sz in st_xz:
        best_c = min(range(len(cps_data)), key=lambda j: math.hypot(cps_data[j]["x"] - sx, cps_data[j]["z"] - sz))
        if not cps_data[best_c]["label"]:
            cps_data[best_c]["label"] = st_name
        else:
            cps_data[best_c]["label"] += f" / {st_name.split()[0]}"

    # Load 3D obstacle structures
    stations_3d = _load_stations(elev_lines)
    terrain = SpatialTerrain(TERRAIN_OBJ, cell=2.0)
    blds = SpatialBuildings(DISTRICTS_DIR, cell=2.0)
    print(
        f"[gen_wenhu] Loaded {len(stations_3d)} 3D stations, {blds.count} district buildings, "
        f"raw={len(raw)} -> {len(cps_data)} cps, len={total_len_u * 100.0:.0f}m"
    )

    n = len(cps_data)
    elev_bld_hits = 0
    min_ys: list[float] = []
    for c in cps_data:
        x, z, y_deck, is_tun = c["x"], c["z"], c["y_deck"], c["is_tunnel"]
        gy = terrain.sample_y(x, z)
        if is_tun:
            if z < -15.0:
                # Songshan Airport / Keelung River / Dazhi tunnel flyover
                by = blds.max_y1_near(x, z, pad=0.16)
                min_ys.append(max(gy + 0.20, by + 0.12, 0.52))
            else:
                # Fuzhou Mountain tunnel flyover
                by = blds.max_y1_near(x, z, pad=0.14)
                min_ys.append(max(gy + 0.18, by + 0.12, 0.56))
        else:
            # Real front-cab POV: rides right through open-ended glass station halls!
            cab_y = y_deck + CAB_HEIGHT_ABOVE_DECK
            by = blds.max_y1_near(x, z, pad=0.022)
            bld_req = by + 0.04
            if bld_req > cab_y:
                elev_bld_hits += 1
            min_ys.append(max(cab_y, gy + 0.06, bld_req))

    # Smooth vertical ramps ONLY on tunnel checkpoints and 3 elevated checkpoints adjacent to each portal.
    is_ramp_zone = [False] * n
    for i in range(n):
        if cps_data[i]["is_tunnel"]:
            for j in range(max(0, i - 3), min(n, i + 4)):
                is_ramp_zone[j] = True

    ys = list(min_ys)

    def smooth_ramp_zones(iters: int = 8) -> None:
        nonlocal ys
        for _ in range(iters):
            nxt = list(ys)
            for i in range(1, n - 1):
                if is_ramp_zone[i]:
                    nxt[i] = max(min_ys[i], 0.25 * ys[i - 1] + 0.50 * ys[i] + 0.25 * ys[i + 1])
            nxt[0] = max(min_ys[0], ys[0])
            nxt[-1] = max(min_ys[-1], ys[-1])
            ys = nxt

    smooth_ramp_zones(8)

    # Dense centripetal Catmull-Rom obstacle audit (every 0.20 u).
    collisions_fixed = 0
    for _ in range(8):
        def get_pt(i: int) -> tuple[float, float, float]:
            return (cps_data[i]["x"], ys[i], cps_data[i]["z"])

        hits = 0
        for seg in range(n - 1):
            p1 = get_pt(seg)
            p2 = get_pt(seg + 1)
            p0 = (2 * p1[0] - p2[0], 2 * p1[1] - p2[1], 2 * p1[2] - p2[2]) if seg == 0 else get_pt(seg - 1)
            p3 = (2 * p2[0] - p1[0], 2 * p2[1] - p1[1], 2 * p2[2] - p1[2]) if seg + 2 >= n else get_pt(seg + 2)
            seg_len = math.hypot(p2[0] - p1[0], p2[2] - p1[2])
            steps = max(4, int(math.ceil(seg_len / 0.20)))
            is_tun_seg = cps_data[seg]["is_tunnel"] or cps_data[seg + 1]["is_tunnel"]
            for k in range(1, steps):
                sx, sy, sz = _centripetal_catmull_rom(p0, p1, p2, p3, k / steps)
                gy = terrain.sample_y(sx, sz)
                if is_tun_seg:
                    st_r = max((ry for stx, stz, ry in stations_3d if math.hypot(sx - stx, sz - stz) <= 0.65), default=-1e9)
                    by = blds.max_y1_near(sx, sz, pad=0.14)
                    req = max(gy + 0.10, st_r + 0.05, by + 0.06)
                else:
                    by = blds.max_y1_near(sx, sz, pad=0.022)
                    req = max(gy + 0.05, by + 0.04)
                if sy < req:
                    bump = (req - sy) + 0.02
                    min_ys[seg] = max(min_ys[seg], ys[seg] + bump)
                    min_ys[seg + 1] = max(min_ys[seg + 1], ys[seg + 1] + bump)
                    ys[seg] = max(ys[seg], min_ys[seg])
                    ys[seg + 1] = max(ys[seg + 1], min_ys[seg + 1])
                    hits += 1
        if hits == 0:
            break
        collisions_fixed += hits
        smooth_ramp_zones(4)

    # Final collision count verification
    final_hits = 0
    for seg in range(n - 1):
        p1 = (cps_data[seg]["x"], ys[seg], cps_data[seg]["z"])
        p2 = (cps_data[seg + 1]["x"], ys[seg + 1], cps_data[seg + 1]["z"])
        p0 = (2 * p1[0] - p2[0], 2 * p1[1] - p2[1], 2 * p1[2] - p2[2]) if seg == 0 else (cps_data[seg - 1]["x"], ys[seg - 1], cps_data[seg - 1]["z"])
        p3 = (2 * p2[0] - p1[0], 2 * p2[1] - p1[1], 2 * p2[2] - p1[2]) if seg + 2 >= n else (cps_data[seg + 2]["x"], ys[seg + 2], cps_data[seg + 2]["z"])
        seg_len = math.hypot(p2[0] - p1[0], p2[2] - p1[2])
        steps = max(4, int(math.ceil(seg_len / 0.20)))
        is_tun_seg = cps_data[seg]["is_tunnel"] or cps_data[seg + 1]["is_tunnel"]
        for k in range(1, steps):
            sx, sy, sz = _centripetal_catmull_rom(p0, p1, p2, p3, k / steps)
            gy = terrain.sample_y(sx, sz)
            if is_tun_seg:
                st_r = max((ry for stx, stz, ry in stations_3d if math.hypot(sx - stx, sz - stz) <= 0.65), default=-1e9)
                by = blds.max_y1_near(sx, sz, pad=0.14)
                req = max(gy + 0.10, st_r + 0.05, by + 0.06)
            else:
                by = blds.max_y1_near(sx, sz, pad=0.022)
                req = max(gy + 0.05, by + 0.04)
            if sy < req:
                final_hits += 1

    # Physics-based ATO curve slowdown profile.
    speeds, v_lims, radii = _compute_ato_speed_profile(cps_data, chord_half_u=0.45, a_brake=0.20, a_accel=0.16)

    # Single smooth lighting transition: afternoon_sun (BR01..BR12) -> golden_hour (BR13..BR24).
    transition_idx = next((i for i, c in enumerate(cps_data) if c["z"] < -19.0), n)
    checkpoints: list[dict] = []
    for i, c in enumerate(cps_data):
        v_i = speeds[i]
        is_tun = c["is_tunnel"]
        if is_tun:
            look_ahead = 2.20
            look_offset = [0.0, -0.14, 0.0]
        else:
            frac = max(0.0, min(1.0, (v_i - 0.24) / 0.76))
            look_ahead = round(0.55 + 0.85 * frac, 2)
            look_offset = [0.0, -0.018, 0.0]

        entry: dict = {}
        if c["label"]:
            entry["label"] = c["label"]
        entry["eye"] = [round(c["x"], 3), round(ys[i], 3), round(c["z"], 3)]
        entry["speed_scale"] = round(v_i, 3)
        entry["look_ahead"] = look_ahead
        entry["look_offset"] = look_offset
        entry["lighting"] = "afternoon_sun" if i < transition_idx else "golden_hour"
        checkpoints.append(entry)

    script = {
        "version": 1,
        "name": "Taipei MRT Wenhu Line Full End-to-End (BR01–BR24)",
        "scene_file": "build/taipei/taipei_city.rtp",
        "fallback_scene_file": "assets/taipei/taipei_city.rtb",
        "fps": 24,
        "width": 800,
        "height": 450,
        "spp": 24,
        "bounces": 6,
        "ground_res": 2048,
        "tri_budget": 1850000,
        "loop": False,
        "interpolation": "centripetal_catmull_rom",
        "duration": 36.0,
        "start_ease": 1.2,
        "end_ease": 1.5,
        "look_ahead": 1.1,
        "target_y_offset": -0.018,
        "fov": 58.0,
        "lighting_presets": {
            "afternoon_sun": {
                "sun": [-0.68, 0.52, -0.51],
                "sky": 0.72,
                "sun_direct": 3.4,
                "haze": 0.0010,
                "exposure": 1.0,
            },
            "golden_hour": {
                "sun": [-0.85, 0.28, -0.44],
                "sky": 0.65,
                "sun_direct": 3.2,
                "haze": 0.0014,
                "exposure": 1.0,
            },
        },
        "checkpoints": checkpoints,
    }
    OUT_JSON.write_text(json.dumps(script, indent=2) + "\n", encoding="utf-8")

    stations_labeled = sum(1 for c in checkpoints if "BR" in c.get("label", ""))
    y_min, y_max = min(ys), max(ys)
    print(
        f"[gen_wenhu] Wrote {OUT_JSON}: {len(checkpoints)} checkpoints, "
        f"len={total_len_u * 100.0 / 1000.0:.2f} km, labeled={stations_labeled}, "
        f"y=[{y_min:.3f}..{y_max:.3f}], elev_bld_hits={elev_bld_hits}, "
        f"audit_bumps={collisions_fixed}, final_collisions={final_hits}"
    )
    print(
        f"[gen_wenhu] ATO speed_scale: min={min(speeds):.3f}, "
        f"median={statistics.median(speeds):.3f}, max={max(speeds):.3f}"
    )

    # Report top 8 slowest curve locations (nearest station name for context).
    def nearest_st(x: float, z: float) -> str:
        name, sx, sz = min(st_xz, key=lambda s: math.hypot(s[1] - x, s[2] - z))
        return f"{name} ({math.hypot(sx - x, sz - z) * 100:.0f}m)"

    slow_order = sorted(range(n), key=lambda i: speeds[i])
    reported: list[int] = []
    print("[gen_wenhu] Slowest curve checkpoints:")
    for i in slow_order:
        if any(abs(i - j) <= 3 for j in reported):
            continue
        reported.append(i)
        c = cps_data[i]
        print(
            f"  - cp#{i:3d} v={speeds[i]:.3f} (lim={v_lims[i]:.3f}) R={radii[i] * 100.0:6.0f}m "
            f"y={ys[i]:.3f} near {nearest_st(c['x'], c['z'])}"
        )
        if len(reported) >= 8:
            break
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
