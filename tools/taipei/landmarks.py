"""Trademark-free architectural silhouettes for Taipei skyline landmarks at exact WGS84 coordinates."""

from __future__ import annotations

import math

from .coords import meters_to_world, wgs84_to_world_xz
from .geometry import ObjBuilder
from .loaders import TerrainSampler

# (name, lat, lon, exclusion_radius_world)
LANDMARK_EXCLUSIONS: tuple[tuple[str, float, float, float], ...] = (
    ("Taipei 101", 25.033964, 121.564468, 1.35),
    ("Nan Shan Plaza", 25.034250, 121.567350, 0.85),
    ("Taipei Sky Tower", 25.035900, 121.565300, 0.80),
    ("Fubon A25", 25.038750, 121.569400, 0.85),
    ("Cathay Landmark", 25.039850, 121.566450, 0.78),
    ("Shin Kong Life Tower", 25.046280, 121.515000, 0.72),
    ("Taipei Dome", 25.042200, 121.560000, 1.65),
    ("CKS Memorial Hall", 25.034600, 121.521800, 1.15),
    ("Grand Hotel", 25.078550, 121.526200, 1.30),
    ("Miramar Ferris Wheel", 25.083600, 121.557200, 0.75),
    ("Presidential Office", 25.040000, 121.511900, 1.05),
    ("Taipei Main Station", 25.047800, 121.517000, 1.10),
    ("Taipei Performing Arts Center", 25.084400, 121.524900, 0.90),
    ("Taipei Music Center", 25.052600, 121.607900, 1.00),
    ("Songshan Airport Terminal", 25.063700, 121.551700, 1.00),
)


def is_excluded_by_landmark(x: float, z: float) -> bool:
    for _, lat, lon, r in LANDMARK_EXCLUSIONS:
        lx, lz = wgs84_to_world_xz(lat, lon)
        if math.hypot(x - lx, z - lz) < r:
            return True
    return False


def _add_frustum_box(
    ob: ObjBuilder,
    mat: str,
    roof_mat: str,
    cx: float,
    cz: float,
    y0: float,
    y1: float,
    hx0: float,
    hz0: float,
    hx1: float,
    hz1: float,
) -> None:
    b = [
        (cx - hx0, y0, cz + hz0),
        (cx + hx0, y0, cz + hz0),
        (cx + hx0, y0, cz - hz0),
        (cx - hx0, y0, cz - hz0),
    ]
    t = [
        (cx - hx1, y1, cz + hz1),
        (cx + hx1, y1, cz + hz1),
        (cx + hx1, y1, cz - hz1),
        (cx - hx1, y1, cz - hz1),
    ]
    sv = max(0.5, (y1 - y0) * 3.0)
    for i in range(4):
        ni = (i + 1) % 4
        ob.add_quad(mat, b[i], b[ni], t[ni], t[i], (0, 0), (1.2, 0), (1.2, sv), (0, sv))
    ob.add_quad(roof_mat, t[0], t[1], t[2], t[3], (0, 0), (1, 0), (1, 1), (0, 1), (0, 1, 0))


def _add_sphere(ob: ObjBuilder, mat: str, cx: float, cy: float, cz: float, radius: float, segs: int = 10, rings: int = 6) -> None:
    for r in range(rings):
        p0 = (r / rings) * math.pi - math.pi * 0.5
        p1 = ((r + 1) / rings) * math.pi - math.pi * 0.5
        cp0, sp0 = math.cos(p0), math.sin(p0)
        cp1, sp1 = math.cos(p1), math.sin(p1)
        for s in range(segs):
            a0 = (s / segs) * 2.0 * math.pi
            a1 = ((s + 1) / segs) * 2.0 * math.pi
            v00 = (cx + radius * cp0 * math.cos(a0), cy + radius * sp0, cz + radius * cp0 * math.sin(a0))
            v10 = (cx + radius * cp0 * math.cos(a1), cy + radius * sp0, cz + radius * cp0 * math.sin(a1))
            v11 = (cx + radius * cp1 * math.cos(a1), cy + radius * sp1, cz + radius * cp1 * math.sin(a1))
            v01 = (cx + radius * cp1 * math.cos(a0), cy + radius * sp1, cz + radius * cp1 * math.sin(a0))
            ob.add_quad(mat, v00, v10, v11, v01)


