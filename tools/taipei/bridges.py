"""3D river bridges across the Tamsui, Keelung, and Xindian rivers at exact WGS84 coordinates."""

from __future__ import annotations

import math
import pathlib

from .coords import wgs84_to_world_xz
from .geometry import ObjBuilder
from .loaders import TerrainSampler

# (name, lat_a, lon_a, lat_b, lon_b, half_width_world, arch_style)
BRIDGES: tuple[tuple[str, float, float, float, float, float, str], ...] = (
    ("Dazhi Bridge",         25.0772, 121.5472, 25.0725, 121.5458, 0.16, "fishhook_red"),
    ("Taipei Bridge",        25.0633, 121.5030, 25.0636, 121.5082, 0.16, "none"),
    ("Zhongxiao Bridge",     25.0507, 121.4980, 25.0496, 121.5038, 0.20, "none"),
    ("Zhongxing Bridge",     25.0428, 121.4960, 25.0420, 121.5020, 0.16, "none"),
    ("Huazhong Bridge",      25.0170, 121.4920, 25.0176, 121.4988, 0.16, "none"),
    ("Minquan Bridge",       25.0672, 121.5648, 25.0642, 121.5678, 0.16, "none"),
    ("MacArthur 2nd Bridge", 25.0598, 121.5690, 25.0574, 121.5734, 0.15, "none"),
    ("MacArthur 1st Bridge", 25.0580, 121.5736, 25.0560, 121.5784, 0.16, "none"),
    ("Chenggong Bridge",     25.0590, 121.5892, 25.0568, 121.5920, 0.15, "none"),
)


def build_bridges_obj(out_dir: pathlib.Path, terrain: TerrainSampler) -> int:
    ob = ObjBuilder("taipei_city.mtl")

    for _, lat_a, lon_a, lat_b, lon_b, hw, style in BRIDGES:
        ax, az = wgs84_to_world_xz(lat_a, lon_a)
        bx, bz = wgs84_to_world_xz(lat_b, lon_b)
        ex, ez = bx - ax, bz - az
        elen = math.hypot(ex, ez)
        if elen < 1e-4:
            continue
        nx, nz = -ez / elen * hw, ex / elen * hw
        deck_y = max(terrain.sample_y(ax, az), terrain.sample_y(bx, bz), 0.10) + 0.14
        thick = 0.05

        p0 = (ax - nx, deck_y, az - nz)
        p1 = (ax + nx, deck_y, az + nz)
        p2 = (bx + nx, deck_y, bz + nz)
        p3 = (bx - nx, deck_y, bz - nz)
        # Road deck top + sides
        ob.add_quad("taipei_bridge_deck", p0, p1, p2, p3, (0, 0), (1, 0), (1, 1), (0, 1), (0, 1, 0))
        ob.add_quad("taipei_bridge_deck", (p0[0], deck_y - thick, p0[2]), (p3[0], deck_y - thick, p3[2]), p3, p0)
        ob.add_quad("taipei_bridge_deck", (p2[0], deck_y - thick, p2[2]), (p1[0], deck_y - thick, p1[2]), p1, p2)

        # Piers
        for f in (0.2, 0.5, 0.8):
            px = ax + ex * f
            pz = az + ez * f
            ob.add_box("taipei_landmark_stone", px, 0.0, pz, hw * 0.45, deck_y, hw * 0.45)

        # Iconic crimson tilted fishhook arch + 16 taut stay cables for Dazhi Bridge
        if style == "fishhook_red":
            segs = 24
            arch_h = 0.74
            tilt_x = -0.05
            tilt_z = 0.015
            # Guardrails flanking the deck
            for side in (-1.0, 1.0):
                rx0, rz0 = ax + nx * side * 0.96, az + nz * side * 0.96
                rx1, rz1 = bx + nx * side * 0.96, bz + nz * side * 0.96
                ob.add_quad("taipei_landmark_stone", (rx0, deck_y, rz0), (rx1, deck_y, rz1), (rx1, deck_y + 0.025, rz1), (rx0, deck_y + 0.025, rz0))

            def arch_pt(t: float) -> tuple[float, float, float]:
                s = math.sin(math.pi * t)
                return (
                    ax + ex * (0.10 + 0.80 * t) + tilt_x * s,
                    deck_y + arch_h * s,
                    az + ez * (0.10 + 0.80 * t) + tilt_z * s,
                )

            # 3D rectangular box-rib arch (4 faces per segment)
            r_half_w = 0.026
            r_half_h = 0.032
            for i in range(segs):
                p0 = arch_pt(i / segs)
                p1 = arch_pt((i + 1) / segs)
                # Offset cross-section perpendicular along bridge normal (nx, nz) normalized
                nl = max(math.hypot(nx, nz), 1e-6)
                ux, uz = nx / nl * r_half_w, nz / nl * r_half_w
                ob.add_quad("taipei_bridge_arch", (p0[0] - ux, p0[1] - r_half_h, p0[2] - uz), (p1[0] - ux, p1[1] - r_half_h, p1[2] - uz), (p1[0] - ux, p1[1] + r_half_h, p1[2] - uz), (p0[0] - ux, p0[1] + r_half_h, p0[2] - uz))
                ob.add_quad("taipei_bridge_arch", (p1[0] + ux, p1[1] - r_half_h, p1[2] + uz), (p0[0] + ux, p0[1] - r_half_h, p0[2] + uz), (p0[0] + ux, p0[1] + r_half_h, p0[2] + uz), (p1[0] + ux, p1[1] + r_half_h, p1[2] + uz))
                ob.add_quad("taipei_bridge_arch", (p0[0] - ux, p0[1] + r_half_h, p0[2] - uz), (p1[0] - ux, p1[1] + r_half_h, p1[2] - uz), (p1[0] + ux, p1[1] + r_half_h, p1[2] + uz), (p0[0] + ux, p0[1] + r_half_h, p0[2] + uz), normal=(0, 1, 0))
                ob.add_quad("taipei_bridge_arch", (p0[0] + ux, p0[1] - r_half_h, p0[2] + uz), (p1[0] + ux, p1[1] - r_half_h, p1[2] + uz), (p1[0] - ux, p1[1] - r_half_h, p1[2] - uz), (p0[0] - ux, p0[1] - r_half_h, p0[2] - uz), normal=(0, -1, 0))

            # 16 taut white/steel fan stay cables connecting arch to deck
            cable_w = 0.0065
            for c_idx in range(1, 17):
                t = c_idx / 17.0
                top = arch_pt(t)
                anchor_t = 0.08 + 0.84 * t
                bx_a = ax + ex * anchor_t
                bz_a = az + ez * anchor_t
                for side in (-1.0, 1.0):
                    dx_a = bx_a + nx * side * 0.82
                    dz_a = bz_a + nz * side * 0.82
                    ob.add_quad(
                        "taipei_spire",
                        (dx_a - cable_w, deck_y, dz_a),
                        (dx_a + cable_w, deck_y, dz_a),
                        (top[0] + cable_w, top[1], top[2]),
                        (top[0] - cable_w, top[1], top[2]),
                    )
                    ob.add_quad(
                        "taipei_spire",
                        (dx_a + cable_w, deck_y, dz_a),
                        (dx_a - cable_w, deck_y, dz_a),
                        (top[0] - cable_w, top[1], top[2]),
                        (top[0] + cable_w, top[1], top[2]),
                    )

    return ob.write(out_dir / "bridges.obj", "Taipei City 3D river bridges (incl. Dazhi Bridge)")
