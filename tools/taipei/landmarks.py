"""Trademark-free architectural silhouettes for Taipei skyline landmarks at exact WGS84 coordinates."""

from __future__ import annotations

import math

from .coords import meters_to_world, wgs84_to_world_xz
from .geometry import ObjBuilder
from .heroes.registry import landmark_exclusions
from .loaders import TerrainSampler

# SSOT projection from tools/taipei/heroes/registry.py (name, lat, lon, exclusion_radius_world)
LANDMARK_EXCLUSIONS: tuple[tuple[str, float, float, float], ...] = landmark_exclusions()


def is_excluded_by_landmark(x: float, z: float) -> bool:
    for _, lat, lon, r in LANDMARK_EXCLUSIONS:
        lx, lz = wgs84_to_world_xz(lat, lon)
        if math.hypot(x - lx, z - lz) < r:
            return True
    return False


def is_excluded_from_park_trees(x: float, z: float) -> bool:
    """Exclude landmark footprints plus the open Liberty Square granite plaza & Beimen plaza from random park trees."""
    if is_excluded_by_landmark(x, z):
        return True
    # Central Liberty Square granite plaza axis between Paifang & CKS Hall (leaves perimeter gardens forested!)
    px, pz = wgs84_to_world_xz(25.036650, 121.517720)
    hx, hz = wgs84_to_world_xz(25.034810, 121.521520)
    yaw = math.atan2(hz - pz, hx - px)
    axis_len = math.hypot(hx - px, hz - pz)
    dx, dz = x - px, z - pz
    c, s = math.cos(-yaw), math.sin(-yaw)
    lx = dx * c - dz * s
    lz = dx * s + dz * c
    if -0.45 <= lx <= axis_len + 0.65 and abs(lz) <= 1.45:
        return True
    # Beimen open stone plaza apron
    bx, bz = wgs84_to_world_xz(25.047720, 121.511210)
    if math.hypot(x - bx, z - bz) < 0.42:
        return True
    # Dazhi Bridge approach & main sightline lawn corridor (keep iconic Grand Hotel view unobstructed)
    if 26.8 <= x <= 34.5 and -32.2 <= z <= -28.2:
        return True
    # Sun Yat-sen Memorial Hall front plaza apron (keep NW->SE Taipei 101 axis unobstructed)
    sx, sz = wgs84_to_world_xz(25.040000, 121.560200)
    if math.hypot(x - sx, z - sz) < 0.85:
        return True
    # Longshan Temple compact granite forecourt
    lx, lz = wgs84_to_world_xz(25.037200, 121.499900)
    if math.hypot(x - lx, z - lz) < 0.55:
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
            n00 = (cp0 * math.cos(a0), sp0, cp0 * math.sin(a0))
            n10 = (cp0 * math.cos(a1), sp0, cp0 * math.sin(a1))
            n11 = (cp1 * math.cos(a1), sp1, cp1 * math.sin(a1))
            n01 = (cp1 * math.cos(a0), sp1, cp1 * math.sin(a0))
            v00 = (cx + radius * n00[0], cy + radius * n00[1], cz + radius * n00[2])
            v10 = (cx + radius * n10[0], cy + radius * n10[1], cz + radius * n10[2])
            v11 = (cx + radius * n11[0], cy + radius * n11[1], cz + radius * n11[2])
            v01 = (cx + radius * n01[0], cy + radius * n01[1], cz + radius * n01[2])
            ob.add_quad(mat, v00, v10, v11, v01, normals=(n00, n10, n11, n01))


def _build_taipei_101(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, y0 - 0.14, y0 + meters_to_world(32), 0.56, 0.56, 0.50, 0.50)
    _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, y0 + meters_to_world(32), y0 + meters_to_world(113), 0.42, 0.42, 0.30, 0.30)
    seg_base = 113.0
    seg_h = 33.8
    for i in range(8):
        sy0 = y0 + meters_to_world(seg_base + i * seg_h)
        sy1 = y0 + meters_to_world(seg_base + (i + 1) * seg_h)
        _add_frustum_box(ob, "taipei_landmark_teal", "taipei_roof_concrete", x, z, sy0, sy1, 0.255, 0.255, 0.325, 0.325)
        # Warm golden architectural uplight trim band beneath each bamboo-box eave
        ob.add_box("taipei_landmark_glow", x, sy1 - meters_to_world(2.6), z, 0.332, meters_to_world(2.4), 0.332, "taipei_landmark_glow")
    # Glowing observation-deck crown band + upper turret + spire + red aviation beacon
    ob.add_box("taipei_landmark_teal", x, y0 + meters_to_world(383), z, 0.20, meters_to_world(34), 0.20, "taipei_roof_concrete")
    ob.add_box("taipei_landmark_glow", x, y0 + meters_to_world(383), z, 0.214, meters_to_world(6.0), 0.214, "taipei_landmark_glow")
    ob.add_box("taipei_landmark_teal", x, y0 + meters_to_world(417), z, 0.12, meters_to_world(32), 0.12, "taipei_roof_concrete")
    ob.add_box("taipei_spire", x, y0 + meters_to_world(449), z, 0.042, meters_to_world(59), 0.042, "taipei_spire")
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(508), z, 0.048, segs=6, rings=4)