def _add_lit_window_patches(
    ob: ObjBuilder,
    cx: float,
    cz: float,
    y0: float,
    y1: float,
    hx: float,
    hz: float,
    seed: int,
    floors: int = 12,
    cols: int = 4,
    prob: float = 0.28,
) -> None:
    """Emit crisp flush-offset emissive interior window strips on all 4 vertical walls (pure .obj data)."""
    if y1 <= y0 + 0.05:
        return
    eps = 0.004
    fh = (y1 - y0) / max(1, floors)
    ph = fh * 0.46
    for side in range(4):
        for r in range(floors):
            wy0 = y0 + r * fh + fh * 0.24
            wy1 = wy0 + ph
            for c in range(cols):
                h = ((seed * 73856093) ^ (side * 19349663) ^ (r * 83492791) ^ (c * 2654435761)) & 0xFFFF
                if (h / 65535.0) >= prob:
                    continue
                t0 = -0.82 + 1.64 * (c / cols) + 0.05
                t1 = -0.82 + 1.64 * ((c + 1) / cols) - 0.05
                if side == 0:  # +Z
                    ob.add_quad("taipei_window_lit", (cx + t0 * hx, wy0, cz + hz + eps), (cx + t1 * hx, wy0, cz + hz + eps), (cx + t1 * hx, wy1, cz + hz + eps), (cx + t0 * hx, wy1, cz + hz + eps), normal=(0, 0, 1))
                elif side == 1:  # -Z
                    ob.add_quad("taipei_window_lit", (cx + t1 * hx, wy0, cz - hz - eps), (cx + t0 * hx, wy0, cz - hz - eps), (cx + t0 * hx, wy1, cz - hz - eps), (cx + t1 * hx, wy1, cz - hz - eps), normal=(0, 0, -1))
                elif side == 2:  # +X
                    ob.add_quad("taipei_window_lit", (cx + hx + eps, wy0, cz + t1 * hz), (cx + hx + eps, wy0, cz + t0 * hz), (cx + hx + eps, wy1, cz + t0 * hz), (cx + hx + eps, wy1, cz + t1 * hz), normal=(1, 0, 0))
                else:  # -X
                    ob.add_quad("taipei_window_lit", (cx - hx - eps, wy0, cz + t0 * hz), (cx - hx - eps, wy0, cz + t1 * hz), (cx - hx - eps, wy1, cz + t1 * hz), (cx - hx - eps, wy1, cz + t0 * hz), normal=(-1, 0, 0))


def _build_taipei_101(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, y0 - 0.14, y0 + meters_to_world(32), 0.56, 0.56, 0.50, 0.50)
    _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, y0 + meters_to_world(32), y0 + meters_to_world(113), 0.42, 0.42, 0.30, 0.30)
    _add_lit_window_patches(ob, x, z, y0 + meters_to_world(42), y0 + meters_to_world(106), 0.36, 0.36, seed=101, floors=5, cols=4, prob=0.34)
    seg_base = 113.0
    seg_h = 33.8
    for i in range(8):
        sy0 = y0 + meters_to_world(seg_base + i * seg_h)
        sy1 = y0 + meters_to_world(seg_base + (i + 1) * seg_h)
        _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, sy0, sy1, 0.255, 0.255, 0.325, 0.325)
        # Warm golden architectural uplight trim band beneath each bamboo-box eave
        ob.add_box("taipei_landmark_glow", x, sy1 - meters_to_world(2.6), z, 0.332, meters_to_world(2.4), 0.332, "taipei_landmark_glow")
        _add_lit_window_patches(ob, x, z, sy0 + meters_to_world(4), sy1 - meters_to_world(5), 0.295, 0.295, seed=110 + i, floors=3, cols=4, prob=0.38)
    # Glowing observation-deck crown band + upper turret + spire + red aviation beacon
    ob.add_box("taipei_landmark_teal", x, y0 + meters_to_world(383), z, 0.20, meters_to_world(34), 0.20, "taipei_roof_concrete")
    ob.add_box("taipei_landmark_glow", x, y0 + meters_to_world(383), z, 0.214, meters_to_world(6.0), 0.214, "taipei_landmark_glow")
    ob.add_box("taipei_landmark_teal", x, y0 + meters_to_world(417), z, 0.12, meters_to_world(32), 0.12, "taipei_roof_concrete")
    ob.add_box("taipei_spire", x, y0 + meters_to_world(449), z, 0.042, meters_to_world(59), 0.042, "taipei_spire")
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(508), z, 0.048, segs=6, rings=4)


