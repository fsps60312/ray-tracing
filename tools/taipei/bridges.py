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


def is_excluded_by_bridge(x: float, z: float, extra_pad: float = 0.28) -> bool:
    """Return True if (x, z) overlaps a major river bridge corridor/abutment."""
    for _, lat_a, lon_a, lat_b, lon_b, hw, _ in BRIDGES:
        ax, az = wgs84_to_world_xz(lat_a, lon_a)
        bx, bz = wgs84_to_world_xz(lat_b, lon_b)
        ex, ez = bx - ax, bz - az
        l2 = ex * ex + ez * ez
        if l2 < 1e-8:
            continue
        t = max(0.0, min(1.0, ((x - ax) * ex + (z - az) * ez) / l2))
        cx, cz = ax + t * ex, az + t * ez
        if math.hypot(x - cx, z - cz) < (hw + extra_pad):
            return True
    return False


def build_bridges_obj(out_dir: pathlib.Path, terrain: TerrainSampler) -> int:
    ob = ObjBuilder("taipei_city.mtl")

    for _, lat_a, lon_a, lat_b, lon_b, hw, style in BRIDGES:
        ax, az = wgs84_to_world_xz(lat_a, lon_a)
        bx, bz = wgs84_to_world_xz(lat_b, lon_b)
        ex, ez = bx - ax, bz - az
        elen = math.hypot(ex, ez)
        if elen < 1e-4:
            continue
        nl = elen
        ux_n, uz_n = -ez / nl, ex / nl  # unit deck normal
        nx, nz = ux_n * hw, uz_n * hw
        deck_y = max(terrain.sample_y(ax, az), terrain.sample_y(bx, bz), 0.10) + 0.14
        thick = 0.055 if style == "fishhook_red" else 0.05

        p0 = (ax - nx, deck_y, az - nz)
        p1 = (ax + nx, deck_y, az + nz)
        p2 = (bx + nx, deck_y, bz + nz)
        p3 = (bx - nx, deck_y, bz - nz)
        # Road deck top + structural side fascias (crisp white box-girder for Dazhi Bridge)
        side_mat = "taipei_landmark_stone" if style == "fishhook_red" else "taipei_bridge_deck"
        ob.add_quad("taipei_bridge_deck", p0, p1, p2, p3, (0, 0), (1, 0), (1, 1), (0, 1), (0, 1, 0))
        ob.add_quad(side_mat, (p0[0], deck_y - thick, p0[2]), (p3[0], deck_y - thick, p3[2]), p3, p0)
        ob.add_quad(side_mat, (p2[0], deck_y - thick, p2[2]), (p1[0], deck_y - thick, p1[2]), p1, p2)
        ob.add_quad(side_mat, (p3[0], deck_y - thick, p3[2]), (p2[0], deck_y - thick, p2[2]), (p1[0], deck_y - thick, p1[2]), (p0[0], deck_y - thick, p0[2]), normal=(0, -1, 0))

        # Piers
        if style == "fishhook_red":
            # Sculptural flared main pylon pier at t=0.24 + slim approach piers
            px_m, pz_m = ax + ex * 0.24, az + ez * 0.24
            ob.add_box("taipei_landmark_stone", px_m, 0.0, pz_m, hw * 0.72, deck_y - 0.01, hw * 0.62)
            for f in (0.06, 0.80, 0.94):
                px, pz = ax + ex * f, az + ez * f
                ob.add_box("taipei_landmark_stone", px, 0.0, pz, hw * 0.36, deck_y - 0.02, hw * 0.36)
        else:
            for f in (0.2, 0.5, 0.8):
                px = ax + ex * f
                pz = az + ez * f
                ob.add_box("taipei_landmark_stone", px, 0.0, pz, hw * 0.45, deck_y, hw * 0.45)

        # Iconic Dazhi Bridge: asymmetrical tilted crimson fishhook arch (釣竿式斜張橋) + 22 fan stay cables
        if style == "fishhook_red":
            segs = 32
            arch_h = 0.76
            # White crash barriers / guardrails flanking the deck
            for side in (-1.0, 1.0):
                rx0, rz0 = ax + nx * side * 0.96, az + nz * side * 0.96
                rx1, rz1 = bx + nx * side * 0.96, bz + nz * side * 0.96
                ob.add_quad("taipei_landmark_stone", (rx0, deck_y, rz0), (rx1, deck_y, rz1), (rx1, deck_y + 0.028, rz1), (rx0, deck_y + 0.028, rz0))
                ob.add_quad("taipei_landmark_stone", (rx1, deck_y, rz1), (rx0, deck_y, rz0), (rx0, deck_y + 0.028, rz0), (rx1, deck_y + 0.028, rz1))

            def arch_pt(t: float) -> tuple[float, float, float]:
                # Asymmetrical fishhook curve: springs steeply from t=0.20 (north-center pylon),
                # reaches high apex around t=0.38 with outward lateral lean, sweeps down to t=0.82.
                span_t = 0.20 + 0.62 * t
                h_env = math.sin(math.pi * (t ** 0.68))
                hook_lean = 0.085 * math.sin(math.pi * t)
                fwd_skew = -0.14 * math.sin(math.pi * t) * (1.0 - t)
                s_along = span_t + fwd_skew
                return (
                    ax + ex * s_along + ux_n * hook_lean,
                    deck_y + arch_h * h_env,
                    az + ez * s_along + uz_n * hook_lean,
                )

            # Tapered 3D rectangular crimson box-rib arch (4 faces per segment)
            for i in range(segs):
                t0 = i / segs
                t1 = (i + 1) / segs
                p0_a = arch_pt(t0)
                p1_a = arch_pt(t1)
                taper0 = 1.15 - 0.35 * t0
                taper1 = 1.15 - 0.35 * t1
                rw0, rh0 = 0.028 * taper0, 0.036 * taper0
                rw1, rh1 = 0.028 * taper1, 0.036 * taper1
                u0x, u0z = ux_n * rw0, uz_n * rw0
                u1x, u1z = ux_n * rw1, uz_n * rw1
                ob.add_quad("taipei_bridge_arch", (p0_a[0] - u0x, p0_a[1] - rh0, p0_a[2] - u0z), (p1_a[0] - u1x, p1_a[1] - rh1, p1_a[2] - u1z), (p1_a[0] - u1x, p1_a[1] + rh1, p1_a[2] - u1z), (p0_a[0] - u0x, p0_a[1] + rh0, p0_a[2] - u0z))
                ob.add_quad("taipei_bridge_arch", (p1_a[0] + u1x, p1_a[1] - rh1, p1_a[2] + u1z), (p0_a[0] + u0x, p0_a[1] - rh0, p0_a[2] + u0z), (p0_a[0] + u0x, p0_a[1] + rh0, p0_a[2] + u0z), (p1_a[0] + u1x, p1_a[1] + rh1, p1_a[2] + u1z))
                ob.add_quad("taipei_bridge_arch", (p0_a[0] - u0x, p0_a[1] + rh0, p0_a[2] - u0z), (p1_a[0] - u1x, p1_a[1] + rh1, p1_a[2] - u1z), (p1_a[0] + u1x, p1_a[1] + rh1, p1_a[2] + u1z), (p0_a[0] + u0x, p0_a[1] + rh0, p0_a[2] + u0z), normal=(0, 1, 0))
                ob.add_quad("taipei_bridge_arch", (p0_a[0] + u0x, p0_a[1] - rh0, p0_a[2] + u0z), (p1_a[0] + u1x, p1_a[1] - rh1, p1_a[2] + u1z), (p1_a[0] - u1x, p1_a[1] - rh1, p1_a[2] - u1z), (p0_a[0] - u0x, p0_a[1] - rh0, p0_a[2] - u0z), normal=(0, -1, 0))

            # 22 taut white/steel fan stay cables radiating across both sides of the deck
            cable_w = 0.0058
            for c_idx in range(1, 23):
                u_c = (c_idx - 1) / 21.0
                t_arch = 0.12 + 0.76 * u_c
                top = arch_pt(t_arch)
                anchor_t = 0.08 + 0.82 * u_c
                bx_a = ax + ex * anchor_t
                bz_a = az + nz * 0.0 + ez * anchor_t
                for side in (-1.0, 1.0):
                    dx_a = bx_a + nx * side * 0.84
                    dz_a = bz_a + nz * side * 0.84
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

    return ob.write(out_dir / "bridges.obj", "Taipei City 3D river bridges (incl. fishhook Dazhi Bridge)")