def _build_taipei_dome(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Smooth 32-seg x 4-ring titanium elliptical dome with exact outward ellipsoidal vertex normals
    segs = 32
    rings = 4
    rx, rz = 1.25, 0.90
    y_wall = y0 + meters_to_world(26.0)
    y_top = y0 + meters_to_world(68.0)
    dh = y_top - y_wall

    def _norm3(nx: float, ny: float, nz: float) -> tuple[float, float, float]:
        ln = math.sqrt(nx * nx + ny * ny + nz * nz)
        return (nx / ln, ny / ln, nz / ln) if ln > 1e-8 else (0.0, 1.0, 0.0)

    def _dome_pt_n(a: float, phi: float) -> tuple[tuple[float, float, float], tuple[float, float, float]]:
        cp, sp = math.cos(phi), math.sin(phi)
        ca, sa = math.cos(a), math.sin(a)
        pt = (x + rx * cp * ca, y_wall + dh * sp, z + rz * cp * sa)
        n = _norm3((cp * ca) / rx, sp / max(dh, 1e-4), (cp * sa) / rz)
        return pt, n

    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi
        a1 = ((i + 1) / segs) * 2.0 * math.pi
        ca0, sa0 = math.cos(a0), math.sin(a0)
        ca1, sa1 = math.cos(a1), math.sin(a1)
        nw0 = _norm3(ca0 / rx, 0.0, sa0 / rz)
        nw1 = _norm3(ca1 / rx, 0.0, sa1 / rz)
        p0 = (x + rx * ca0, y0 - 0.12, z + rz * sa0)
        p1 = (x + rx * ca1, y0 - 0.12, z + rz * sa1)
        p2 = (x + rx * ca1, y_wall, z + rz * sa1)
        p3 = (x + rx * ca0, y_wall, z + rz * sa0)
        ob.add_quad("taipei_landmark_stone", p0, p1, p2, p3, normals=(nw0, nw1, nw1, nw0))
        for r in range(rings):
            ph0 = (r / rings) * (math.pi * 0.5)
            ph1 = ((r + 1) / rings) * (math.pi * 0.5)
            v00, n00 = _dome_pt_n(a0, ph0)
            v10, n10 = _dome_pt_n(a1, ph0)
            if r + 1 < rings:
                v11, n11 = _dome_pt_n(a1, ph1)
                v01, n01 = _dome_pt_n(a0, ph1)
                ob.add_quad("taipei_dome_shell", v00, v10, v11, v01, normals=(n00, n10, n11, n01))
            else:
                ob.add_tri("taipei_dome_shell", v00, v10, (x, y_top, z), normals=(n00, n10, (0.0, 1.0, 0.0)))


class _RotObj:
    """Emit axis-aligned local boxes/frustums rotated around (cx, cz) by yaw_rad (+X toward +yaw in XZ)."""

    def __init__(self, ob: ObjBuilder, cx: float, cz: float, yaw_rad: float) -> None:
        self.ob = ob
        self.cx = cx
        self.cz = cz
        self.c = math.cos(yaw_rad)
        self.s = math.sin(yaw_rad)

    def pt(self, lx: float, ly: float, lz: float) -> tuple[float, float, float]:
        return (self.cx + lx * self.c - lz * self.s, ly, self.cz + lx * self.s + lz * self.c)

    def frustum(
        self,
        mat: str,
        roof_mat: str,
        lx: float,
        lz: float,
        y0: float,
        y1: float,
        hx0: float,
        hz0: float,
        hx1: float,
        hz1: float,
        cap_bot: bool = False,
    ) -> None:
        b = [
            self.pt(lx - hx0, y0, lz + hz0),
            self.pt(lx + hx0, y0, lz + hz0),
            self.pt(lx + hx0, y0, lz - hz0),
            self.pt(lx - hx0, y0, lz - hz0),
        ]
        t = [
            self.pt(lx - hx1, y1, lz + hz1),
            self.pt(lx + hx1, y1, lz + hz1),
            self.pt(lx + hx1, y1, lz - hz1),
            self.pt(lx - hx1, y1, lz - hz1),
        ]
        sv = max(0.5, (y1 - y0) * 3.0)
        for i in range(4):
            ni = (i + 1) % 4
            self.ob.add_quad(mat, b[i], b[ni], t[ni], t[i], (0, 0), (1.2, 0), (1.2, sv), (0, sv))
        self.ob.add_quad(roof_mat, t[0], t[1], t[2], t[3], (0, 0), (1, 0), (1, 1), (0, 1), (0, 1, 0))
        if cap_bot:
            self.ob.add_quad(roof_mat, b[3], b[2], b[1], b[0], (0, 0), (1, 0), (1, 1), (0, 1), (0, -1, 0))

    def box(
        self,
        mat: str,
        lx: float,
        y0: float,
        lz: float,
        hx: float,
        h: float,
        hz: float,
        roof_mat: str | None = None,
        cap_bot: bool = False,
    ) -> None:
        self.frustum(mat, roof_mat or mat, lx, lz, y0, y0 + h, hx, hz, hx, hz, cap_bot=cap_bot)


def _build_palace_hall(ro: _RotObj, lx: float, lz: float, y0: float) -> None:
    """Twin National Concert Hall / National Theater palace silhouette (white base, crimson colonnade, gold double-eave roof)."""
    yp = y0 + meters_to_world(6.0)
    # Grand white marble terrace podium
    ro.box("taipei_landmark_stone", lx, y0 - 0.14, lz, 0.42, meters_to_world(6.0) + 0.14, 0.28, "taipei_plaza_stone")
    # Recessed dark-shadowed interior portico core
    wall_h = meters_to_world(13.0)
    ro.box("taipei_pole_metal", lx, yp, lz, 0.30, wall_h, 0.16, "taipei_landmark_crimson")
    # Perimeter vermilion-crimson colonnade (8 along long sides, 5 on ends)
    for k in range(8):
        ox = -0.34 + k * (0.68 / 7.0)
        ro.box("taipei_landmark_crimson", lx + ox, yp, lz - 0.205, 0.015, wall_h, 0.015)
        ro.box("taipei_landmark_crimson", lx + ox, yp, lz + 0.205, 0.015, wall_h, 0.015)
    for k in range(1, 4):
        oz = -0.205 + k * (0.410 / 4.0)
        ro.box("taipei_landmark_crimson", lx - 0.34, yp, lz + oz, 0.015, wall_h, 0.015)
        ro.box("taipei_landmark_crimson", lx + 0.34, yp, lz + oz, 0.015, wall_h, 0.015)
    # Warm golden-red entablature frieze
    ro.box("taipei_landmark_crimson", lx, yp + wall_h - meters_to_world(1.8), lz, 0.36, meters_to_world(1.8), 0.22, "taipei_landmark_gold")
    # Sweeping double-eave golden-yellow glazed palace roof
    ro.frustum("taipei_landmark_gold", "taipei_landmark_gold", lx, lz, yp + wall_h, yp + wall_h + meters_to_world(8.0), 0.48, 0.34, 0.34, 0.22)
    ro.box("taipei_landmark_crimson", lx, yp + wall_h + meters_to_world(8.0), lz, 0.30, meters_to_world(3.0), 0.18, "taipei_landmark_gold")
    ro.frustum("taipei_landmark_gold", "taipei_landmark_gold", lx, lz, yp + wall_h + meters_to_world(11.0), yp + wall_h + meters_to_world(20.0), 0.42, 0.28, 0.22, 0.03)
    ro.box("taipei_landmark_gold", lx, yp + wall_h + meters_to_world(20.0), lz, 0.24, meters_to_world(1.2), 0.035)


def _build_paifang_on(ro: _RotObj, lx: float, lz: float, y_plaza: float) -> None:
    """Liberty Square 5-Bay White Marble & Sapphire-Blue Archway (Paifang)."""
    piers = (
        (-0.34, 0.015, meters_to_world(11.5)),
        (-0.22, 0.017, meters_to_world(14.5)),
        (-0.10, 0.020, meters_to_world(18.5)),
        (0.10, 0.020, meters_to_world(18.5)),
        (0.22, 0.017, meters_to_world(14.5)),
        (0.34, 0.015, meters_to_world(11.5)),
    )
    for lz_p, hz_p, hp in piers:
        ro.box("taipei_landmark_stone", lx, y_plaza - 0.02, lz + lz_p, 0.024, hp + 0.02, hz_p, "taipei_landmark_stone")
    ro.box("taipei_landmark_crimson", lx, y_plaza + meters_to_world(15.2), lz, 0.034, meters_to_world(2.4), 0.125, "taipei_landmark_stone")
    ro.box("taipei_landmark_gold", lx - 0.036, y_plaza + meters_to_world(15.6), lz, 0.006, meters_to_world(1.8), 0.068)
    ro.frustum("taipei_landmark_roof_blue", "taipei_landmark_roof_blue", lx, lz, y_plaza + meters_to_world(17.6), y_plaza + meters_to_world(21.4), 0.068, 0.155, 0.022, 0.105, cap_bot=True)
    ro.box("taipei_landmark_stone", lx, y_plaza + meters_to_world(21.4), lz, 0.032, meters_to_world(2.0), 0.105)
    ro.frustum("taipei_landmark_roof_blue", "taipei_landmark_roof_blue", lx, lz, y_plaza + meters_to_world(23.4), y_plaza + meters_to_world(27.2), 0.072, 0.145, 0.012, 0.088, cap_bot=True)
    for side in (-1.0, 1.0):
        ro.box("taipei_landmark_crimson", lx, y_plaza + meters_to_world(12.2), lz + side * 0.16, 0.028, meters_to_world(1.8), 0.065)
        ro.frustum("taipei_landmark_roof_blue", "taipei_landmark_roof_blue", lx, lz + side * 0.16, y_plaza + meters_to_world(14.0), y_plaza + meters_to_world(17.0), 0.056, 0.080, 0.016, 0.048, cap_bot=True)
        ro.box("taipei_landmark_crimson", lx, y_plaza + meters_to_world(9.6), lz + side * 0.28, 0.026, meters_to_world(1.6), 0.062)
        ro.frustum("taipei_landmark_roof_blue", "taipei_landmark_roof_blue", lx, lz + side * 0.28, y_plaza + meters_to_world(11.2), y_plaza + meters_to_world(13.8), 0.050, 0.078, 0.014, 0.045, cap_bot=True)


def _build_cks_hall_on(ro: _RotObj, ob: ObjBuilder, lx: float, lz: float, hx: float, hz: float, yh: float) -> None:
    """Chiang Kai-shek Memorial Hall (tiered white marble base, 89-step stair, octagonal blue roof)."""
    ro.box("taipei_landmark_stone", lx, yh - 0.12, lz, 0.62, meters_to_world(5.0) + 0.12, 0.62, "taipei_landmark_stone")
    ro.box("taipei_landmark_stone", lx, yh + meters_to_world(5.0), lz, 0.50, meters_to_world(5.0), 0.50, "taipei_landmark_stone")
    ro.box("taipei_landmark_stone", lx, yh + meters_to_world(10.0), lz, 0.40, meters_to_world(5.0), 0.40, "taipei_landmark_stone")
    steps = 10
    for s_i in range(steps):
        ft = s_i / steps
        sx = lx - 0.88 + ft * 0.48
        sh = meters_to_world(1.5 + 13.5 * ft)
        ro.box("taipei_landmark_stone", sx, yh, lz, 0.030, sh, 0.22, "taipei_landmark_stone")
    for side in (-1.0, 1.0):
        ro.frustum("taipei_landmark_stone", "taipei_landmark_stone", lx - 0.64, lz + side * 0.235, yh, yh + meters_to_world(15.5), 0.26, 0.022, 0.06, 0.022)
    yc = yh + meters_to_world(15.0)
    ro.box("taipei_landmark_stone", lx, yc, lz, 0.31, meters_to_world(28.0), 0.31, "taipei_landmark_stone")
    ro.box("taipei_pole_metal", lx - 0.312, yc + meters_to_world(1.0), lz, 0.012, meters_to_world(14.5), 0.12)
    ro.box("taipei_landmark_crimson", lx, yc + meters_to_world(26.2), lz, 0.33, meters_to_world(2.0), 0.33, "taipei_landmark_gold")
    y_eave = yc + meters_to_world(28.0)
    y_mid = yc + meters_to_world(37.5)
    y_apex = yc + meters_to_world(61.0)
    segs = 8
    r_lo0, r_lo1 = 0.56, 0.40
    r_hi0 = 0.46
    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi + math.pi / 8.0
        a1 = ((i + 1) / segs) * 2.0 * math.pi + math.pi / 8.0
        p0 = (hx + r_lo0 * math.cos(a0), y_eave, hz + r_lo0 * math.sin(a0))
        p1 = (hx + r_lo0 * math.cos(a1), y_eave, hz + r_lo0 * math.sin(a1))
        q1 = (hx + r_lo1 * math.cos(a1), y_mid, hz + r_lo1 * math.sin(a1))
        q0 = (hx + r_lo1 * math.cos(a0), y_mid, hz + r_lo1 * math.sin(a0))
        ob.add_quad("taipei_landmark_roof_blue", p0, p1, q1, q0)
        u0 = (hx + r_hi0 * math.cos(a0), y_mid - meters_to_world(1.0), hz + r_hi0 * math.sin(a0))
        u1 = (hx + r_hi0 * math.cos(a1), y_mid - meters_to_world(1.0), hz + r_hi0 * math.sin(a1))
        ob.add_tri("taipei_landmark_roof_blue", u0, u1, (hx, y_apex, hz))
    ro.box("taipei_landmark_gold", lx, y_apex - meters_to_world(1.0), lz, 0.025, meters_to_world(5.0), 0.025)


def _build_cks_complex(ob: ObjBuilder, terrain: TerrainSampler) -> None:
    """Liberty Square Paifang + granite plaza + twin gold-roof halls + white/blue CKS Memorial Hall."""
    px, pz = wgs84_to_world_xz(25.036650, 121.517720)
    hx, hz = wgs84_to_world_xz(25.034810, 121.521520)
    yaw = math.atan2(hz - pz, hx - px)
    axis_len = math.hypot(hx - px, hz - pz)
    y_base = min(terrain.sample_y(px, pz), terrain.sample_y(hx, hz))
    y_plaza = y_base + 0.008

    ro = _RotObj(ob, px, pz, yaw)
    ro.box("taipei_plaza_stone", axis_len * 0.50, y_base - 0.12, 0.0, axis_len * 0.58, 0.128, 1.38, "taipei_plaza_stone")
    ro.box("taipei_landmark_stone", axis_len * 0.48, y_plaza + 0.002, 0.0, axis_len * 0.46, 0.004, 0.26, "taipei_landmark_stone")
    _build_paifang_on(ro, 0.0, 0.0, y_plaza)
    _build_palace_hall(ro, axis_len * 0.44, -0.82, y_plaza)
    _build_palace_hall(ro, axis_len * 0.44, +0.82, y_plaza)
    _build_cks_hall_on(ro, ob, axis_len, 0.0, hx, hz, y_plaza)


def _build_beimen_gate_at(ob: ObjBuilder, x: float, z: float, y0: float, yaw_deg: float = 22.0) -> None:
    """Beimen (North Gate / 承恩門, 1884 Qing Dynasty): stone arch base, red-brick blockhouse & Minnan roof."""
    ro = _RotObj(ob, x, z, math.radians(yaw_deg))
    ro.box("taipei_plaza_stone", 0.0, y0 - 0.10, 0.0, 0.30, 0.104, 0.24, "taipei_plaza_stone")
    ro.box("taipei_curb", 0.0, y0 + 0.004, -0.235, 0.30, 0.003, 0.008)
    ro.box("taipei_curb", 0.0, y0 + 0.004, +0.235, 0.30, 0.003, 0.008)
    yg = y0 + 0.004
    h_base = meters_to_world(5.4)
    h_arch = meters_to_world(3.9)
    ro.box("taipei_curb", 0.0, yg, -0.056, 0.075, h_base, 0.034, "taipei_curb")
    ro.box("taipei_curb", 0.0, yg, +0.056, 0.075, h_base, 0.034, "taipei_curb")
    ro.box("taipei_curb", 0.0, yg + h_arch, 0.0, 0.075, h_base - h_arch, 0.026, "taipei_landmark_stone")
    ro.box("taipei_landmark_stone", -0.076, yg + h_arch + meters_to_world(0.25), 0.0, 0.004, meters_to_world(0.9), 0.022)
    y_up = yg + h_base
    h_up = meters_to_world(4.8)
    ro.box("taipei_beimen_brick", 0.0, y_up, 0.0, 0.068, h_up, 0.083, "taipei_station_roof")
    for sgn in (-1.0, 1.0):
        wx_f = sgn * 0.0688
        wx_c = sgn * 0.0712
        for wz in (-0.044, 0.0, 0.044):
            wy = y_up + meters_to_world(2.1 if wz != 0.0 else 2.6)
            ro.box("taipei_landmark_stone", wx_f, wy - 0.007, wz, 0.0020, 0.014, 0.009)
            ro.box("taipei_signal_body", wx_c, wy - 0.0045, wz, 0.0012, 0.009, 0.006)
    ro.box("taipei_landmark_crimson", 0.0, y_up + h_up - meters_to_world(0.7), 0.0, 0.072, meters_to_world(0.7), 0.088)
    y_eave = y_up + h_up
    ro.frustum("taipei_station_roof", "taipei_station_roof", 0.0, 0.0, y_eave, y_eave + meters_to_world(4.6), 0.105, 0.120, 0.016, 0.088, cap_bot=True)
    ro.box("taipei_landmark_stone", 0.0, y_eave + meters_to_world(4.5), 0.0, 0.012, meters_to_world(0.55), 0.092)


def _build_beimen_gate(ob: ObjBuilder, terrain: TerrainSampler) -> None:
    x, z = wgs84_to_world_xz(25.047720, 121.511210)
    _build_beimen_gate_at(ob, x, z, terrain.sample_y(x, z), yaw_deg=22.0)


def _build_dadaocheng_wharf(ob: ObjBuilder, terrain: TerrainSampler) -> None:
    """Dadaocheng Wharf timber boardwalk deck + colorful PIER5 shipping containers on Tamsui bank."""
    cx, cz = -9.72, -8.85
    y_w = min(terrain.sample_y(cx, cz), 0.14) + 0.016
    yd = y_w + 0.008
    ro = _RotObj(ob, cx, cz, math.radians(-22.0))
    # Sleek flush timber boardwalk deck extending along Tamsui shoreline
    ro.box("taipei_pier_wood", 0.0, y_w - 0.008, 0.0, 0.11, 0.016, 0.44, "taipei_pier_wood")
    # 5 stacked colorful PIER5 shipping containers with warm serving-window light strips
    containers = (
        ("taipei_landmark_crimson", 0.02, yd, -0.24, 0.026, 0.028, 0.062),
        ("taipei_container_teal",   0.03, yd, -0.09, 0.026, 0.028, 0.062),
        ("taipei_landmark_gold",    0.02, yd, +0.07, 0.026, 0.028, 0.062),
        ("taipei_container_navy",   0.025, yd + 0.028, -0.15, 0.026, 0.028, 0.058),
        ("taipei_landmark_stone",   0.025, yd + 0.028, +0.03, 0.026, 0.028, 0.058),
    )
    for mat, lx, ly, lz, hx, hh, hz in containers:
        ro.box(mat, lx, ly, lz, hx, hh, hz, mat)
        ro.box("taipei_landmark_glow", lx - hx - 0.002, ly + 0.008, lz, 0.002, 0.010, hz * 0.72)
        if lz < -0.10:
            ro.box("taipei_landmark_glow", lx, ly + 0.008, lz - hz - 0.002, hx * 0.65, 0.010, 0.002)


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
    # Beige travertine colonnade base + dark recessed entrance bays + dark timber fascia
    ob.add_box("taipei_landmark_stone", x, y0 - 0.12, z, 0.82, meters_to_world(21), 0.58, "taipei_landmark_stone")
    ob.add_box("taipei_pole_metal", x, y0 + meters_to_world(2.0), z, 0.83, meters_to_world(7.5), 0.34, "taipei_pole_metal")
    ob.add_box("taipei_pole_metal", x, y0 + meters_to_world(2.0), z, 0.42, meters_to_world(7.5), 0.59, "taipei_pole_metal")
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(9.5), z, 0.85, meters_to_world(1.8), 0.61, "taipei_landmark_stone")
    ob.add_box("taipei_pole_metal", x, y0 + meters_to_world(19.5), z, 0.88, meters_to_world(2.6), 0.64, "taipei_pole_metal")
    # Iconic double-eave terracotta hipped palace roof (重簷廡殿頂)
    _add_frustum_box(
        ob, "taipei_station_roof", "taipei_station_roof",
        x, z, y0 + meters_to_world(22.1), y0 + meters_to_world(30.5),
        1.04, 0.78, 0.78, 0.52,
    )
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(30.5), z, 0.70, meters_to_world(3.2), 0.44, "taipei_pole_metal")
    _add_frustum_box(
        ob, "taipei_station_roof", "taipei_station_roof",
        x, z, y0 + meters_to_world(33.7), y0 + meters_to_world(44.5),
        0.84, 0.58, 0.46, 0.14,
    )
    ob.add_box("taipei_landmark_gold", x, y0 + meters_to_world(44.5), z, 0.48, meters_to_world(1.1), 0.06, "taipei_landmark_gold")


