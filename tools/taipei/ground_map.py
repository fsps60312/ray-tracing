"""Bake a smooth 1024x1024 Taipei ground texture (DEM + slope shading + OSM parks + OSM roads + runway)."""

from __future__ import annotations

import math
import pathlib
import struct
import sys
import zlib

_TOOLS_DIR = str(pathlib.Path(__file__).resolve().parent.parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from png_util import write_png_rgb
from .coords import wgs84_to_world_xz
from .loaders import RoadWay, TerrainSampler


def _clamp_b(v: float) -> int:
    return max(0, min(255, int(v + 0.5)))


def _smoothstep(edge0: float, edge1: float, x: float) -> float:
    t = max(0.0, min(1.0, (x - edge0) / max(edge1 - edge0, 1e-6)))
    return t * t * (3.0 - 2.0 * t)


def _lerp3(a: tuple[float, float, float], b: tuple[float, float, float], t: float) -> tuple[float, float, float]:
    return (a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t)


def _draw_line(buf: bytearray, w: int, h: int, x0: float, y0: float, x1: float, y1: float, rgb: tuple[int, int, int], radius: int) -> None:
    dx = x1 - x0
    dy = y1 - y0
    steps = max(1, int(max(abs(dx), abs(dy))))
    if steps > 4000:
        return
    r0, g0, b0 = rgb
    for i in range(steps + 1):
        t = i / steps
        cx = int(x0 + dx * t)
        cy = int(y0 + dy * t)
        if radius <= 0:
            if 0 <= cx < w and 0 <= cy < h:
                off = (cy * w + cx) * 3
                buf[off] = r0
                buf[off + 1] = g0
                buf[off + 2] = b0
        else:
            for oy in range(-radius, radius + 1):
                py = cy + oy
                if not (0 <= py < h):
                    continue
                for ox in range(-radius, radius + 1):
                    px = cx + ox
                    if not (0 <= px < w):
                        continue
                    off = (py * w + px) * 3
                    buf[off] = (buf[off] + r0 * 2) // 3
                    buf[off + 1] = (buf[off + 1] + g0 * 2) // 3
                    buf[off + 2] = (buf[off + 2] + b0 * 2) // 3


def _fill_polygon(buf: bytearray, w: int, h: int, pts: list[tuple[float, float]], rgb: tuple[int, int, int], alpha: float = 0.85) -> None:
    if len(pts) < 3:
        return
    ys = [p[1] for p in pts]
    y_min = max(0, int(math.floor(min(ys))))
    y_max = min(h - 1, int(math.ceil(max(ys))))
    if y_max < y_min:
        return
    n = len(pts)
    ia = 1.0 - alpha
    cr, cg, cb = rgb
    for py in range(y_min, y_max + 1):
        yf = py + 0.5
        xs: list[float] = []
        for i in range(n):
            x1, y1 = pts[i]
            x2, y2 = pts[(i + 1) % n]
            if (y1 <= yf < y2) or (y2 <= yf < y1):
                xs.append(x1 + (yf - y1) * (x2 - x1) / (y2 - y1))
        xs.sort()
        for k in range(0, len(xs) - 1, 2):
            xa = max(0, int(math.ceil(xs[k])))
            xb = min(w - 1, int(math.floor(xs[k + 1])))
            for px in range(xa, xb + 1):
                off = (py * w + px) * 3
                buf[off] = int(buf[off] * ia + cr * alpha)
                buf[off + 1] = int(buf[off + 1] * ia + cg * alpha)
                buf[off + 2] = int(buf[off + 2] * ia + cb * alpha)


def bake_ground_map(
    out_path: pathlib.Path,
    terrain: TerrainSampler,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
    park_polys: list[list[tuple[float, float]]],
    roads: list[tuple[str, list[tuple[float, float]]]],
    river_channels: list[tuple[list[tuple[float, float]], float]] | None = None,
    size: int = 1024,
) -> None:
    """Bake a single smooth elevation + slope + parks + roads + runway ground texture."""
    inv_dx = size / (x1 - x0)
    inv_dz = size / (z1 - z0)
    step_x = (x1 - x0) / size
    step_z = (z1 - z0) / size

    def world_to_px(x: float, z: float) -> tuple[float, float]:
        return ((x - x0) * inv_dx, (z - z0) * inv_dz)

    # Sample coarse heightfield (256x256) and bilinearly upsample for fast smooth baking
    g = 256
    hgrid = [[0.0] * g for _ in range(g)]
    for j in range(g):
        z = z0 + (j / (g - 1)) * (z1 - z0)
        for i in range(g):
            x = x0 + (i / (g - 1)) * (x1 - x0)
            hgrid[j][i] = terrain.sample_y(x, z) * 100.0

    def sample_h(fx: float, fz: float) -> float:
        gx = fx * (g - 1)
        gz = fz * (g - 1)
        i0 = max(0, min(g - 2, int(gx)))
        j0 = max(0, min(g - 2, int(gz)))
        tx = gx - i0
        tz = gz - j0
        h00 = hgrid[j0][i0]
        h10 = hgrid[j0][i0 + 1]
        h01 = hgrid[j0 + 1][i0]
        h11 = hgrid[j0 + 1][i0 + 1]
        return (h00 * (1 - tx) + h10 * tx) * (1 - tz) + (h01 * (1 - tx) + h11 * tx) * tz

    buf = bytearray(size * size * 3)
    c_urban = (138.0, 136.0, 131.0)
    c_urban_alt = (118.0, 118.0, 114.0)
    c_foothill = (82.0, 108.0, 68.0)
    c_mountain = (48.0, 82.0, 46.0)
    c_peak = (64.0, 94.0, 56.0)

    eps = 1.0 / (g - 1)
    for py in range(size):
        fz = (py + 0.5) / size
        z = z0 + (py + 0.5) * step_z
        row_off = py * size * 3
        for px in range(size):
            fx = (px + 0.5) / size
            x = x0 + (px + 0.5) * step_x
            h_m = sample_h(fx, fz)

            # Slope & gentle NW hillshade for crisp real mountain ridges
            hx = sample_h(min(1.0, fx + eps), fz) - sample_h(max(0.0, fx - eps), fz)
            hz = sample_h(fx, min(1.0, fz + eps)) - sample_h(fx, max(0.0, fz - eps))
            slope = math.hypot(hx, hz) / 100.0
            nx, ny, nz = -hx * 0.015, 1.0, -hz * 0.015
            nl = math.sqrt(nx * nx + ny * ny + nz * nz)
            shade = 0.80 + 0.28 * max(0.0, (nx * (-0.5) + ny * 0.72 + nz * 0.48) / nl)

            # Subtle urban micro-block texture inside the flat Taipei Basin
            grid_u = (abs((x * 1.4) % 1.0 - 0.5) > 0.44) or (abs((z * 1.4) % 1.0 - 0.5) > 0.44)
            u_col = c_urban_alt if grid_u else c_urban

            t_foot = _smoothstep(18.0, 48.0, h_m)
            t_mtn = _smoothstep(55.0, 180.0, h_m)
            t_peak = _smoothstep(420.0, 980.0, h_m)
            # Steep hillsides transition to green forest even at moderate heights
            t_slope = _smoothstep(0.08, 0.28, slope)
            t_veg = max(t_foot, t_slope * 0.92)

            col = _lerp3(u_col, c_foothill, t_veg)
            col = _lerp3(col, c_mountain, t_mtn)
            col = _lerp3(col, c_peak, t_peak * 0.55)

            # Multi-octave forest canopy variation on wooded hills (zero smooth clay look)
            if t_veg > 0.15:
                c1 = math.sin(x * 1.9 + z * 1.3 + math.cos(x * 0.7 - z * 0.9) * 1.8)
                c2 = math.sin(x * 5.3 - z * 4.7)
                c3 = math.cos(x * 11.7 + z * 9.3)
                canopy = 1.0 + t_veg * (0.11 * c1 + 0.06 * c2 + 0.03 * c3)
                col = (col[0] * canopy, col[1] * (canopy * 1.02), col[2] * (canopy * 0.96))

            off = row_off + px * 3
            buf[off] = _clamp_b(col[0] * shade)
            buf[off + 1] = _clamp_b(col[1] * shade)
            buf[off + 2] = _clamp_b(col[2] * shade)

    # Bake green riverside parks (河濱公園) along major Taipei river banks
    if river_channels:
        for pts, hw in river_channels:
            bank_rad = max(2, int(round((hw + 1.45) * inv_dx)))
            for i in range(len(pts) - 1):
                p0 = world_to_px(*pts[i])
                p1 = world_to_px(*pts[i + 1])
                _draw_line(buf, size, size, p0[0], p0[1], p1[0], p1[1], (74, 122, 62), radius=bank_rad)

    # Bake real OSM parks smoothly directly into the ground map
    for poly in park_polys:
        p_px = [world_to_px(x, z) for x, z in poly]
        _fill_polygon(buf, size, size, p_px, (66, 114, 58), alpha=0.82)

    # Bake Songshan Airport runway (RWY 10/28, ~2.6 km)
    rwy_a = wgs84_to_world_xz(25.0708, 121.5390)
    rwy_b = wgs84_to_world_xz(25.0684, 121.5648)
    pa = world_to_px(*rwy_a)
    pb = world_to_px(*rwy_b)
    _draw_line(buf, size, size, pa[0], pa[1], pb[0], pb[1], (88, 90, 94), radius=2)
    _draw_line(buf, size, size, pa[0], pa[1], pb[0], pb[1], (208, 208, 202), radius=0)

    # Bake real OSM road network (lighter asphalt + tighter widths to avoid dark blotches)
    order = {
        "secondary": (0, (116, 116, 116)),
        "primary": (0, (96, 98, 102)),
        "trunk": (1, (86, 88, 92)),
        "motorway": (1, (92, 88, 84)),
    }
    for hw_class in ("secondary", "primary", "trunk", "motorway"):
        radius, rgb = order[hw_class]
        for hw, pts in roads:
            if hw != hw_class:
                continue
            for i in range(len(pts) - 1):
                p0 = world_to_px(*pts[i])
                p1 = world_to_px(*pts[i + 1])
                _draw_line(buf, size, size, p0[0], p0[1], p1[0], p1[1], rgb, radius)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    write_png_rgb(out_path, size, size, bytes(buf))


def _simplify_dp(pts: list[tuple[float, float]], eps: float) -> list[tuple[float, float]]:
    """Iterative Douglas-Peucker polyline simplification."""
    n = len(pts)
    if n <= 2:
        return pts
    keep = [False] * n
    keep[0] = True
    keep[-1] = True
    stack: list[tuple[int, int]] = [(0, n - 1)]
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
                cx = ax + t * dx
                cz = az + t * dz
                d2 = (px - cx) ** 2 + (pz - cz) ** 2
            if d2 > best_d2:
                best_d2 = d2
                best_i = i
        if best_d2 > eps2 and best_i > a:
            keep[best_i] = True
            stack.append((a, best_i))
            stack.append((best_i, b))
    return [pts[i] for i in range(n) if keep[i]]


def write_rtg_ground_map(
    out_path: pathlib.Path,
    terrain: TerrainSampler,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
    park_polys: list[list[tuple[float, float]]],
    roads: list[RoadWay],
    river_channels: list[tuple[list[tuple[float, float]], float]],
    dem_size: int = 256,
    cycleways: list[RoadWay] | None = None,
) -> int:
    """Pack DEM + parks + river strips + detailed OSM vector roads into compact RTG1 binary."""
    inv_span_x = 65535.0 / (x1 - x0)
    inv_span_z = 65535.0 / (z1 - z0)

    def qpt(x: float, z: float) -> tuple[int, int]:
        qx = max(0, min(65535, int(round((x - x0) * inv_span_x))))
        qz = max(0, min(65535, int(round((z - z0) * inv_span_z))))
        return qx, qz

    points = bytearray()
    pt_count = 0

    def append_pts(pts: list[tuple[float, float]]) -> tuple[int, int]:
        nonlocal pt_count
        off = pt_count
        for x, z in pts:
            qx, qz = qpt(x, z)
            points.extend(struct.pack("<HH", qx, qz))
        pt_count += len(pts)
        return off, len(pts)

    # 1. Decimeter DEM (row 0 = North z0)
    dem_bytes = bytearray(dem_size * dem_size * 2)
    for j in range(dem_size):
        z = z0 + (j / (dem_size - 1)) * (z1 - z0)
        for i in range(dem_size):
            x = x0 + (i / (dem_size - 1)) * (x1 - x0)
            dm = max(0, min(65535, int(round(terrain.sample_y(x, z) * 1000.0))))
            struct.pack_into("<H", dem_bytes, (j * dem_size + i) * 2, dm)

    # 2. Parks
    park_rec = bytearray()
    park_n = 0
    for poly in park_polys:
        simp = _simplify_dp(poly, 0.015)
        if len(simp) >= 3:
            off, cnt = append_pts(simp)
            park_rec.extend(struct.pack("<II", off, cnt))
            park_n += 1

    # 3. River park corridors
    river_rec = bytearray()
    river_n = 0
    for pts, hw in river_channels:
        if len(pts) >= 2:
            off, cnt = append_pts(pts)
            river_rec.extend(struct.pack("<IIf", off, cnt, float(hw)))
            river_n += 1

    # 4. Detailed OSM roads + Songshan Airport RWY 10/28 (hw_class=7) + OSM cycleways (hw_class=8)
    all_roads = list(roads)
    rwy_a = wgs84_to_world_xz(25.0708, 121.5390)
    rwy_b = wgs84_to_world_xz(25.0684, 121.5648)
    all_roads.append(RoadWay(hw_class=7, flags=0, width_m=60.0, pts_xz=[rwy_a, rwy_b]))
    if cycleways:
        all_roads.extend(cycleways)

    road_rec = bytearray()
    road_n = 0
    for r in all_roads:
        if r.is_tunnel:
            continue
        # Clamp strictly to terrain bbox? Keep points that overlap bbox.
        if not any(x0 - 2.0 <= x <= x1 + 2.0 and z0 - 2.0 <= z <= z1 + 2.0 for x, z in r.pts_xz):
            continue
        simp = _simplify_dp(r.pts_xz, 0.008)
        if len(simp) < 2:
            continue
        if len(simp) > 65535:
            simp = simp[:65535]
        off, cnt = append_pts(simp)
        road_rec.extend(struct.pack("<IHBBf", off, cnt, r.hw_class & 0xFF, r.flags & 0xFF, float(r.width_m)))
        road_n += 1

    payload_raw = bytes(dem_bytes) + bytes(park_rec) + bytes(river_rec) + bytes(road_rec) + bytes(points)
    payload_z = zlib.compress(payload_raw, level=6)
    header = struct.pack(
        "<4sIII4f2I4I2I",
        b"RTG1", 1, 1, len(payload_raw),
        float(x0), float(x1), float(z0), float(z1),
        dem_size, dem_size,
        park_n, river_n, road_n, pt_count,
        0, 0,
    )
    assert len(header) == 64
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_bytes = header + payload_z
    out_path.write_bytes(out_bytes)
    print(
        f"[rtg] Wrote {out_path.name}: {len(payload_raw)/(1024*1024):.2f} MB raw -> "
        f"{len(out_bytes)/(1024*1024):.2f} MB ({road_n} roads, {park_n} parks, {pt_count} pts)"
    )
    return len(out_bytes)