def _build_taipei_dome(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    segs = 20
    rx, rz = 1.25, 0.90
    y_wall = y0 + meters_to_world(30.0)
    y_top = y0 + meters_to_world(72.0)
    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi
        a1 = ((i + 1) / segs) * 2.0 * math.pi
        p0 = (x + rx * math.cos(a0), y0 - 0.12, z + rz * math.sin(a0))
        p1 = (x + rx * math.cos(a1), y0 - 0.12, z + rz * math.sin(a1))
        p2 = (x + rx * math.cos(a1), y_wall, z + rz * math.sin(a1))
        p3 = (x + rx * math.cos(a0), y_wall, z + rz * math.sin(a0))
        ob.add_quad("taipei_landmark_stone", p0, p1, p2, p3)
        r_mid = 0.55
        q0 = (x + rx * r_mid * math.cos(a0), y_top - 0.08, z + rz * r_mid * math.sin(a0))
        q1 = (x + rx * r_mid * math.cos(a1), y_top - 0.08, z + rz * r_mid * math.sin(a1))
        ob.add_quad("taipei_dome_shell", p3, p2, q1, q0)
        ob.add_tri("taipei_dome_shell", q0, q1, (x, y_top, z))


def _build_cks_memorial(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    ob.add_box("taipei_landmark_stone", x, y0 - 0.12, z, 0.58, meters_to_world(16), 0.58, "taipei_landmark_stone")
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(16), z, 0.36, meters_to_world(28), 0.36, "taipei_landmark_stone")
    y_eave = y0 + meters_to_world(44)
    y_apex = y0 + meters_to_world(76)
    segs = 8
    rad = 0.52
    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi + math.pi / 8.0
        a1 = ((i + 1) / segs) * 2.0 * math.pi + math.pi / 8.0
        ob.add_tri(
            "taipei_landmark_roof_blue",
            (x + rad * math.cos(a0), y_eave, z + rad * math.sin(a0)),
            (x + rad * math.cos(a1), y_eave, z + rad * math.sin(a1)),
            (x, y_apex, z),
        )


def _build_grand_hotel(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Raised Yuanshan stone terrace podium so Grand Hotel stands proudly above the hill/river
    yp = y0 + 0.14
    ob.add_box("taipei_landmark_stone", x, y0 - 0.16, z, 1.18, 0.30, 0.54, "taipei_landmark_stone")
    # 14-story crimson colonnade body wrapped with 4 white marble horizontal balcony bands
    main_h = meters_to_world(52)
    ob.add_box("taipei_landmark_crimson", x, yp, z, 0.90, main_h, 0.30, "taipei_landmark_gold")
    for f in (0.18, 0.40, 0.62, 0.84):
        ob.add_box("taipei_landmark_stone", x, yp + main_h * f, z, 0.95, meters_to_world(2.8), 0.34, "taipei_landmark_stone")
    # Warm under-eave lantern glow strip
    ob.add_box("taipei_landmark_glow", x, yp + main_h - meters_to_world(3.0), z, 0.96, meters_to_world(2.8), 0.35, "taipei_landmark_glow")
    # Two-tiered sweeping golden-yellow upturned pagoda roof
    _add_frustum_box(
        ob, "taipei_landmark_gold", "taipei_landmark_gold",
        x, z, yp + main_h, yp + main_h + meters_to_world(16),
        1.14, 0.50, 0.86, 0.32,
    )
    ob.add_box("taipei_landmark_crimson", x, yp + main_h + meters_to_world(16), z, 0.72, meters_to_world(8), 0.24, "taipei_landmark_gold")
    _add_frustum_box(
        ob, "taipei_landmark_gold", "taipei_landmark_gold",
        x, z, yp + main_h + meters_to_world(24), yp + main_h + meters_to_world(42),
        0.96, 0.40, 0.56, 0.06,
    )
    # Symmetric tiled east/west palace wings with white balcony trim
    for side in (-1.0, 1.0):
        wx = x + side * 0.78
        wh = meters_to_world(36)
        ob.add_box("taipei_landmark_crimson", wx, yp, z + 0.32, 0.28, wh, 0.24, "taipei_landmark_gold")
        ob.add_box("taipei_landmark_stone", wx, yp + wh * 0.48, z + 0.32, 0.31, meters_to_world(2.5), 0.27, "taipei_landmark_stone")
        _add_frustum_box(
            ob, "taipei_landmark_gold", "taipei_landmark_gold",
            wx, z + 0.32, yp + wh, yp + wh + meters_to_world(12),
            0.36, 0.31, 0.14, 0.08,
        )


def _build_ferris_wheel(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    cy = y0 + meters_to_world(52)
    r_out = meters_to_world(35)
    r_in = meters_to_world(30)
    segs = 20
    t = 0.045
    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi
        a1 = ((i + 1) / segs) * 2.0 * math.pi
        p0 = (x + r_in * math.cos(a0), cy + r_in * math.sin(a0), z - t)
        p1 = (x + r_in * math.cos(a1), cy + r_in * math.sin(a1), z - t)
        p2 = (x + r_out * math.cos(a1), cy + r_out * math.sin(a1), z - t)
        p3 = (x + r_out * math.cos(a0), cy + r_out * math.sin(a0), z - t)
        ob.add_quad("taipei_spire", p0, p1, p2, p3)
        ob.add_quad("taipei_spire", (p3[0], p3[1], z + t), (p2[0], p2[1], z + t), (p1[0], p1[1], z + t), (p0[0], p0[1], z + t))
    ob.add_box("taipei_landmark_stone", x - 0.18, y0 - 0.10, z, 0.04, meters_to_world(52), 0.05)
    ob.add_box("taipei_landmark_stone", x + 0.18, y0 - 0.10, z, 0.04, meters_to_world(52), 0.05)


def _build_presidential_office(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    ob.add_box("taipei_landmark_crimson", x, y0 - 0.12, z, 0.68, meters_to_world(24), 0.42, "taipei_roof_concrete")
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(12), z, 0.69, meters_to_world(3), 0.43, "taipei_landmark_stone")
    ob.add_box("taipei_landmark_crimson", x, y0 + meters_to_world(24), z + 0.06, 0.14, meters_to_world(28), 0.14, "taipei_landmark_stone")
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(52), z + 0.06, 0.08, meters_to_world(8), 0.08, "taipei_spire")


def _build_taipei_main_station(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    ob.add_box("taipei_landmark_stone", x, y0 - 0.12, z, 0.78, meters_to_world(24), 0.56, "taipei_roof_concrete")
    _add_frustum_box(
        ob, "taipei_roof_concrete", "taipei_roof_concrete",
        x, z, y0 + meters_to_world(24), y0 + meters_to_world(42),
        0.92, 0.68, 0.48, 0.24,
    )


def _build_tpac(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Taipei Performing Arts Center (Shilin): cantilevered silver sphere + glass cube
    ob.add_box("taipei_glass_blue", x, y0 - 0.12, z, 0.36, meters_to_world(48), 0.34, "taipei_roof_concrete")
    _add_sphere(ob, "taipei_dome_shell", x + 0.38, y0 + meters_to_world(30), z + 0.24, 0.24)


def _build_tmc(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Taipei Music Center (Nangang): sculpted faceted silver shell
    _add_frustum_box(
        ob, "taipei_dome_shell", "taipei_dome_shell",
        x, z, y0 - 0.12, y0 + meters_to_world(36),
        0.65, 0.48, 0.36, 0.26,
    )
    ob.add_box("taipei_modern_white", x - 0.80, y0 - 0.10, z + 0.10, 0.30, meters_to_world(22), 0.28, "taipei_roof_concrete")


def _build_songshan_terminal(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    ob.add_box("taipei_modern_white", x, y0 - 0.10, z, 0.85, meters_to_world(22), 0.28, "taipei_roof_concrete")
    ob.add_box("taipei_landmark_stone", x + 0.45, y0 + meters_to_world(22), z, 0.10, meters_to_world(20), 0.10, "taipei_spire")


def build_landmarks_obj(out_dir, terrain: TerrainSampler) -> int:
    ob = ObjBuilder("taipei_city.mtl")

    x, z = wgs84_to_world_xz(25.033964, 121.564468)
    _build_taipei_101(ob, x, z, terrain.sample_y(x, z))

    # Nan Shan Plaza (272 m): praying-hands folded split-crystal crown + recessed atrium + beacon
    x, z = wgs84_to_world_xz(25.034250, 121.567350)
    y0 = terrain.sample_y(x, z)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x - 0.12, z, y0 - 0.12, y0 + meters_to_world(212), 0.22, 0.28, 0.16, 0.24)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x + 0.14, z, y0 - 0.12, y0 + meters_to_world(242), 0.18, 0.26, 0.12, 0.20)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_landmark_glow", x + 0.15, z, y0 + meters_to_world(242), y0 + meters_to_world(272), 0.12, 0.20, 0.04, 0.14)
    ob.add_box("taipei_landmark_glow", x + 0.02, y0 + meters_to_world(196), z, 0.24, meters_to_world(3.2), 0.22, "taipei_landmark_glow")
    _add_lit_window_patches(ob, x + 0.14, z, y0 + meters_to_world(40), y0 + meters_to_world(230), 0.155, 0.235, seed=202, floors=16, cols=3, prob=0.34)
    _add_sphere(ob, "taipei_landmark_beacon", x + 0.15, y0 + meters_to_world(275), z, 0.042, segs=6, rings=4)

    # Taipei Sky Tower (280 m): stepped pleated twin-bamboo bronze/glass massing + glowing crown + beacon
    x, z = wgs84_to_world_xz(25.035900, 121.565300)
    y0 = terrain.sample_y(x, z)
    _add_frustum_box(ob, "taipei_glass_bronze", "taipei_roof_concrete", x, z, y0 - 0.12, y0 + meters_to_world(120), 0.28, 0.26, 0.25, 0.24)
    _add_frustum_box(ob, "taipei_glass_bronze", "taipei_roof_concrete", x, z, y0 + meters_to_world(120), y0 + meters_to_world(210), 0.25, 0.23, 0.22, 0.20)
    _add_frustum_box(ob, "taipei_glass_bronze", "taipei_landmark_stone", x, z, y0 + meters_to_world(210), y0 + meters_to_world(272), 0.22, 0.20, 0.16, 0.15)
    ob.add_box("taipei_landmark_glow", x, y0 + meters_to_world(268), z, 0.18, meters_to_world(4.0), 0.17, "taipei_landmark_glow")
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(272), z, 0.15, meters_to_world(8), 0.14, "taipei_roof_concrete")
    _add_lit_window_patches(ob, x, z, y0 + meters_to_world(40), y0 + meters_to_world(258), 0.23, 0.21, seed=303, floors=16, cols=4, prob=0.32)
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(282), z, 0.042, segs=6, rings=4)

    # Fubon A25 (266 m): stepped setbacks + mechanical parapet + beacon
    x, z = wgs84_to_world_xz(25.038750, 121.569400)
    y0 = terrain.sample_y(x, z)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x, z, y0 - 0.12, y0 + meters_to_world(176), 0.32, 0.26, 0.26, 0.22)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x, z, y0 + meters_to_world(176), y0 + meters_to_world(252), 0.26, 0.22, 0.20, 0.18)
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(252), z, 0.19, meters_to_world(14), 0.17, "taipei_roof_concrete")
    _add_lit_window_patches(ob, x, z, y0 + meters_to_world(36), y0 + meters_to_world(170), 0.295, 0.245, seed=404, floors=12, cols=4, prob=0.30)
    _add_lit_window_patches(ob, x, z, y0 + meters_to_world(180), y0 + meters_to_world(248), 0.235, 0.205, seed=405, floors=6, cols=3, prob=0.30)
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(269), z, 0.040, segs=6, rings=4)

    # Cathay Landmark (212 m): stepped setbacks + mechanical parapet + beacon
    x, z = wgs84_to_world_xz(25.039850, 121.566450)
    y0 = terrain.sample_y(x, z)
    ob.add_box("taipei_modern_white", x, y0 - 0.12, z, 0.28, meters_to_world(160), 0.24, "taipei_roof_concrete")
    _add_frustum_box(ob, "taipei_modern_white", "taipei_roof_concrete", x, z, y0 + meters_to_world(160), y0 + meters_to_world(200), 0.26, 0.22, 0.22, 0.19)
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(200), z, 0.20, meters_to_world(12), 0.17, "taipei_roof_concrete")
    _add_lit_window_patches(ob, x, z, y0 + meters_to_world(28), y0 + meters_to_world(156), 0.28, 0.24, seed=505, floors=12, cols=4, prob=0.30)
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(215), z, 0.038, segs=6, rings=4)

    x, z = wgs84_to_world_xz(25.046280, 121.515000)
    y0 = terrain.sample_y(x, z)
    ob.add_box("taipei_commercial", x, y0 - 0.12, z, 0.28, meters_to_world(180), 0.24, "taipei_roof_concrete")
    ob.add_box("taipei_commercial", x, y0 + meters_to_world(180), z, 0.18, meters_to_world(64), 0.16, "taipei_roof_concrete")
    _add_lit_window_patches(ob, x, z, y0 + meters_to_world(30), y0 + meters_to_world(174), 0.28, 0.24, seed=606, floors=12, cols=4, prob=0.28)

    x, z = wgs84_to_world_xz(25.042200, 121.560000)
    _build_taipei_dome(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.034600, 121.521800)
    _build_cks_memorial(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.078550, 121.526200)
    _build_grand_hotel(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.083600, 121.557200)
    _build_ferris_wheel(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.040000, 121.511900)
    _build_presidential_office(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.047800, 121.517000)
    _build_taipei_main_station(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.084400, 121.524900)
    _build_tpac(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.052600, 121.607900)
    _build_tmc(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.063700, 121.551700)
    _build_songshan_terminal(ob, x, z, terrain.sample_y(x, z))

    return ob.write(out_dir / "landmarks.obj", "Taipei City trademark-free skyline silhouettes (see docs/DATA_LICENSES.md)")