def _build_tpac(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Taipei Performing Arts Center (Shilin): corrugated frosted-glass cube + cantilevered silver sphere + west box
    ob.add_box("taipei_pole_metal", x, y0 - 0.12, z, 0.22, meters_to_world(12), 0.22, "taipei_roof_concrete")
    ob.add_box("taipei_canopy_panel", x, y0 + meters_to_world(10), z, 0.26, meters_to_world(38), 0.28, "taipei_roof_concrete")
    # Cantilevered west rectangular auditorium (Blue Box / Super Theater)
    ob.add_box("taipei_pole_metal", x - 0.20, y0 + meters_to_world(16), z - 0.04, 0.20, meters_to_world(18), 0.18, "taipei_roof_concrete")
    # Iconic cantilevered silver sphere (Grand Theater, ~35 m diameter) protruding boldly toward SE plaza
    _add_sphere(ob, "taipei_dome_shell", x + 0.14, y0 + meters_to_world(24), z + 0.24, 0.175, segs=24, rings=14)


def _build_sys_memorial(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Sun Yat-sen Memorial Hall (國父紀念館): Wang Da-hong modernist white colonnade + sweeping golden roof + NW reflecting pool
    ob.add_box("taipei_plaza_stone", x, y0 - 0.12, z, 0.58, meters_to_world(3.2) + 0.12, 0.52, "taipei_plaza_stone")
    ob.add_box("taipei_pole_metal", x, y0 + meters_to_world(3.2), z, 0.38, meters_to_world(16.5), 0.34, "taipei_roof_concrete")
    # Crisp white concrete modernist perimeter columns (8 front/back, 6 sides) + upper stone cornice
    y_col0 = y0 + meters_to_world(3.2)
    h_col = meters_to_world(16.8)
    for i in range(8):
        ox = -0.46 + i * (0.92 / 7.0)
        for sz in (-0.42, 0.42):
            ob.add_box("taipei_landmark_stone", x + ox, y_col0, z + sz, 0.018, h_col, 0.018, "taipei_landmark_stone")
    for j in range(1, 5):
        oz = -0.42 + j * (0.84 / 5.0)
        for sx in (-0.46, 0.46):
            ob.add_box("taipei_landmark_stone", x + sx, y_col0, z + oz, 0.018, h_col, 0.018, "taipei_landmark_stone")
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(19.6), z, 0.50, meters_to_world(2.0), 0.46, "taipei_landmark_stone")
    # Sweeping golden-yellow modernist upturned palace roof (lower overhang + main sloped hip + ridge)
    _add_frustum_box(
        ob, "taipei_landmark_gold", "taipei_landmark_gold",
        x, z, y0 + meters_to_world(21.4), y0 + meters_to_world(24.6),
        0.72, 0.64, 0.54, 0.46,
    )
    _add_frustum_box(
        ob, "taipei_landmark_gold", "taipei_landmark_gold",
        x, z, y0 + meters_to_world(24.6), y0 + meters_to_world(29.8),
        0.54, 0.46, 0.24, 0.07,
    )
    ob.add_box("taipei_landmark_gold", x, y0 + meters_to_world(29.8), z, 0.26, meters_to_world(0.9), 0.04, "taipei_landmark_gold")
    # Flush foreground reflective terrace pool (NW plaza edge)
    ob.add_box("taipei_plaza_stone", x - 0.56, y0 - 0.02, z - 0.42, 0.25, 0.026, 0.19, "taipei_plaza_stone")
    ob.add_box("taipei_river", x - 0.56, y0 - 0.01, z - 0.42, 0.22, 0.020, 0.16, "taipei_river")


def _build_longshan_temple(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Bangka Longshan Temple (艋舺龍山寺): warm granite forecourt + vermilion siheyuan halls + swallowtail terracotta/gold roofs
    ob.add_box("taipei_plaza_stone", x, y0 - 0.10, z, 0.38, 0.108, 0.46, "taipei_plaza_stone")
    # South-facing San-Chuan Front Hall (三川殿)
    zf = z + 0.24
    ob.add_box("taipei_landmark_crimson", x, y0 + 0.008, zf, 0.22, meters_to_world(7.5), 0.09, "taipei_landmark_crimson")
    _add_frustum_box(
        ob, "taipei_station_roof", "taipei_station_roof",
        x, zf, y0 + meters_to_world(7.5), y0 + meters_to_world(12.2),
        0.28, 0.13, 0.16, 0.028,
    )
    ob.add_box("taipei_landmark_gold", x, y0 + meters_to_world(12.2), zf, 0.20, meters_to_world(0.9), 0.020, "taipei_landmark_gold")
    # Flanking East/West Bell & Drum Towers (鐘鼓樓)
    for sx in (-0.26, 0.26):
        zt = z + 0.20
        ob.add_box("taipei_landmark_crimson", x + sx, y0 + 0.008, zt, 0.055, meters_to_world(9.0), 0.055, "taipei_landmark_crimson")
        _add_frustum_box(
            ob, "taipei_station_roof", "taipei_station_roof",
            x + sx, zt, y0 + meters_to_world(9.0), y0 + meters_to_world(13.5),
            0.095, 0.095, 0.032, 0.032,
        )
        ob.add_box("taipei_landmark_gold", x + sx, y0 + meters_to_world(13.5), zt, 0.024, meters_to_world(1.1), 0.024, "taipei_landmark_gold")
    # Grand Central Main Hall (圓通寶殿)
    zm = z - 0.04
    ob.add_box("taipei_plaza_stone", x, y0 + 0.008, zm, 0.28, meters_to_world(1.6), 0.16, "taipei_plaza_stone")
    ob.add_box("taipei_landmark_crimson", x, y0 + meters_to_world(1.6), zm, 0.24, meters_to_world(10.5), 0.13, "taipei_landmark_crimson")
    _add_frustum_box(
        ob, "taipei_station_roof", "taipei_station_roof",
        x, zm, y0 + meters_to_world(12.1), y0 + meters_to_world(16.2),
        0.31, 0.18, 0.22, 0.11,
    )
    ob.add_box("taipei_landmark_gold", x, y0 + meters_to_world(16.2), zm, 0.20, meters_to_world(1.2), 0.09, "taipei_landmark_crimson")
    _add_frustum_box(
        ob, "taipei_station_roof", "taipei_station_roof",
        x, zm, y0 + meters_to_world(17.4), y0 + meters_to_world(21.6),
        0.24, 0.13, 0.14, 0.028,
    )
    ob.add_box("taipei_landmark_gold", x, y0 + meters_to_world(21.6), zm, 0.18, meters_to_world(1.0), 0.022, "taipei_landmark_gold")
    # Rear Hall (後殿)
    zr = z - 0.30
    ob.add_box("taipei_landmark_crimson", x, y0 + 0.008, zr, 0.22, meters_to_world(8.5), 0.09, "taipei_landmark_crimson")
    _add_frustum_box(
        ob, "taipei_station_roof", "taipei_station_roof",
        x, zr, y0 + meters_to_world(8.5), y0 + meters_to_world(13.2),
        0.27, 0.13, 0.15, 0.028,
    )
    ob.add_box("taipei_landmark_gold", x, y0 + meters_to_world(13.2), zr, 0.18, meters_to_world(0.9), 0.020, "taipei_landmark_gold")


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


def _build_nan_shan_plaza(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Nan Shan Plaza (272 m): praying-hands folded split-crystal crown + recessed atrium + beacon
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x - 0.12, z, y0 - 0.12, y0 + meters_to_world(212), 0.22, 0.28, 0.16, 0.24)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x + 0.14, z, y0 - 0.12, y0 + meters_to_world(242), 0.18, 0.26, 0.12, 0.20)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_landmark_glow", x + 0.15, z, y0 + meters_to_world(242), y0 + meters_to_world(272), 0.12, 0.20, 0.04, 0.14)
    ob.add_box("taipei_landmark_glow", x + 0.02, y0 + meters_to_world(196), z, 0.24, meters_to_world(3.2), 0.22, "taipei_landmark_glow")
    _add_sphere(ob, "taipei_landmark_beacon", x + 0.15, y0 + meters_to_world(275), z, 0.042, segs=6, rings=4)


def _build_taipei_sky_tower(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Taipei Sky Tower (280 m): stepped pleated twin-bamboo bronze/glass massing + glowing crown + beacon
    _add_frustum_box(ob, "taipei_glass_bronze", "taipei_roof_concrete", x, z, y0 - 0.12, y0 + meters_to_world(120), 0.28, 0.26, 0.25, 0.24)
    _add_frustum_box(ob, "taipei_glass_bronze", "taipei_roof_concrete", x, z, y0 + meters_to_world(120), y0 + meters_to_world(210), 0.25, 0.23, 0.22, 0.20)
    _add_frustum_box(ob, "taipei_glass_bronze", "taipei_landmark_stone", x, z, y0 + meters_to_world(210), y0 + meters_to_world(272), 0.22, 0.20, 0.16, 0.15)
    ob.add_box("taipei_landmark_glow", x, y0 + meters_to_world(268), z, 0.18, meters_to_world(4.0), 0.17, "taipei_landmark_glow")
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(272), z, 0.15, meters_to_world(8), 0.14, "taipei_roof_concrete")
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(282), z, 0.042, segs=6, rings=4)


