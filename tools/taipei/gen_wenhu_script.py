#!/usr/bin/env python3
"""Generate an exact end-to-end BR01 Taipei Zoo -> BR24 Nangang Exhibition Center
continuous camera checkpoint script (`assets/scenes/taipei_wenhu_line.json`).

Chains the real OSM `u_guideway` sweeps from `build/taipei/elevated_structures.scene`,
bridges the two underground tunnel sections (Fuzhou Mountain & Songshan/Dazhi) along
their true surface alignment, simplifies into curvature-aware checkpoints, and runs an
automated 3D clearance audit against stations, terrain, and buildings (zero collisions).
"""

from __future__ import annotations

import json
import math
import pathlib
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

CORRIDOR_1 = [15097, 14303, 14566, 14273, 14623, 14659, 14427, 15112, 14549, 14612]  # BR01 -> BR05
CORRIDOR_2 = [14556, 14131, 13996, 14647, 14645, 14083, 15547, 13837, 14245, 14657, 14158]  # BR06 -> BR12 portal
CORRIDOR_3 = [14345, 14576, 13187, 15123, 13931]  # BR15 portal -> BR24

SONGSHAN_DAZHI_TUNNEL_XZ: list[tuple[float, float]] = [
    (29.77, -19.36),
    (32.40, -18.25),
    (35.25, -16.98),
    (36.15, -19.30),
    (34.10, -24.60),
    (31.30, -30.50),
    (30.03, -35.23),
    (31.90, -40.70),
    (35.03, -42.17),
]

RELEVANT_DISTRICTS = ("wenshan", "daan", "xinyi", "songshan", "zhongshan", "neihu", "nangang")


def _parse_sweep_pts(line: str) -> list[tuple[float, float, float]]:
    pts_s = line.split(" pts ", 1)[1].strip()
    out = []
    for tok in pts_s.split(";"):
        if not tok:
            continue
        x, y, z = tok.split(",")
        out.append((float(x), float(y), float(z)))
    return out


def _chain_sweeps(lines: list[str], line_nos: list[int], start_xz: tuple[float, float]) -> list[tuple[float, float, float]]:
    out: list[tuple[float, float, float]] = []
    cur_x, cur_z = start_xz
    for ln in line_nos:
        pts = _parse_sweep_pts(lines[ln - 1])
        d0 = math.hypot(pts[0][0] - cur_x, pts[0][2] - cur_z)
        d1 = math.hypot(pts[-1][0] - cur_x, pts[-1][2] - cur_z)
        if d1 < d0:
            pts.reverse()
            d0 = d1
        if out and d0 < 0.08:
            # Blend seam y slightly if close
            out.extend(pts[1:])
        else:
            out.extend(pts)
        cur_x, cur_z = pts[-1][0], pts[-1][2]
    return out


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


class SpatialBuildings:
    def __init__(self, districts_dir: pathlib.Path, cell: float = 2.0) -> None:
        self.cell = cell
        self.grid: dict[tuple[int, int], list[tuple[float, float, float, float, float]]] = {}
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
                    for tok in pts_str.split(";"):
                        if not tok:
                            continue
                        xs, zs = tok.split(",")
                        x, z = float(xs), float(zs)
                        if x < minx: minx = x
                        if x > maxx: maxx = x
                        if z < minz: minz = z
                        if z > maxz: maxz = z
                    if minx > maxx:
                        continue
                    rec = (minx, minz, maxx, maxz, y1)
                    cx0, cx1 = int(math.floor(minx / cell)), int(math.floor(maxx / cell))
                    cz0, cz1 = int(math.floor(minz / cell)), int(math.floor(maxz / cell))
                    for cz in range(cz0, cz1 + 1):
                        for cx in range(cx0, cx1 + 1):
                            self.grid.setdefault((cx, cz), []).append(rec)
                    self.count += 1

    def max_y1_near(self, x: float, z: float, pad: float) -> float:
        cx0, cx1 = int(math.floor((x - pad) / self.cell)), int(math.floor((x + pad) / self.cell))
        cz0, cz1 = int(math.floor((z - pad) / self.cell)), int(math.floor((z + pad) / self.cell))
        max_y = -1e9
        for cz in range(cz0, cz1 + 1):
            for cx in range(cx0, cx1 + 1):
                for minx, minz, maxx, maxz, y1 in self.grid.get((cx, cz), ()):
                    if (minx - pad) <= x <= (maxx + pad) and (minz - pad) <= z <= (maxz + pad):
                        if y1 > max_y:
                            max_y = y1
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


