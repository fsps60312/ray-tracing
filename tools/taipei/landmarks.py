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


def _build_taipei_101(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, y0 - 0.14, y0 + meters_to_world(32), 0.56, 0.56, 0.50, 0.50)
    _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, y0 + meters_to_world(32), y0 + meters_to_world(113), 0.42, 0.42, 0.30, 0.30)
    seg_base = 113.0
    seg_h = 33.8
    for i in range(8):
        sy0 = y0 + meters_to_world(seg_base + i * seg_h)
        sy1 = y0 + meters_to_world(seg_base + (i + 1) * seg_h)
        _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, sy0, sy1, 0.255, 0.255, 0.325, 0.325)
    ob.add_box("taipei_landmark_teal", x, y0 + meters_to_world(383), z, 0.20, meters_to_world(34), 0.20, "taipei_roof_concrete")
    ob.add_box("taipei_landmark_teal", x, y0 + meters_to_world(417), z, 0.12, meters_to_world(32), 0.12, "taipei_roof_concrete")
    ob.add_box("taipei_spire", x, y0 + meters_to_world(449), z, 0.042, meters_to_world(59), 0.042, "taipei_spire")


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
    ob.add_box("taipei_landmark_crimson", x, y0 - 0.16, z, 0.85, meters_to_world(48), 0.30, "taipei_landmark_gold")
    _add_frustum_box(
        ob, "taipei_landmark_gold", "taipei_landmark_gold",
        x, z, y0 + meters_to_world(48), y0 + meters_to_world(74),
        1.02, 0.44, 0.62, 0.08,
    )
    ob.add_box("taipei_landmark_crimson", x - 0.72, y0 - 0.14, z + 0.32, 0.28, meters_to_world(34), 0.24, "taipei_landmark_gold")
    ob.add_box("taipei_landmark_crimson", x + 0.72, y0 - 0.14, z + 0.32, 0.28, meters_to_world(34), 0.24, "taipei_landmark_gold")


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

    x, z = wgs84_to_world_xz(25.034250, 121.567350)
    y0 = terrain.sample_y(x, z)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x, z, y0 - 0.12, y0 + meters_to_world(272), 0.34, 0.28, 0.18, 0.22)

    x, z = wgs84_to_world_xz(25.035900, 121.565300)
    y0 = terrain.sample_y(x, z)
    ob.add_box("taipei_glass_bronze", x, y0 - 0.12, z, 0.26, meters_to_world(190), 0.24, "taipei_roof_concrete")
    ob.add_box("taipei_glass_bronze", x, y0 + meters_to_world(190), z, 0.20, meters_to_world(90), 0.20, "taipei_roof_concrete")

    x, z = wgs84_to_world_xz(25.038750, 121.569400)
    y0 = terrain.sample_y(x, z)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x, z, y0 - 0.12, y0 + meters_to_world(266), 0.32, 0.26, 0.22, 0.20)

    x, z = wgs84_to_world_xz(25.039850, 121.566450)
    y0 = terrain.sample_y(x, z)
    ob.add_box("taipei_modern_white", x, y0 - 0.12, z, 0.28, meters_to_world(212), 0.24, "taipei_roof_concrete")

    x, z = wgs84_to_world_xz(25.046280, 121.515000)
    y0 = terrain.sample_y(x, z)
    ob.add_box("taipei_commercial", x, y0 - 0.12, z, 0.28, meters_to_world(180), 0.24, "taipei_roof_concrete")
    ob.add_box("taipei_commercial", x, y0 + meters_to_world(180), z, 0.18, meters_to_world(64), 0.16, "taipei_roof_concrete")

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