def _build_fubon_a25(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Fubon A25 (266 m): stepped setbacks + mechanical parapet + beacon
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x, z, y0 - 0.12, y0 + meters_to_world(176), 0.32, 0.26, 0.26, 0.22)
    _add_frustum_box(ob, "taipei_glass_blue", "taipei_roof_concrete", x, z, y0 + meters_to_world(176), y0 + meters_to_world(252), 0.26, 0.22, 0.20, 0.18)
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(252), z, 0.19, meters_to_world(14), 0.17, "taipei_roof_concrete")
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(269), z, 0.040, segs=6, rings=4)


def _build_cathay_landmark(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    # Cathay Landmark (212 m): stepped setbacks + mechanical parapet + beacon
    ob.add_box("taipei_modern_white", x, y0 - 0.12, z, 0.28, meters_to_world(160), 0.24, "taipei_roof_concrete")
    _add_frustum_box(ob, "taipei_modern_white", "taipei_roof_concrete", x, z, y0 + meters_to_world(160), y0 + meters_to_world(200), 0.26, 0.22, 0.22, 0.19)
    ob.add_box("taipei_landmark_stone", x, y0 + meters_to_world(200), z, 0.20, meters_to_world(12), 0.17, "taipei_roof_concrete")
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(215), z, 0.038, segs=6, rings=4)