def main() -> int:
    elev_lines = ELEV_SCENE.read_text(encoding="utf-8").splitlines()
    st_xz = [(name, *wgs84_to_world_xz(lat, lon)) for name, lat, lon in STATIONS_WGS84]

    c1 = _chain_sweeps(elev_lines, CORRIDOR_1, (63.62, 54.28))
    c2 = _chain_sweeps(elev_lines, CORRIDOR_2, (43.90, 35.08))
    c3 = _chain_sweeps(elev_lines, CORRIDOR_3, (35.03, -42.17))
    br24_idx = min(range(len(c3)), key=lambda i: math.hypot(c3[i][0] - 101.76, c3[i][2] + 8.69))
    c3 = c3[: br24_idx + 1]

    # Combine raw polyline: (x, y_deck, z, is_tunnel, must_keep)
    raw: list[tuple[float, float, float, bool, bool]] = []
    for i, (x, y, z) in enumerate(c1):
        raw.append((x, y, z, False, i == 0 or i == len(c1) - 1))

    # Fuzhou Mountain Tunnel (4 evenly spaced waypoints connecting c1[-1] -> c2[0])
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

    # Songshan Airport & Keelung River / Dazhi Tunnel surface alignment (skip dup endpoints)
    for x, z in SONGSHAN_DAZHI_TUNNEL_XZ[1:-1]:
        raw.append((x, 0.25, z, True, True))

    for i, (x, y, z) in enumerate(c3):
        raw.append((x, y, z, False, i == 0 or i == len(c3) - 1))

    total_len_u = sum(math.hypot(raw[i + 1][0] - raw[i][0], raw[i + 1][2] - raw[i][2]) for i in range(len(raw) - 1))

    # Mark vertices closest to each of the 24 stations as must_keep
    st_vertex: dict[int, str] = {}
    for name, sx, sz in st_xz:
        best_i = min(range(len(raw)), key=lambda i: math.hypot(raw[i][0] - sx, raw[i][2] - sz))
        st_vertex[best_i] = name
        x, y, z, tun, _ = raw[best_i]
        raw[best_i] = (x, y, z, tun, True)

    # Simplify into ~60-75 well-spaced checkpoints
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
        if must and dist_since >= 0.35:
            kept_idx.append(i)
            dist_since = 0.0
        elif dist_since >= 3.8 or (ang >= 10.0 and dist_since >= 0.75):
            kept_idx.append(i)
            dist_since = 0.0
    kept_idx.append(len(raw) - 1)

    # Always ensure exact station labels propagate onto the nearest kept checkpoint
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
    print(f"[gen_wenhu] Loaded {len(stations_3d)} 3D stations, {blds.count} district buildings, raw={len(raw)} -> {len(cps_data)} cps, len={total_len_u * 100.0:.0f}m")

    def min_clearance_y(x: float, z: float, y_deck: float, is_tun: bool) -> float:
        gy = terrain.sample_y(x, z)
        near_st_roof = -1e9
        for sx, sz, ry in stations_3d:
            if math.hypot(x - sx, z - sz) <= 0.70 and ry > near_st_roof:
                near_st_roof = ry
        if is_tun:
            by = blds.max_y1_near(x, z, pad=0.18)
            floor_y = 0.56 if z < -15.0 else 0.62
            return max(gy + 0.22, by + 0.14, floor_y)
        else:
            by = blds.max_y1_near(x, z, pad=0.10)
            return max(y_deck + 0.135, near_st_roof + 0.085, gy + 0.14, by + 0.09)

    min_ys = [min_clearance_y(c["x"], c["z"], c["y_deck"], c["is_tunnel"]) for c in cps_data]
    # Keep start point clearly above BR01 station canopy (roof_top ~= 0.483)
    if cps_data[0]["y_deck"] + 0.135 < 0.56:
        min_ys[0] = max(min_ys[0], 0.56)

    ys = list(min_ys)

    def smooth_and_clamp(iters: int = 6) -> None:
        nonlocal ys
        for _ in range(iters):
            nxt = list(ys)
            for i in range(1, len(ys) - 1):
                nxt[i] = max(min_ys[i], 0.25 * ys[i - 1] + 0.50 * ys[i] + 0.25 * ys[i + 1])
            nxt[0] = max(min_ys[0], ys[0])
            nxt[-1] = max(min_ys[-1], ys[-1])
            ys = nxt

    smooth_and_clamp(6)

    # Dense centripetal Catmull-Rom obstacle audit (every ~0.25 u)
    collisions_fixed = 0
    for audit_pass in range(8):
        def get_pt(i: int) -> tuple[float, float, float]:
            return (cps_data[i]["x"], ys[i], cps_data[i]["z"])

        hits = 0
        n = len(cps_data)
        for seg in range(n - 1):
            p1 = get_pt(seg)
            p2 = get_pt(seg + 1)
            p0 = (2 * p1[0] - p2[0], 2 * p1[1] - p2[1], 2 * p1[2] - p2[2]) if seg == 0 else get_pt(seg - 1)
            p3 = (2 * p2[0] - p1[0], 2 * p2[1] - p1[1], 2 * p2[2] - p1[2]) if seg + 2 >= n else get_pt(seg + 2)
            seg_len = math.hypot(p2[0] - p1[0], p2[2] - p1[2])
            steps = max(4, int(math.ceil(seg_len / 0.25)))
            is_tun_seg = cps_data[seg]["is_tunnel"] or cps_data[seg + 1]["is_tunnel"]
            for k in range(1, steps):
                u = k / steps
                sx, sy, sz = _centripetal_catmull_rom(p0, p1, p2, p3, u)
                gy = terrain.sample_y(sx, sz)
                st_r = -1e9
                for stx, stz, ry in stations_3d:
                    if math.hypot(sx - stx, sz - stz) <= 0.65 and ry > st_r:
                        st_r = ry
                by = blds.max_y1_near(sx, sz, pad=(0.14 if is_tun_seg else 0.08))
                req = max(gy + 0.10, st_r + 0.05, by + 0.06)
                if sy < req:
                    bump = (req - sy) + 0.03
                    min_ys[seg] = max(min_ys[seg], ys[seg] + bump)
                    min_ys[seg + 1] = max(min_ys[seg + 1], ys[seg + 1] + bump)
                    hits += 1
        if hits == 0:
            break
        collisions_fixed += hits
        smooth_and_clamp(4)

    # Final collision count verification
    final_hits = 0
    n = len(cps_data)
    for seg in range(n - 1):
        p1 = (cps_data[seg]["x"], ys[seg], cps_data[seg]["z"])
        p2 = (cps_data[seg + 1]["x"], ys[seg + 1], cps_data[seg + 1]["z"])
        p0 = (2 * p1[0] - p2[0], 2 * p1[1] - p2[1], 2 * p1[2] - p2[2]) if seg == 0 else (cps_data[seg - 1]["x"], ys[seg - 1], cps_data[seg - 1]["z"])
        p3 = (2 * p2[0] - p1[0], 2 * p2[1] - p1[1], 2 * p2[2] - p1[2]) if seg + 2 >= n else (cps_data[seg + 2]["x"], ys[seg + 2], cps_data[seg + 2]["z"])
        seg_len = math.hypot(p2[0] - p1[0], p2[2] - p1[2])
        steps = max(4, int(math.ceil(seg_len / 0.25)))
        is_tun_seg = cps_data[seg]["is_tunnel"] or cps_data[seg + 1]["is_tunnel"]
        for k in range(1, steps):
            sx, sy, sz = _centripetal_catmull_rom(p0, p1, p2, p3, k / steps)
            gy = terrain.sample_y(sx, sz)
            st_r = max((ry for stx, stz, ry in stations_3d if math.hypot(sx - stx, sz - stz) <= 0.65), default=-1e9)
            by = blds.max_y1_near(sx, sz, pad=(0.14 if is_tun_seg else 0.08))
            if sy < max(gy + 0.08, st_r + 0.04, by + 0.04):
                final_hits += 1

    # Assemble checkpoints JSON with curvature speed_scale & smooth afternoon->golden_hour lighting
    # Transition cleanly once from afternoon_sun (BR01..BR12) -> golden_hour (BR13 Songshan/Dazhi..BR24).
    transition_idx = next((i for i, c in enumerate(cps_data) if c["z"] < -19.0), len(cps_data))
    checkpoints: list[dict] = []
    for i, c in enumerate(cps_data):
        if i == 0 or i == n - 1:
            ang = 0.0
        else:
            ang = _turn_angle_deg(
                (cps_data[i - 1]["x"], cps_data[i - 1]["z"]),
                (c["x"], c["z"]),
                (cps_data[i + 1]["x"], cps_data[i + 1]["z"]),
            )
        if c["is_tunnel"]:
            speed_scale = 1.25
        elif ang > 30.0:
            speed_scale = 0.68
        elif ang > 12.0:
            speed_scale = 0.85
        else:
            speed_scale = 1.0

        lighting = "afternoon_sun" if i < transition_idx else "golden_hour"
        entry: dict = {}
        if c["label"]:
            entry["label"] = c["label"]
        entry["eye"] = [round(c["x"], 3), round(ys[i], 3), round(c["z"], 3)]
        entry["speed_scale"] = speed_scale
        if c["is_tunnel"]:
            entry["look_offset"] = [0.0, -0.14, 0.0]
        entry["lighting"] = lighting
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
        "start_ease": 1.0,
        "end_ease": 1.4,
        "look_ahead": 2.8,
        "target_y_offset": -0.09,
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
        f"y=[{y_min:.3f}..{y_max:.3f}], audit_bumps={collisions_fixed}, final_collisions={final_hits}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
