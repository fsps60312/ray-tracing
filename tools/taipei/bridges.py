"""3D river bridges across the Tamsui, Keelung, and Xindian rivers at exact WGS84 coordinates."""

from __future__ import annotations

import math
import pathlib

from .coords import wgs84_to_world_xz
from .geometry import ObjBuilder
from .loaders import TerrainSampler

# (name, lat_a, lon_a, lat_b, lon_b, half_width_world, arch_style)
BRIDGES: tuple[tuple[str, float, float, float, float, float, str], ...] = (
    ("Dazhi Bridge",         25.0794, 121.5443, 25.0729, 121.5442, 0.19, "fishhook_white"),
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
        is_dazhi = style in ("fishhook_white", "fishhook_red")
        thick = 0.048 if is_dazhi else 0.05

        p0 = (ax - nx, deck_y, az - nz)
        p1 = (ax + nx, deck_y, az + nz)
        p2 = (bx + nx, deck_y, bz + nz)
        p3 = (bx - nx, deck_y, bz - nz)
        # Road deck top + structural side fascias (streamlined WHITE box-girder for real Dazhi Bridge)
        side_mat = "taipei_canopy_panel" if is_dazhi else "taipei_bridge_deck"
        top_mat = "taipei_road_arterial_2way"
        v_rep = max(1.0, elen * 3.0)
        ob.add_quad(top_mat, p0, p1, p2, p3, (0.01, 0), (0.99, 0), (0.99, v_rep), (0.01, v_rep), (0, 1, 0))
        ob.add_quad(side_mat, (p0[0], deck_y - thick, p0[2]), (p3[0], deck_y - thick, p3[2]), p3, p0)
        ob.add_quad(side_mat, (p2[0], deck_y - thick, p2[2]), (p1[0], deck_y - thick, p1[2]), p1, p2)
        ob.add_quad(side_mat, (p3[0], deck_y - thick, p3[2]), (p2[0], deck_y - thick, p2[2]), (p1[0], deck_y - thick, p1[2]), (p0[0], deck_y - thick, p0[2]), normal=(0, -1, 0))

        # Piers
        if is_dazhi:
            # Sculptural flared white main river pier at t=0.66 (south-center, closer to Dajia bank) + slim approach piers
            px_m, pz_m = ax + ex * 0.66, az + ez * 0.66
            ob.add_box("taipei_canopy_panel", px_m, 0.0, pz_m, hw * 0.62, deck_y - 0.008, hw * 0.56)
            for f in (0.08, 0.22, 0.86, 0.96):
                px, pz = ax + ex * f, az + ez * f
                ob.add_box("taipei_canopy_panel", px, 0.0, pz, hw * 0.30, deck_y - 0.012, hw * 0.30)
        else:
            # Concrete side parapets/guardrails + central median barrier + evenly spaced piers + warm dusk streetlights
            for side in (-1.0, 1.0):
                rx0, rz0 = ax + nx * side * 0.96, az + nz * side * 0.96
                rx1, rz1 = bx + nx * side * 0.96, bz + nz * side * 0.96
                ob.add_quad("taipei_bridge_deck", (rx0, deck_y, rz0), (rx1, deck_y, rz1), (rx1, deck_y + 0.018, rz1), (rx0, deck_y + 0.018, rz0))
                ob.add_quad("taipei_bridge_deck", (rx1, deck_y, rz1), (rx0, deck_y, rz0), (rx0, deck_y + 0.018, rz0), (rx1, deck_y + 0.018, rz1))
                mx0, mz0 = ax + nx * side * 0.05, az + nz * side * 0.05
                mx1, mz1 = bx + nx * side * 0.05, bz + nz * side * 0.05
                ob.add_quad("taipei_bridge_deck", (mx0, deck_y, mz0), (mx1, deck_y, mz1), (mx1, deck_y + 0.012, mz1), (mx0, deck_y + 0.012, mz0))
            n_piers = max(4, int(elen / 0.85))
            for k in range(1, n_piers):
                f = k / n_piers
                px, pz = ax + ex * f, az + ez * f
                ob.add_box("taipei_landmark_stone", px, 0.0, pz, hw * 0.36, deck_y - 0.010, hw * 0.36)
            n_lamps = max(3, int(elen / 0.70))
            for k in range(1, n_lamps):
                f = k / n_lamps
                lx, lz = ax + ex * f, az + ez * f
                ob.add_box("taipei_pole_metal", lx, deck_y + 0.012, lz, 0.004, 0.055, 0.004)
                ob.add_box("taipei_landmark_glow", lx, deck_y + 0.067, lz, 0.008, 0.006, 0.008)

        # Real-life Dazhi Bridge (釣竿式斜張橋): WHITE cantilevered fishing-rod pylon (69.4 m) +
        # BRIGHT CRIMSON-RED single-plane central fan stay cables (18 front + 7 backstay).
        if is_dazhi:
            segs = 28
            pylon_h = 0.694
            # White pedestrian guardrails flanking both sides of the deck
            for side in (-1.0, 1.0):
                rx0, rz0 = ax + nx * side * 0.96, az + nz * side * 0.96
                rx1, rz1 = bx + nx * side * 0.96, bz + nz * side * 0.96
                ob.add_quad("taipei_canopy_panel", (rx0, deck_y, rz0), (rx1, deck_y, rz1), (rx1, deck_y + 0.024, rz1), (rx0, deck_y + 0.024, rz0))
                ob.add_quad("taipei_canopy_panel", (rx1, deck_y, rz1), (rx0, deck_y, rz0), (rx0, deck_y + 0.024, rz0), (rx1, deck_y + 0.024, rz1))

            # Central concrete median spine separating northbound/southbound lanes
            for side in (-1.0, 1.0):
                mx0, mz0 = ax + nx * side * 0.06, az + nz * side * 0.06
                mx1, mz1 = bx + nx * side * 0.06, bz + nz * side * 0.06
                ob.add_quad("taipei_canopy_panel", (mx0, deck_y, mz0), (mx1, deck_y, mz1), (mx1, deck_y + 0.016, mz1), (mx0, deck_y + 0.016, mz0))

            def pylon_pt(u: float) -> tuple[float, float, float]:
                # Springs from deck center at t=0.66, rises steeply & bends gracefully northward (0.66 -> 0.34),
                # peaking at +0.694 with a tapered free cantilevered tip (does NOT reconnect to deck).
                s_along = 0.66 - 0.32 * (u ** 1.38)
                h = pylon_h * (1.0 - (1.0 - u) ** 1.72)
                return (ax + ex * s_along, deck_y + h, az + ez * s_along)

            # Tapered 3D white steel box-section fishing-rod pylon (28 segments)
            for i in range(segs):
                u0 = i / segs
                u1 = (i + 1) / segs
                p0_a = pylon_pt(u0)
                p1_a = pylon_pt(u1)
                t0 = 1.0 - 0.70 * u0
                t1 = 1.0 - 0.70 * u1
                rw0, rd0 = 0.018 * t0, 0.024 * t0
                rw1, rd1 = 0.018 * t1, 0.024 * t1
                tx_d, tz_d = ex / elen, ez / elen
                # Cross-section corners at segment ends aligned with bridge axis
                def _ring(p, rw, rd):
                    return (
                        (p[0] - ux_n * rw - tx_d * rd, p[1], p[2] - uz_n * rw - tz_d * rd),
                        (p[0] + ux_n * rw - tx_d * rd, p[1], p[2] + uz_n * rw - tz_d * rd),
                        (p[0] + ux_n * rw + tx_d * rd, p[1], p[2] + uz_n * rw + tz_d * rd),
                        (p[0] - ux_n * rw + tx_d * rd, p[1], p[2] - uz_n * rw + tz_d * rd),
                    )
                r0 = _ring(p0_a, rw0, rd0)
                r1 = _ring(p1_a, rw1, rd1)
                for k in range(4):
                    kn = (k + 1) % 4
                    ob.add_quad("taipei_canopy_panel", r0[k], r0[kn], r1[kn], r1[k])
                if i == segs - 1:
                    ob.add_quad("taipei_canopy_panel", r1[0], r1[1], r1[2], r1[3], normal=(0, 1, 0))

            # Helper for crisp double-sided crossed crimson-red stay cable ribbons
            cable_w = 0.0110
            def _add_red_cable(p_bot: tuple[float, float, float], p_top: tuple[float, float, float]) -> None:
                for ox, oz in ((ux_n * cable_w, uz_n * cable_w), (ex / elen * cable_w, ez / elen * cable_w)):
                    q0 = (p_bot[0] - ox, p_bot[1], p_bot[2] - oz)
                    q1 = (p_bot[0] + ox, p_bot[1], p_bot[2] + oz)
                    q2 = (p_top[0] + ox, p_top[1], p_top[2] + oz)
                    q3 = (p_top[0] - ox, p_top[1], p_top[2] - oz)
                    ob.add_quad("taipei_bridge_arch", q0, q1, q2, q3)
                    ob.add_quad("taipei_bridge_arch", q1, q0, q3, q2)

            # 18 taut front stay cables fanning northward from curved pylon spine to central deck median
            for c_idx in range(18):
                fc = c_idx / 17.0
                top = pylon_pt(0.28 + 0.68 * fc)
                t_deck = 0.58 - 0.44 * fc
                _add_red_cable((ax + ex * t_deck, deck_y + 0.012, az + ez * t_deck), top)

            # 7 taut back-stay anchor cables fanning southward from pylon to southern deck median
            for c_idx in range(7):
                fc = c_idx / 6.0
                top = pylon_pt(0.32 + 0.52 * fc)
                t_deck = 0.74 + 0.16 * fc
                _add_red_cable((ax + ex * t_deck, deck_y + 0.012, az + ez * t_deck), top)

    return ob.write(out_dir / "bridges.obj", "Taipei City 3D river bridges (incl. fishhook Dazhi Bridge)")