def _build_shin_kong_life_tower(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    ob.add_box("taipei_shinkong_rose", x, y0 - 0.12, z, 0.26, meters_to_world(145) + 0.12, 0.34, "taipei_roof_concrete")
    ob.add_box("taipei_shinkong_rose", x, y0 + meters_to_world(145), z, 0.22, meters_to_world(51), 0.28, "taipei_roof_concrete")
    ob.add_box("taipei_shinkong_rose", x, y0 + meters_to_world(196), z, 0.18, meters_to_world(24), 0.22, "taipei_roof_concrete")
    ob.add_box("taipei_landmark_glow", x, y0 + meters_to_world(218), z, 0.188, meters_to_world(3.0), 0.228, "taipei_landmark_glow")
    _add_frustum_box(ob, "taipei_shinkong_rose", "taipei_landmark_stone", x, z, y0 + meters_to_world(220), y0 + meters_to_world(244), 0.18, 0.22, 0.04, 0.06)
    ob.add_box("taipei_spire", x, y0 + meters_to_world(244), z, 0.022, meters_to_world(18), 0.022, "taipei_spire")
    _add_sphere(ob, "taipei_landmark_beacon", x, y0 + meters_to_world(262), z, 0.036, segs=6, rings=4)


def _build_standalone_palace_hall(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    _build_palace_hall(_RotObj(ob, x, z, 0.0), 0.0, 0.0, y0)


def _build_standalone_paifang(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    _build_paifang_on(_RotObj(ob, x, z, 0.0), 0.0, 0.0, y0)


def _build_standalone_cks_hall(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    _build_cks_hall_on(_RotObj(ob, x, z, 0.0), ob, 0.0, 0.0, x, z, y0)


def _build_standalone_beimen(ob: ObjBuilder, x: float, z: float, y0: float) -> None:
    _build_beimen_gate_at(ob, x, z, y0, yaw_deg=0.0)


# Canonical local-origin builder map (slug -> fn(ob, x, z, y0)) for standalone hero OBJ/RTH export.
HERO_BUILDERS = {
    "taipei_101": _build_taipei_101,
    "nan_shan_plaza": _build_nan_shan_plaza,
    "taipei_sky_tower": _build_taipei_sky_tower,
    "fubon_a25": _build_fubon_a25,
    "cathay_landmark": _build_cathay_landmark,
    "shin_kong_life_tower": _build_shin_kong_life_tower,
    "taipei_dome": _build_taipei_dome,
    "sun_yat_sen_memorial_hall": _build_sys_memorial,
    "longshan_temple": _build_longshan_temple,
    "cks_memorial_hall": _build_standalone_cks_hall,
    "national_concert_hall": _build_standalone_palace_hall,
    "national_theater": _build_standalone_palace_hall,
    "liberty_square_paifang": _build_standalone_paifang,
    "beimen_north_gate": _build_standalone_beimen,
    "grand_hotel": _build_grand_hotel,
    "miramar_ferris_wheel": _build_ferris_wheel,
    "presidential_office": _build_presidential_office,
    "taipei_main_station": _build_taipei_main_station,
    "taipei_performing_arts_center": _build_tpac,
    "taipei_music_center": _build_tmc,
    "songshan_airport_terminal": _build_songshan_terminal,
}


def build_landmarks_obj(out_dir, terrain: TerrainSampler) -> int:
    ob = ObjBuilder("taipei_city.mtl", xz_decimals=4, y_decimals=4)

    x, z = wgs84_to_world_xz(25.033964, 121.564468)
    _build_taipei_101(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.034250, 121.567350)
    _build_nan_shan_plaza(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.035900, 121.565300)
    _build_taipei_sky_tower(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.038750, 121.569400)
    _build_fubon_a25(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.039850, 121.566450)
    _build_cathay_landmark(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.046170, 121.515290)
    _build_shin_kong_life_tower(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.042200, 121.560000)
    _build_taipei_dome(ob, x, z, terrain.sample_y(x, z))

    _build_cks_complex(ob, terrain)
    _build_beimen_gate(ob, terrain)
    _build_dadaocheng_wharf(ob, terrain)

    x, z = wgs84_to_world_xz(25.078550, 121.526200)
    _build_grand_hotel(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.083600, 121.557200)
    _build_ferris_wheel(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.040000, 121.511900)
    _build_presidential_office(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.047800, 121.517000)
    _build_taipei_main_station(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.040000, 121.560200)
    _build_sys_memorial(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.037200, 121.499900)
    _build_longshan_temple(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.085000, 121.524170)
    _build_tpac(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.052600, 121.607900)
    _build_tmc(ob, x, z, terrain.sample_y(x, z))

    x, z = wgs84_to_world_xz(25.063700, 121.551700)
    _build_songshan_terminal(ob, x, z, terrain.sample_y(x, z))

    return ob.write(out_dir / "landmarks.obj", "Taipei City trademark-free skyline silhouettes (see docs/DATA_LICENSES.md)")
