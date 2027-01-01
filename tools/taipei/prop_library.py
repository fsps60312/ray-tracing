"""Modular, zero-trademark 1 cm-precision reusable 3D street-prop & unit library.

Generates 34 standalone Wavefront .obj files under assets/props/ plus props.mtl.
Every unit is saved ONCE on disk and instanced across scenes via .scene manifests
(powered by ObjAssetCache + `include` in src/io/).

World scale: 1.0 unit = 100 m => 0.0100 = 1.0 m, 0.0010 = 10 cm, 0.0001 = 1 cm.
"""

from __future__ import annotations

import math
import pathlib

from .geometry import ObjBuilder


def _add_prism(
    ob: ObjBuilder,
    mat: str,
    cx: float,
    cz: float,
    y0: float,
    y1: float,
    r0: float,
    r1: float,
    segs: int = 8,
    cap_top: bool = True,
    cap_bot: bool = False,
    top_mat: str | None = None,
) -> None:
    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi
        a1 = ((i + 1) / segs) * 2.0 * math.pi
        c0, s0 = math.cos(a0), math.sin(a0)
        c1, s1 = math.cos(a1), math.sin(a1)
        p0 = (cx + r0 * c0, y0, cz + r0 * s0)
        p1 = (cx + r0 * c1, y0, cz + r0 * s1)
        p2 = (cx + r1 * c1, y1, cz + r1 * s1)
        p3 = (cx + r1 * c0, y1, cz + r1 * s0)
        ob.add_quad(mat, p0, p1, p2, p3)
    if cap_top and r1 > 1e-6:
        tm = top_mat or mat
        center = (cx, y1, cz)
        for i in range(segs):
            a0 = (i / segs) * 2.0 * math.pi
            a1 = ((i + 1) / segs) * 2.0 * math.pi
            p0 = (cx + r1 * math.cos(a0), y1, cz + r1 * math.sin(a0))
            p1 = (cx + r1 * math.cos(a1), y1, cz + r1 * math.sin(a1))
            ob.add_tri(tm, p0, p1, center, normal=(0, 1, 0))
    if cap_bot and r0 > 1e-6:
        center = (cx, y0, cz)
        for i in range(segs):
            a0 = (i / segs) * 2.0 * math.pi
            a1 = ((i + 1) / segs) * 2.0 * math.pi
            p0 = (cx + r0 * math.cos(a0), y0, cz + r0 * math.sin(a0))
            p1 = (cx + r0 * math.cos(a1), y0, cz + r0 * math.sin(a1))
            ob.add_tri(mat, p1, p0, center, normal=(0, -1, 0))


def _add_tube_segment(
    ob: ObjBuilder,
    mat: str,
    p0: tuple[float, float, float],
    p1: tuple[float, float, float],
    r0: float,
    r1: float,
    segs: int = 8,
    cap_end: bool = False,
) -> None:
    dx, dy, dz = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
    L = math.sqrt(dx * dx + dy * dy + dz * dz)
    if L < 1e-7:
        return
    tx, ty, tz = dx / L, dy / L, dz / L
    # Choose orthonormal frame (u, v) perpendicular to tangent t
    if abs(ty) < 0.9:
        rx, ry, rz = 0.0, 1.0, 0.0
    else:
        rx, ry, rz = 1.0, 0.0, 0.0
    ux = ty * rz - tz * ry
    uy = tz * rx - tx * rz
    uz = tx * ry - ty * rx
    ul = math.sqrt(ux * ux + uy * uy + uz * uz)
    ux, uy, uz = ux / ul, uy / ul, uz / ul
    vx = ty * uz - tz * uy
    vy = tz * ux - tx * uz
    vz = tx * uy - ty * ux

    def ring_pt(base, r, ang):
        ca, sa = math.cos(ang), math.sin(ang)
        return (
            base[0] + r * (ca * ux + sa * vx),
            base[1] + r * (ca * uy + sa * vy),
            base[2] + r * (ca * uz + sa * vz),
        )

    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi
        a1 = ((i + 1) / segs) * 2.0 * math.pi
        q0 = ring_pt(p0, r0, a0)
        q1 = ring_pt(p0, r0, a1)
        q2 = ring_pt(p1, r1, a1)
        q3 = ring_pt(p1, r1, a0)
        ob.add_quad(mat, q0, q1, q2, q3)
    if cap_end and r1 > 1e-6:
        for i in range(segs):
            a0 = (i / segs) * 2.0 * math.pi
            a1 = ((i + 1) / segs) * 2.0 * math.pi
            ob.add_tri(mat, ring_pt(p1, r1, a0), ring_pt(p1, r1, a1), p1, normal=(tx, ty, tz))


def _add_box_bounds(
    ob: ObjBuilder,
    mat: str,
    x0: float,
    x1: float,
    y0: float,
    y1: float,
    z0: float,
    z1: float,
    top_mat: str | None = None,
) -> None:
    if x1 <= x0 or y1 <= y0 or z1 <= z0:
        return
    ob.add_box(
        mat,
        0.5 * (x0 + x1),
        y0,
        0.5 * (z0 + z1),
        0.5 * (x1 - x0),
        y1 - y0,
        0.5 * (z1 - z0),
        roof_mat=top_mat or mat,
        uv_tile_u=0.02,
        uv_tile_v=0.02,
    )


def _add_wheel_x(
    ob: ObjBuilder,
    tire_mat: str,
    hub_mat: str,
    cx: float,
    cy: float,
    cz: float,
    r_outer: float,
    r_rim: float,
    half_w: float,
    segs: int = 12,
) -> None:
    """Wheel rolling along X (axle along Z)."""
    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi
        a1 = ((i + 1) / segs) * 2.0 * math.pi
        x0, y0 = cx + r_outer * math.cos(a0), cy + r_outer * math.sin(a0)
        x1, y1 = cx + r_outer * math.cos(a1), cy + r_outer * math.sin(a1)
        ix0, iy0 = cx + r_rim * math.cos(a0), cy + r_rim * math.sin(a0)
        ix1, iy1 = cx + r_rim * math.cos(a1), cy + r_rim * math.sin(a1)
        # Tread
        ob.add_quad(tire_mat, (x0, y0, cz - half_w), (x1, y1, cz - half_w), (x1, y1, cz + half_w), (x0, y0, cz + half_w))
        # Sidewalls
        ob.add_quad(tire_mat, (ix0, iy0, cz + half_w), (ix1, iy1, cz + half_w), (x1, y1, cz + half_w), (x0, y0, cz + half_w), normal=(0, 0, 1))
        ob.add_quad(tire_mat, (x0, y0, cz - half_w), (x1, y1, cz - half_w), (ix1, iy1, cz - half_w), (ix0, iy0, cz - half_w), normal=(0, 0, -1))
        # Alloy hub disc
        hw = half_w * 0.72
        ob.add_tri(hub_mat, (cx, cy, cz + hw), (ix0, iy0, cz + hw), (ix1, iy1, cz + hw), normal=(0, 0, 1))
        ob.add_tri(hub_mat, (cx, cy, cz - hw), (ix1, iy1, cz - hw), (ix0, iy0, cz - hw), normal=(0, 0, -1))


def _add_ellipsoid(
    ob: ObjBuilder,
    mat: str,
    cx: float,
    cy: float,
    cz: float,
    rx: float,
    ry: float,
    rz: float,
    segs: int = 9,
    rings: int = 5,
) -> None:
    def _pt_n(phi: float, ang: float) -> tuple[int, int, int]:
        cp, sp = math.cos(phi), math.sin(phi)
        ca, sa = math.cos(ang), math.sin(ang)
        vx = cx + rx * cp * ca
        vy = cy + ry * sp
        vz = cz + rz * cp * sa
        nx = (cp * ca) / max(rx, 1e-6)
        ny = sp / max(ry, 1e-6)
        nz = (cp * sa) / max(rz, 1e-6)
        nl = math.sqrt(nx * nx + ny * ny + nz * nz)
        if nl > 1e-8:
            nx, ny, nz = nx / nl, ny / nl, nz / nl
        else:
            nx, ny, nz = 0.0, 1.0, 0.0
        vi = ob._add_vert(vx, vy, vz)
        ti = ob._add_uv(ang / (2.0 * math.pi), (phi + math.pi * 0.5) / math.pi)
        ni = ob._add_norm(nx, ny, nz)
        return (vi, ti, ni)

    for r in range(rings):
        p0 = (r / rings) * math.pi - math.pi * 0.5
        p1 = ((r + 1) / rings) * math.pi - math.pi * 0.5
        for s in range(segs):
            a0 = (s / segs) * 2.0 * math.pi
            a1 = ((s + 1) / segs) * 2.0 * math.pi
            k00 = _pt_n(p0, a0)
            k10 = _pt_n(p0, a1)
            k11 = _pt_n(p1, a1)
            k01 = _pt_n(p1, a0)
            if r == 0:
                ob.faces.append((mat, [k00, k01, k11]))
            elif r == rings - 1:
                ob.faces.append((mat, [k00, k01, k10]))
            else:
                ob.faces.append((mat, [k00, k01, k11]))
                ob.faces.append((mat, [k00, k11, k10]))


def _write_props_mtl(out_dir: pathlib.Path) -> None:
    mtl = """# Shared zero-trademark materials for reusable 3D street-prop units (assets/props/)
newmtl prop_concrete
Kd 0.58 0.57 0.54
illum 2

newmtl prop_curb_dark
Kd 0.36 0.36 0.35
illum 2

newmtl prop_steel_dark
Kd 0.17 0.19 0.22
Ks 0.65 0.68 0.72
Pm 0.85
Pr 0.30
illum 3

newmtl prop_steel_bright
Kd 0.76 0.78 0.80
Ks 0.90 0.92 0.95
Pm 0.95
Pr 0.20
illum 3

newmtl prop_galvanized
Kd 0.52 0.54 0.56
Ks 0.72 0.74 0.76
Pm 0.82
Pr 0.36
illum 3

newmtl prop_signal_body
Kd 0.08 0.09 0.10
Ks 0.35 0.35 0.35
Pm 0.15
Pr 0.45
illum 2

newmtl prop_lens_off
Kd 0.06 0.07 0.07
Ks 0.90 0.92 0.95
Pm 0.0
Pr 0.08
Ni 1.52
illum 2

newmtl prop_signal_red
Kd 1.0 0.04 0.02
Ke 12.0 0.14 0.04
illum 2

newmtl prop_white
Kd 0.92 0.92 0.90
illum 2

newmtl prop_yellow_tactile
Kd 0.90 0.70 0.10
illum 2

newmtl prop_sign_green
Kd 0.06 0.40 0.24
Ks 0.55 0.65 0.60
Pm 0.0
Pr 0.24
Ni 1.48
illum 2

newmtl prop_lamp_glow
Kd 1.0 0.94 0.82
Ke 24.0 19.0 12.5
illum 2

newmtl prop_amber_emissive
Kd 1.0 0.62 0.08
Ke 6.5 3.6 0.4
illum 2

newmtl prop_taxi_yellow
Kd 0.96 0.76 0.06
Ks 0.92 0.90 0.78
Pm 0.0
Pr 0.14
Ni 1.52
illum 2

newmtl prop_car_silver
Kd 0.64 0.67 0.71
Ks 0.92 0.94 0.96
Pm 0.55
Pr 0.20
illum 3

newmtl prop_bus_emerald
Kd 0.08 0.46 0.30
Ks 0.85 0.90 0.86
Pm 0.0
Pr 0.18
Ni 1.50
illum 2

newmtl prop_arcade_warm
Kd 1.0 0.90 0.72
Ke 4.8 3.6 1.9
illum 2

newmtl prop_shop_interior
Kd 0.92 0.78 0.56
Ke 0.85 0.62 0.35
illum 2

newmtl prop_sign_panel
Kd 0.95 0.22 0.18
Ke 1.65 0.45 0.35
illum 2

newmtl prop_mrt_blue
Kd 0.06 0.34 0.68
Ks 0.65 0.75 0.88
Pm 0.0
Pr 0.20
Ni 1.50
illum 2

newmtl prop_ac_body
Kd 0.82 0.81 0.78
illum 2

newmtl prop_leaf_deep
Kd 0.07 0.18 0.08
illum 2

newmtl prop_youbike_yellow
Kd 0.96 0.72 0.08
Ks 0.75 0.70 0.50
Pm 0.0
Pr 0.22
Ni 1.48
illum 2

newmtl prop_iron_dark
Kd 0.12 0.13 0.14
Ks 0.45 0.45 0.48
Pm 0.70
Pr 0.48
illum 3

newmtl prop_panel_glow
Kd 0.96 0.98 1.0
Ke 1.9 2.1 2.4
illum 2

newmtl prop_utility_sage
Kd 0.42 0.50 0.44
Ks 0.45 0.48 0.46
Pm 0.10
Pr 0.35
illum 2

newmtl prop_hydrant_red
Kd 0.76 0.10 0.08
Ks 0.88 0.80 0.78
Pm 0.0
Pr 0.18
Ni 1.50
illum 2

newmtl prop_glass_tint
Kd 0.18 0.28 0.34
Ks 0.92 0.96 1.0
Pm 0.0
Pr 0.06
Ni 1.52
illum 2

newmtl prop_wood_slat
Kd 0.46 0.31 0.19
illum 2

newmtl prop_rubber
Kd 0.09 0.09 0.10
illum 2

newmtl prop_scooter_body
Kd 0.86 0.88 0.90
Ks 0.92 0.94 0.96
Pm 0.0
Pr 0.12
Ni 1.52
illum 2

newmtl prop_scooter_accent
Kd 0.12 0.26 0.44
Ks 0.85 0.88 0.92
Pm 0.0
Pr 0.18
Ni 1.50
illum 2

newmtl prop_badge_blue
Kd 0.14 0.42 0.78
illum 2

newmtl prop_badge_green
Kd 0.16 0.56 0.30
illum 2

newmtl prop_soil
Kd 0.24 0.19 0.14
illum 2

newmtl prop_bark
Kd 0.28 0.21 0.15
illum 2

newmtl prop_leaf_dark
Kd 0.10 0.23 0.11
illum 2

newmtl prop_leaf_bright
Kd 0.17 0.33 0.15
illum 2

newmtl prop_leaf_sun
Kd 0.23 0.38 0.17
illum 2
"""
    (out_dir / "props.mtl").write_text(mtl, encoding="utf-8")


def _new_ob() -> ObjBuilder:
    return ObjBuilder("props.mtl", xz_decimals=4, y_decimals=4)


def _gen_pole_base_plinth(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Octagonal beveled concrete footing (r=0.38m -> 0.30m, h=0.38m)
    _add_prism(ob, "prop_concrete", 0, 0, 0.0, 0.0032, 0.0038, 0.0036, segs=8, cap_top=True)
    _add_prism(ob, "prop_curb_dark", 0, 0, 0.0032, 0.0040, 0.0036, 0.0030, segs=8, cap_top=True)
    # Bolted steel flange plate
    _add_prism(ob, "prop_steel_dark", 0, 0, 0.0040, 0.0046, 0.0028, 0.0028, segs=8, cap_top=True)
    for bx, bz in ((0.0019, 0.0019), (-0.0019, 0.0019), (0.0019, -0.0019), (-0.0019, -0.0019)):
        _add_prism(ob, "prop_steel_bright", bx, bz, 0.0046, 0.0052, 0.00035, 0.00035, segs=6, cap_top=True)
    return ob.write(out_dir / "pole_base_plinth.obj", "Shared octagonal pole footing + steel flange + 4 anchor bolts")


def _gen_traffic_mast_cantilever(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Tapered 12-sided 6.2m mast sitting on plinth top (y=0.0042 -> 0.0660)
    _add_prism(ob, "prop_steel_dark", 0, 0, 0.0042, 0.0660, 0.0020, 0.0013, segs=12, cap_top=True)
    # Decorative/reinforcing collar rings
    for cy, cr in ((0.0048, 0.0022), (0.0290, 0.0019), (0.0550, 0.0018), (0.0580, 0.0018), (0.0652, 0.0016)):
        _add_prism(ob, "prop_galvanized", 0, 0, cy, cy + 0.0008, cr, cr, segs=10, cap_top=True)
    # Side electrical junction box
    _add_box_bounds(ob, "prop_galvanized", -0.0013, 0.0013, 0.0135, 0.0200, 0.0018, 0.0034)
    # Gusset collar at cantilever shoulder
    _add_box_bounds(ob, "prop_steel_dark", -0.0018, 0.0018, 0.0540, 0.0595, -0.0040, 0.0020)
    # Tapered cantilever arm extending along local -Z (7.4 m reach)
    _add_tube_segment(ob, "prop_steel_dark", (0.0, 0.0565, -0.0010), (0.0, 0.0565, -0.0740), 0.00135, 0.00085, segs=10, cap_end=True)
    # Upper diagonal tension strut + clamp sleeve
    _add_tube_segment(ob, "prop_galvanized", (0.0, 0.0630, -0.0005), (0.0, 0.0568, -0.0440), 0.00055, 0.00045, segs=8, cap_end=True)
    _add_prism(ob, "prop_steel_dark", 0, 0, 0.0658, 0.0672, 0.0015, 0.0005, segs=8, cap_top=True)
    return ob.write(out_dir / "traffic_mast_cantilever.obj", "Taiwanese cantilever traffic mast (arm spans local -Z, 7.4 m)")


def _gen_traffic_signal_housing_3(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Faces local -X. Origin at housing center.
    # Retroreflective white-edged black backplate (反光背板)
    _add_box_bounds(ob, "prop_white", -0.0005, 0.0002, -0.0036, 0.0036, -0.0089, 0.0089)
    _add_box_bounds(ob, "prop_signal_body", -0.0007, 0.0004, -0.0032, 0.0032, -0.0085, 0.0085)
    # Main dark aluminum 3-aspect housing body
    _add_box_bounds(ob, "prop_signal_body", -0.0020, 0.0018, -0.0024, 0.0024, -0.0076, 0.0076)
    # Adjacent Taiwanese digital countdown timer module (+Z right edge of housing)
    _add_box_bounds(ob, "prop_signal_body", -0.0018, 0.0012, -0.0024, 0.0024, 0.0080, 0.0114)
    ob.add_quad("prop_amber_emissive", (-0.0019, -0.0015, 0.0086), (-0.0019, -0.0015, 0.0094), (-0.0019, 0.0015, 0.0094), (-0.0019, 0.0015, 0.0086), normal=(-1, 0, 0))
    ob.add_quad("prop_amber_emissive", (-0.0019, -0.0015, 0.0100), (-0.0019, -0.0015, 0.0108), (-0.0019, 0.0015, 0.0108), (-0.0019, 0.0015, 0.0100), normal=(-1, 0, 0))
    # Top mounting clamp brackets reaching up to mast arm centerline
    for cz in (-0.0040, 0.0040):
        _add_box_bounds(ob, "prop_galvanized", -0.0008, 0.0008, 0.0024, 0.0044, cz - 0.0006, cz + 0.0006)
    # 3 recessed rings + curved 10-segment arched sun-hood visors extending toward -X
    for cz in (-0.0048, 0.0, 0.0048):
        r_in = 0.00175
        r_out = 0.00205
        # Bezel ring on face (-X)
        for i in range(10):
            a0 = (i / 10) * 2.0 * math.pi
            a1 = ((i + 1) / 10) * 2.0 * math.pi
            p0 = (-0.0021, r_in * math.sin(a0), cz + r_in * math.cos(a0))
            p1 = (-0.0021, r_in * math.sin(a1), cz + r_in * math.cos(a1))
            p2 = (-0.0021, r_out * math.sin(a1), cz + r_out * math.cos(a1))
            p3 = (-0.0021, r_out * math.sin(a0), cz + r_out * math.cos(a0))
            ob.add_quad("prop_steel_dark", p0, p1, p2, p3, normal=(-1, 0, 0))
        # Upper arched visor hood (0..pi in upper semicircle)
        hood_segs = 8
        for i in range(hood_segs):
            a0 = (i / hood_segs) * math.pi
            a1 = ((i + 1) / hood_segs) * math.pi
            y0, z0 = r_out * math.sin(a0), cz + r_out * math.cos(a0)
            y1, z1 = r_out * math.sin(a1), cz + r_out * math.cos(a1)
            x_tip0 = -0.0048 if math.sin(a0) > 0.35 else -0.0036
            x_tip1 = -0.0048 if math.sin(a1) > 0.35 else -0.0036
            ob.add_quad("prop_signal_body", (-0.0020, y0, z0), (-0.0020, y1, z1), (x_tip1, y1, z1), (x_tip0, y0, z0))
            ob.add_quad("prop_signal_body", (x_tip0, y0 * 0.94, cz + (z0 - cz) * 0.94), (x_tip1, y1 * 0.94, cz + (z1 - cz) * 0.94), (-0.0020, y1 * 0.94, cz + (z1 - cz) * 0.94), (-0.0020, y0 * 0.94, cz + (z0 - cz) * 0.94))
    return ob.write(out_dir / "traffic_signal_housing_3.obj", "Taiwanese horizontal 3-aspect traffic signal housing (faces -X)")


def _gen_signal_lens(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Single-material reusable domed Fresnel lens disc facing -X (radius 15.5 cm)
    segs = 12
    r_base = 0.00160
    r_mid = 0.00105
    apex = (-0.00042, 0.0, 0.0)
    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi
        a1 = ((i + 1) / segs) * 2.0 * math.pi
        b0 = (0.0, r_base * math.sin(a0), r_base * math.cos(a0))
        b1 = (0.0, r_base * math.sin(a1), r_base * math.cos(a1))
        m0 = (-0.00028, r_mid * math.sin(a0), r_mid * math.cos(a0))
        m1 = (-0.00028, r_mid * math.sin(a1), r_mid * math.cos(a1))
        ob.add_quad("prop_lens_off", b0, m0, m1, b1)
        ob.add_tri("prop_lens_off", m0, apex, m1)
    return ob.write(out_dir / "signal_lens.obj", "Reusable domed Fresnel traffic signal lens (single material, faces -X)")


def _gen_pedestrian_signal_post(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Base flange + 3.65m galvanized pole
    _add_prism(ob, "prop_steel_dark", 0, 0, 0.0, 0.0012, 0.0018, 0.0018, segs=8, cap_top=True)
    _add_prism(ob, "prop_galvanized", 0, 0, 0.0012, 0.0368, 0.0011, 0.00095, segs=10, cap_top=True)
    # Side push-button crossing box at 1.15 m
    _add_box_bounds(ob, "prop_yellow_tactile", -0.0018, -0.0008, 0.0108, 0.0130, -0.0009, 0.0009)
    # Dual-chamber vertical pedestrian housing facing -X (2.68 m .. 3.62 m)
    _add_box_bounds(ob, "prop_signal_body", -0.0019, 0.0017, 0.0268, 0.0362, -0.0024, 0.0024)
    # White backplate border
    _add_box_bounds(ob, "prop_white", -0.0006, -0.0002, 0.0263, 0.0367, -0.0028, 0.0028)
    # Upper panel: vivid RED emissive stop aspect + overhanging hood visor
    ob.add_quad("prop_signal_red", (-0.0021, 0.0318, -0.0018), (-0.0021, 0.0318, 0.0018), (-0.0021, 0.0354, 0.0018), (-0.0021, 0.0354, -0.0018), normal=(-1, 0, 0))
    _add_box_bounds(ob, "prop_signal_body", -0.0038, -0.0019, 0.0354, 0.0360, -0.0022, 0.0022)
    # Lower panel: dark smoked countdown aspect + visor
    ob.add_quad("prop_lens_off", (-0.0021, 0.0276, -0.0018), (-0.0021, 0.0276, 0.0018), (-0.0021, 0.0310, 0.0018), (-0.0021, 0.0310, -0.0018), normal=(-1, 0, 0))
    _add_box_bounds(ob, "prop_signal_body", -0.0038, -0.0019, 0.0310, 0.0315, -0.0022, 0.0022)
    # Top cap
    _add_prism(ob, "prop_steel_dark", 0, 0, 0.0368, 0.0375, 0.0011, 0.0004, segs=8, cap_top=True)
    return ob.write(out_dir / "pedestrian_signal_post.obj", "Taiwanese dual-panel pedestrian red signal pole with push-button box")


def _gen_street_sign_blade(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Taipei double-sided cantilever LED backlit aluminum lightbox frame (1.90 m wide x 0.50 m tall x 0.11 m thick)
    # Centered at local (0, 0.0525, -0.032) inside traffic_signal_assembly.obj so bottom clearance is 5.00 m
    # and the cantilever arm centerline sits at local y = +0.0040 (0.0565 - 0.0525).
    hw_x = 0.00055
    hy = 0.0025
    hz = 0.0095
    frame_t = 0.00028
    # Outer extruded galvanized aluminum perimeter housing (top, bottom, -Z tip, +Z pole side)
    _add_box_bounds(ob, "prop_galvanized", -hw_x, hw_x, hy - frame_t, hy, -hz, hz)
    _add_box_bounds(ob, "prop_galvanized", -hw_x, hw_x, -hy, -hy + frame_t, -hz, hz)
    _add_box_bounds(ob, "prop_galvanized", -hw_x, hw_x, -hy, hy, -hz, -hz + frame_t)
    _add_box_bounds(ob, "prop_galvanized", -hw_x, hw_x, -hy, hy, hz - frame_t, hz)
    # Crisp beveled silver aluminum trim lip framing both -X and +X display faces
    lip_h = 0.00018
    for sx0, sx1 in ((-hw_x - 0.00004, -hw_x + 0.00002), (hw_x - 0.00002, hw_x + 0.00004)):
        _add_box_bounds(ob, "prop_steel_bright", sx0, sx1, hy - frame_t - lip_h, hy, -hz, hz)
        _add_box_bounds(ob, "prop_steel_bright", sx0, sx1, -hy, -hy + frame_t + lip_h, -hz, hz)
        _add_box_bounds(ob, "prop_steel_bright", sx0, sx1, -hy, hy, -hz, -hz + frame_t + lip_h)
        _add_box_bounds(ob, "prop_steel_bright", sx0, sx1, -hy, hy, hz - frame_t - lip_h, hz)
    # Recessed emerald-green backing core (visible when face decal is culled or at extreme distance)
    _add_box_bounds(ob, "prop_sign_green", -0.00048, 0.00048, -0.0022, 0.0022, -0.0092, 0.0092)
    # Dual galvanized U-bolt pipe clamps reaching up to wrap cantilever arm centerline (y = +0.0040)
    for cz in (-0.0062, 0.0062):
        _add_box_bounds(ob, "prop_galvanized", -0.00060, 0.00060, hy, 0.0046, cz - 0.00055, cz + 0.00055)
        _add_box_bounds(ob, "prop_steel_dark", -0.00145, 0.00145, 0.0034, 0.0047, cz - 0.00070, cz + 0.00070)
    # Compact power conduit cap on the +Z inner end toward mast
    _add_box_bounds(ob, "prop_steel_dark", -0.00045, 0.00045, -0.0007, 0.0007, hz, hz + 0.0006)
    return ob.write(out_dir / "street_sign_blade.obj", "Taipei double-sided cantilever LED backlit street-sign lightbox frame")


def _gen_street_sign_face(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Single-material double-sided display quad pair already positioned in traffic_signal_assembly local coords
    # (y in [0.0503, 0.0547], z in [-0.0412, -0.0228], x = +-0.00058; 0.8 cm ahead of backing to prevent z-fighting).
    # Inset UVs [0.005, 0.995] prevent fract() wrapping; both sides read left-to-right.
    y0, y1 = 0.0503, 0.0547
    z0, z1 = -0.0412, -0.0228
    u0, u1 = 0.005, 0.995
    v0, v1 = 0.005, 0.995
    # Front face (-X): camera looking +X has right = +Z
    ob.add_quad(
        "prop_sign_green",
        (-0.00058, y0, z0), (-0.00058, y0, z1), (-0.00058, y1, z1), (-0.00058, y1, z0),
        (u0, v0), (u1, v0), (u1, v1), (u0, v1),
        normal=(-1, 0, 0),
    )
    # Back face (+X): camera looking -X has right = -Z
    ob.add_quad(
        "prop_sign_green",
        (0.00058, y0, z1), (0.00058, y0, z0), (0.00058, y1, z0), (0.00058, y1, z1),
        (u0, v0), (u1, v0), (u1, v1), (u0, v1),
        normal=(1, 0, 0),
    )
    return ob.write(out_dir / "street_sign_face.obj", "Double-sided UV-mapped cantilever street-sign display faces (single material)")


def _gen_street_lamp_sign_frame(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Taipei projecting double-sided reflective street-name sign mounted on sidewalk lamp pole at ~3.15 m
    # (bottom at 2.97 m, safely above Taipei's 2.2 m sidewalk clearance).
    # Shares street_lamp_assembly.obj local coords (pole extends along +Y, lamp arm projects along -Z).
    for cy in (0.0303, 0.0327):
        _add_prism(ob, "prop_steel_bright", 0.0, 0.0, cy - 0.00032, cy + 0.00032, 0.00142, 0.00142, segs=10, cap_top=True)
        # Galvanized side clamp arm linking collar to projecting sign frame
        _add_box_bounds(ob, "prop_galvanized", -0.00032, 0.00032, cy - 0.00028, cy + 0.00028, -0.0018, -0.0010)
    # Projecting double-sided aluminum sign frame: 1.00 m wide (z in [-0.0114, -0.0014]) x 0.36 m tall x 4.4 cm thick
    hw_x = 0.00022
    y0, y1 = 0.0297, 0.0333
    z0, z1 = -0.0114, -0.0014
    ft = 0.00018
    _add_box_bounds(ob, "prop_steel_bright", -hw_x, hw_x, y1 - ft, y1, z0, z1)
    _add_box_bounds(ob, "prop_steel_bright", -hw_x, hw_x, y0, y0 + ft, z0, z1)
    _add_box_bounds(ob, "prop_steel_bright", -hw_x, hw_x, y0, y1, z0, z0 + ft)
    _add_box_bounds(ob, "prop_steel_bright", -hw_x, hw_x, y0, y1, z1 - ft, z1)
    # Emerald-green backing core inside frame
    _add_box_bounds(ob, "prop_sign_green", -0.00020, 0.00020, y0 + ft, y1 - ft, z0 + ft, z1 - ft)
    return ob.write(out_dir / "street_lamp_sign_frame.obj", "Taipei stainless-clamped projecting street-lamp sign frame (3.15 m)")


def _gen_street_lamp_sign_face(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Single-material double-sided display quad pair matching street_lamp_sign_frame.obj local coords
    # (y in [0.0299, 0.0331], z in [-0.0111, -0.0017], x = +-0.00028; 0.8 cm offset to prevent z-fighting).
    y0, y1 = 0.0299, 0.0331
    z0, z1 = -0.0111, -0.0017
    u0, u1 = 0.005, 0.995
    v0, v1 = 0.005, 0.995
    # Front face (-X): right = +Z
    ob.add_quad(
        "prop_sign_green",
        (-0.00028, y0, z0), (-0.00028, y0, z1), (-0.00028, y1, z1), (-0.00028, y1, z0),
        (u0, v0), (u1, v0), (u1, v1), (u0, v1),
        normal=(-1, 0, 0),
    )
    # Back face (+X): right = -Z
    ob.add_quad(
        "prop_sign_green",
        (0.00028, y0, z1), (0.00028, y0, z0), (0.00028, y1, z0), (0.00028, y1, z1),
        (u0, v0), (u1, v0), (u1, v1), (u0, v1),
        normal=(1, 0, 0),
    )
    return ob.write(out_dir / "street_lamp_sign_face.obj", "Double-sided UV-mapped street-lamp sign display faces (single material)")


def _gen_street_lamp_pole(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Tapered 10-sided 7.0 m shaft starting at plinth top (y=0.0042..0.0740)
    _add_prism(ob, "prop_steel_dark", 0, 0, 0.0042, 0.0736, 0.00155, 0.00085, segs=10, cap_top=True)
    # Inspection hatch door + collar rings + finial
    _add_box_bounds(ob, "prop_galvanized", -0.0006, 0.0006, 0.0105, 0.0165, -0.0017, -0.0012)
    _add_prism(ob, "prop_galvanized", 0, 0, 0.0046, 0.0053, 0.00175, 0.00175, segs=10, cap_top=True)
    _add_prism(ob, "prop_galvanized", 0, 0, 0.0694, 0.0704, 0.00115, 0.00115, segs=10, cap_top=True)
    _add_prism(ob, "prop_steel_dark", 0, 0, 0.0736, 0.0752, 0.0010, 0.0003, segs=8, cap_top=True)
    return ob.write(out_dir / "street_lamp_pole.obj", "Shared arterial street lamp pole (accepts 1x sidewalk or 2x median lamp arms)")


def _gen_street_lamp_arm(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # 5-segment curved gooseneck arm curving outward along local -Z (2.2 m reach)
    pts = [
        (0.0, 0.0, 0.0),
        (0.0, 0.0028, -0.0055),
        (0.0, 0.0050, -0.0115),
        (0.0, 0.0062, -0.0170),
        (0.0, 0.0064, -0.0215),
    ]
    for i in range(len(pts) - 1):
        r0 = 0.00072 - i * 0.00007
        r1 = 0.00065 - i * 0.00007
        _add_tube_segment(ob, "prop_steel_dark", pts[i], pts[i + 1], r0, r1, segs=8, cap_end=(i == len(pts) - 2))
    # Sculpted cobra-head LED luminaire
    _add_box_bounds(ob, "prop_steel_dark", -0.0022, 0.0022, 0.0054, 0.0074, -0.0268, -0.0196)
    _add_box_bounds(ob, "prop_galvanized", -0.0018, 0.0018, 0.0072, 0.0078, -0.0258, -0.0204)
    # Frosted LED diffuser lens underneath
    ob.add_quad("prop_lamp_glow", (-0.0016, 0.0052, -0.0258), (0.0016, 0.0052, -0.0258), (0.0016, 0.0052, -0.0208), (-0.0016, 0.0052, -0.0208), normal=(0, -1, 0))
    return ob.write(out_dir / "street_lamp_arm.obj", "Curved gooseneck LED luminaire arm (extends local -Z; double for median)")


def _gen_bollard_post(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_prism(ob, "prop_steel_dark", 0, 0, 0.0, 0.0007, 0.00125, 0.00110, segs=10, cap_top=True)
    _add_prism(ob, "prop_steel_bright", 0, 0, 0.0007, 0.0068, 0.00080, 0.00078, segs=10, cap_top=False)
    _add_prism(ob, "prop_yellow_tactile", 0, 0, 0.0068, 0.0075, 0.00081, 0.00081, segs=10, cap_top=False)
    _add_prism(ob, "prop_steel_bright", 0, 0, 0.0075, 0.0080, 0.00079, 0.00079, segs=10, cap_top=False)
    _add_prism(ob, "prop_white", 0, 0, 0.0080, 0.0085, 0.00081, 0.00081, segs=10, cap_top=False)
    _add_prism(ob, "prop_steel_bright", 0, 0, 0.0085, 0.0092, 0.00078, 0.00038, segs=10, cap_top=True)
    return ob.write(out_dir / "bollard_post.obj", "Brushed stainless bollard with yellow/white reflective bands (0.92 m)")


def _gen_tactile_tile_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # 2.0 m long (Z) x 0.60 m wide (X), beveled base + 5 raised guide ribs
    _add_box_bounds(ob, "prop_yellow_tactile", -0.0030, 0.0030, 0.0, 0.00025, -0.0100, 0.0100)
    for rx in (-0.0022, -0.0011, 0.0, 0.0011, 0.0022):
        _add_box_bounds(ob, "prop_yellow_tactile", rx - 0.00022, rx + 0.00022, 0.00025, 0.00048, -0.0096, 0.0096)
    return ob.write(out_dir / "tactile_tile_unit.obj", "Taipei yellow tactile paving module (2.0 x 0.6 m, guide ribs along Z)")


def _gen_zebra_stripe_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # 3.6 m long (X) x 0.54 m wide (Z) x 4 cm beveled paint stripe
    _add_box_bounds(ob, "prop_white", -0.0180, 0.0180, 0.0, 0.00042, -0.0027, 0.0027)
    return ob.write(out_dir / "zebra_stripe_unit.obj", "Crosswalk zebra stripe unit (3.6 x 0.54 m along X)")


def _gen_utility_box_taipei(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Concrete plinth (1.36 x 0.88 x 0.24 m)
    _add_box_bounds(ob, "prop_concrete", -0.0068, 0.0068, 0.0, 0.0024, -0.0044, 0.0044)
    # Sage-green cabinet body
    _add_box_bounds(ob, "prop_utility_sage", -0.0062, 0.0062, 0.0024, 0.0144, -0.0038, 0.0038)
    # Sloped overhanging rain cap
    _add_box_bounds(ob, "prop_curb_dark", -0.0066, 0.0066, 0.0144, 0.0154, -0.0042, 0.0042)
    # Recessed double doors & vent louvers on -Z and +Z faces
    for side in (-1.0, 1.0):
        z_f = side * 0.0039
        ob.add_quad("prop_curb_dark", (-0.0002, 0.0030, z_f), (0.0002, 0.0030, z_f), (0.0002, 0.0138, z_f), (-0.0002, 0.0138, z_f))
        for vy in (0.0044, 0.0052, 0.0060, 0.0112, 0.0120):
            _add_box_bounds(ob, "prop_curb_dark", -0.0050, -0.0014, vy, vy + 0.0004, min(side * 0.0038, side * 0.0041), max(side * 0.0038, side * 0.0041))
            _add_box_bounds(ob, "prop_curb_dark", 0.0014, 0.0050, vy, vy + 0.0004, min(side * 0.0038, side * 0.0041), max(side * 0.0038, side * 0.0041))
        # Door handles
        _add_box_bounds(ob, "prop_steel_bright", -0.0012, -0.0008, 0.0080, 0.0094, min(side * 0.0038, side * 0.0043), max(side * 0.0038, side * 0.0043))
        _add_box_bounds(ob, "prop_steel_bright", 0.0008, 0.0012, 0.0080, 0.0094, min(side * 0.0038, side * 0.0043), max(side * 0.0038, side * 0.0043))
    return ob.write(out_dir / "utility_box_taipei.obj", "Taipei sage-green sidewalk transformer/signal cabinet")


def _gen_bus_shelter_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # 4.6 m wide (X), 1.7 m deep (Z), open toward local -Z
    for px in (-0.0200, 0.0, 0.0200):
        _add_box_bounds(ob, "prop_steel_dark", px - 0.0008, px + 0.0008, 0.0, 0.0256, 0.0056, 0.0072)
    # Cantilevered roof frame + tinted skylight glass panel
    _add_box_bounds(ob, "prop_steel_dark", -0.0230, 0.0230, 0.0256, 0.0274, -0.0095, 0.0085)
    _add_box_bounds(ob, "prop_glass_tint", -0.0218, 0.0218, 0.0252, 0.0258, -0.0084, 0.0074)
    # Rear clearcoat wind-screen glass panel
    _add_box_bounds(ob, "prop_glass_tint", -0.0192, 0.0192, 0.0020, 0.0238, 0.0061, 0.0066)
    _add_box_bounds(ob, "prop_steel_dark", -0.0200, 0.0200, 0.0016, 0.0022, 0.0058, 0.0070)
    # Side backlit route-map lightbox (+X end)
    _add_box_bounds(ob, "prop_steel_dark", 0.0204, 0.0226, 0.0024, 0.0242, -0.0050, 0.0074)
    _add_box_bounds(ob, "prop_panel_glow", 0.0202, 0.0228, 0.0040, 0.0224, -0.0038, 0.0062)
    # Slatted bench along rear wall
    for lx in (-0.0140, 0.0140):
        _add_box_bounds(ob, "prop_steel_dark", lx - 0.0005, lx + 0.0005, 0.0, 0.0044, 0.0006, 0.0048)
    for sz in (0.0004, 0.0018, 0.0032):
        _add_box_bounds(ob, "prop_wood_slat", -0.0165, 0.0165, 0.0044, 0.0049, sz, sz + 0.0011)
    return ob.write(out_dir / "bus_shelter_unit.obj", "Modern Taipei cantilevered steel & glass bus shelter (open local -Z)")


def _gen_hydrant_taipei(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_prism(ob, "prop_hydrant_red", 0, 0, 0.0, 0.0008, 0.0019, 0.0017, segs=10, cap_top=True)
    _add_prism(ob, "prop_hydrant_red", 0, 0, 0.0008, 0.0064, 0.00125, 0.00115, segs=10, cap_top=False)
    _add_prism(ob, "prop_hydrant_red", 0, 0, 0.0064, 0.0078, 0.00135, 0.00085, segs=10, cap_top=True)
    _add_prism(ob, "prop_steel_bright", 0, 0, 0.0078, 0.0085, 0.00045, 0.00040, segs=6, cap_top=True)
    # Side & front nozzle caps
    _add_tube_segment(ob, "prop_hydrant_red", (-0.0019, 0.0050, 0.0), (0.0019, 0.0050, 0.0), 0.00048, 0.00048, segs=8, cap_end=True)
    _add_tube_segment(ob, "prop_hydrant_red", (0.0, 0.0046, 0.0), (0.0, 0.0046, -0.0020), 0.00062, 0.00062, segs=8, cap_end=True)
    return ob.write(out_dir / "hydrant_taipei.obj", "Crimson Taipei fire hydrant with side nozzle caps (0.85 m)")


def _gen_trash_bin_taipei(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_box_bounds(ob, "prop_curb_dark", -0.0044, 0.0044, 0.0, 0.0008, -0.0022, 0.0022)
    _add_box_bounds(ob, "prop_steel_bright", -0.0045, 0.0045, 0.0008, 0.0086, -0.0023, 0.0023)
    # Recycling / waste colored badges on both long faces
    for side in (-1.0, 1.0):
        z0 = min(side * 0.0023, side * 0.0025)
        z1 = max(side * 0.0023, side * 0.0025)
        _add_box_bounds(ob, "prop_badge_blue", -0.0038, -0.0004, 0.0044, 0.0068, z0, z1)
        _add_box_bounds(ob, "prop_badge_green", 0.0004, 0.0038, 0.0044, 0.0068, z0, z1)
    # Hooded dark top cap
    _add_box_bounds(ob, "prop_steel_dark", -0.0047, 0.0047, 0.0086, 0.0108, -0.0024, 0.0024)
    return ob.write(out_dir / "trash_bin_taipei.obj", "Dual-compartment brushed stainless Taipei sidewalk trash/recycling bin")


def _gen_scooter_taipei(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Faces local +X (East); glowing red taillight faces -X (West toward waiting pedestrian!)
    # Front and rear tires + alloy hubs
    _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", -0.0056, 0.0022, 0.0, 0.0022, 0.0012, 0.00065, segs=12)
    _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", 0.0062, 0.0022, 0.0, 0.0022, 0.0012, 0.00060, segs=12)
    # Lower footrest deck & underbody frame
    _add_box_bounds(ob, "prop_signal_body", -0.0042, 0.0042, 0.0022, 0.0034, -0.0020, 0.0020)
    # Front telescopic forks + front fender
    _add_tube_segment(ob, "prop_steel_bright", (0.0062, 0.0022, -0.0011), (0.0044, 0.0094, -0.0010), 0.00032, 0.00030, segs=6)
    _add_tube_segment(ob, "prop_steel_bright", (0.0062, 0.0022, 0.0011), (0.0044, 0.0094, 0.0010), 0.00032, 0.00030, segs=6)
    _add_box_bounds(ob, "prop_scooter_body", 0.0046, 0.0082, 0.0042, 0.0050, -0.0011, 0.0011)
    # Sculpted front leg-shield fairing (two-tone pearl white + navy accent)
    _add_box_bounds(ob, "prop_scooter_body", 0.0034, 0.0064, 0.0034, 0.0094, -0.0023, 0.0023)
    _add_box_bounds(ob, "prop_scooter_accent", 0.0058, 0.0067, 0.0052, 0.0088, -0.0018, 0.0018)
    # Rear sculpted clearcoat body panels
    _add_box_bounds(ob, "prop_scooter_body", -0.0076, -0.0004, 0.0032, 0.0068, -0.0025, 0.0025)
    _add_box_bounds(ob, "prop_scooter_accent", -0.0072, -0.0010, 0.0036, 0.0052, -0.0026, 0.0026)
    # Leather saddle seat + rear chrome grab rail
    _add_box_bounds(ob, "prop_rubber", -0.0066, 0.0002, 0.0068, 0.0081, -0.0019, 0.0019)
    _add_tube_segment(ob, "prop_steel_bright", (-0.0068, 0.0076, -0.0018), (-0.0082, 0.0080, -0.0012), 0.00025, 0.00025, segs=6)
    _add_tube_segment(ob, "prop_steel_bright", (-0.0068, 0.0076, 0.0018), (-0.0082, 0.0080, 0.0012), 0.00025, 0.00025, segs=6)
    _add_tube_segment(ob, "prop_steel_bright", (-0.0082, 0.0080, -0.0012), (-0.0082, 0.0080, 0.0012), 0.00025, 0.00025, segs=6)
    # Handlebars, headlight cowl, and wing mirrors
    _add_box_bounds(ob, "prop_scooter_body", 0.0036, 0.0054, 0.0094, 0.0108, -0.0018, 0.0018)
    _add_tube_segment(ob, "prop_rubber", (0.0042, 0.0101, -0.0036), (0.0042, 0.0101, 0.0036), 0.00032, 0.00032, segs=6, cap_end=True)
    _add_tube_segment(ob, "prop_steel_dark", (0.0043, 0.0104, -0.0024), (0.0042, 0.0124, -0.0034), 0.00018, 0.00018, segs=5)
    _add_tube_segment(ob, "prop_steel_dark", (0.0043, 0.0104, 0.0024), (0.0042, 0.0124, 0.0034), 0.00018, 0.00018, segs=5)
    _add_ellipsoid(ob, "prop_steel_dark", 0.0042, 0.0126, -0.0036, 0.0003, 0.0006, 0.0008, segs=6, rings=3)
    _add_ellipsoid(ob, "prop_steel_dark", 0.0042, 0.0126, 0.0036, 0.0003, 0.0006, 0.0008, segs=6, rings=3)
    # Headlight (+X) & vivid emissive RED taillight bar (-X)
    ob.add_quad("prop_lamp_glow", (0.0056, 0.0096, 0.0010), (0.0056, 0.0096, -0.0010), (0.0056, 0.0105, -0.0010), (0.0056, 0.0105, 0.0010), normal=(1, 0, 0))
    ob.add_quad("prop_signal_red", (-0.0078, 0.0054, -0.0016), (-0.0078, 0.0054, 0.0016), (-0.0078, 0.0066, 0.0016), (-0.0078, 0.0066, -0.0016), normal=(-1, 0, 0))
    # Rear license plate flap & exhaust pipe
    _add_box_bounds(ob, "prop_white", -0.0080, -0.0076, 0.0032, 0.0045, -0.0010, 0.0010)
    _add_tube_segment(ob, "prop_steel_dark", (-0.0020, 0.0022, 0.0022), (-0.0068, 0.0030, 0.0026), 0.00048, 0.00058, segs=6, cap_end=True)
    return ob.write(out_dir / "scooter_taipei.obj", "Taiwanese commuter scooter (faces +X; red taillight faces -X)")


def _gen_tree_trunk_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Granite sidewalk tree-pit curb frame (1.8 x 1.8 m) + dark soil bed
    _add_box_bounds(ob, "prop_soil", -0.0082, 0.0082, 0.0, 0.0006, -0.0082, 0.0082)
    _add_box_bounds(ob, "prop_concrete", -0.0092, 0.0092, 0.0, 0.0012, 0.0080, 0.0092)
    _add_box_bounds(ob, "prop_concrete", -0.0092, 0.0092, 0.0, 0.0012, -0.0092, -0.0080)
    _add_box_bounds(ob, "prop_concrete", -0.0092, -0.0080, 0.0, 0.0012, -0.0080, 0.0080)
    _add_box_bounds(ob, "prop_concrete", 0.0080, 0.0092, 0.0, 0.0012, -0.0080, 0.0080)
    # Flared root collar + organic tapered curved trunk + 3 upper limbs + 6 fine fork twigs
    _add_prism(ob, "prop_bark", 0, 0, 0.0005, 0.0065, 0.0034, 0.0022, segs=8)
    _add_tube_segment(ob, "prop_bark", (0.0, 0.0060, 0.0), (0.0008, 0.0200, -0.0005), 0.0022, 0.0017, segs=7)
    _add_tube_segment(ob, "prop_bark", (0.0008, 0.0195, -0.0005), (0.0, 0.0320, 0.0004), 0.0017, 0.0013, segs=7)
    limbs = (
        ((0.0002, 0.0260, 0.0), (0.0110, 0.0390, 0.0070), 0.0011, 0.0006),
        ((0.0, 0.0275, 0.0002), (-0.0105, 0.0410, 0.0055), 0.0010, 0.0006),
        ((0.0, 0.0285, 0.0), (-0.0015, 0.0420, -0.0100), 0.0010, 0.0006),
    )
    twigs = (
        ((0.0070, 0.0340, 0.0045), (0.0165, 0.0445, 0.0020)),
        ((0.0085, 0.0360, 0.0055), (0.0095, 0.0460, 0.0135)),
        ((-0.0065, 0.0355, 0.0035), (-0.0160, 0.0455, 0.0090)),
        ((-0.0080, 0.0375, 0.0040), (-0.0135, 0.0470, -0.0030)),
        ((-0.0010, 0.0370, -0.0060), (0.0065, 0.0465, -0.0135)),
        ((-0.0012, 0.0385, -0.0075), (-0.0085, 0.0475, -0.0145)),
    )
    for p0, p1, r0, r1 in limbs:
        _add_tube_segment(ob, "prop_bark", p0, p1, r0, r1, segs=6, cap_end=True)
    for p0, p1 in twigs:
        _add_tube_segment(ob, "prop_bark", p0, p1, 0.00050, 0.00025, segs=5, cap_end=True)
    return ob.write(out_dir / "tree_trunk_unit.obj", "Granite tree pit + flared branching boulevard trunk with twigs")


def _gen_tree_canopy_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Single complete sculpted 11-tuft spreading subtropical banyan crown (segs=8, rings=4 -> 528 tris total, zero nested cluster overlap!)
    tufts = (
        ("prop_leaf_deep",    0.0000, 0.0110,  0.0000, 0.0165, 0.0095, 0.0155),
        ("prop_leaf_deep",   -0.0155, 0.0095, -0.0095, 0.0125, 0.0076, 0.0118),
        ("prop_leaf_deep",    0.0158, 0.0098, -0.0090, 0.0122, 0.0074, 0.0115),
        ("prop_leaf_dark",   -0.0195, 0.0138,  0.0085, 0.0120, 0.0082, 0.0114),
        ("prop_leaf_dark",    0.0195, 0.0142,  0.0082, 0.0118, 0.0080, 0.0112),
        ("prop_leaf_dark",    0.0012, 0.0148, -0.0188, 0.0124, 0.0082, 0.0112),
        ("prop_leaf_bright",  0.0130, 0.0198,  0.0110, 0.0115, 0.0080, 0.0110),
        ("prop_leaf_bright", -0.0128, 0.0204,  0.0118, 0.0114, 0.0078, 0.0108),
        ("prop_leaf_bright",  0.0005, 0.0218, -0.0115, 0.0118, 0.0082, 0.0108),
        ("prop_leaf_sun",    -0.0078, 0.0268,  0.0032, 0.0108, 0.0074, 0.0102),
        ("prop_leaf_sun",     0.0082, 0.0272, -0.0038, 0.0105, 0.0072, 0.0100),
    )
    for mat, cx, cy, cz, rx, ry, rz in tufts:
        _add_ellipsoid(ob, mat, cx, cy, cz, rx, ry, rz, segs=8, rings=4)
    return ob.write(out_dir / "tree_canopy_unit.obj", "Sculpted smooth 11-tuft spreading subtropical banyan crown (4 natural greens)")


def _build_sedan(out_dir: pathlib.Path, fname: str, body_mat: str, is_taxi: bool) -> int:
    ob = _new_ob()
    # 4.4 m long along local +X (front +X, glowing red taillights -X)
    # 4 tires + alloy rims
    for wx in (-0.0135, 0.0135):
        for wz in (-0.0078, 0.0078):
            _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", wx, 0.0031, wz, 0.0031, 0.0018, 0.0010, segs=12)
    # Lower chassis skirt & bumpers
    _add_box_bounds(ob, "prop_signal_body", -0.0220, 0.0220, 0.0028, 0.0046, -0.0088, 0.0088)
    # Main sculpted sedan lower body
    _add_box_bounds(ob, body_mat, -0.0216, 0.0216, 0.0044, 0.0088, -0.0086, 0.0086)
    # Hood & trunk tapers
    _add_box_bounds(ob, body_mat, 0.0090, 0.0212, 0.0084, 0.0094, -0.0082, 0.0082)
    _add_box_bounds(ob, body_mat, -0.0212, -0.0115, 0.0084, 0.0094, -0.0082, 0.0082)
    # Greenhouse cabin + tinted Coat windows
    _add_box_bounds(ob, "prop_glass_tint", -0.0120, 0.0102, 0.0088, 0.0138, -0.0074, 0.0074)
    # Roof panel + A/B/C pillars
    _add_box_bounds(ob, body_mat, -0.0108, 0.0082, 0.0136, 0.0145, -0.0073, 0.0073)
    for px in (-0.0114, -0.0008, 0.0092):
        _add_box_bounds(ob, body_mat, px - 0.0006, px + 0.0006, 0.0088, 0.0140, -0.0075, -0.0070)
        _add_box_bounds(ob, body_mat, px - 0.0006, px + 0.0006, 0.0088, 0.0140, 0.0070, 0.0075)
    # Side mirrors
    _add_box_bounds(ob, body_mat, 0.0068, 0.0084, 0.0092, 0.0104, -0.0096, -0.0078)
    _add_box_bounds(ob, body_mat, 0.0068, 0.0084, 0.0092, 0.0104, 0.0078, 0.0096)
    # Headlights (+X) & glowing red taillight bars (-X)
    for lz in (-0.0064, 0.0064):
        ob.add_quad("prop_lamp_glow", (0.0218, 0.0062, lz + 0.0016), (0.0218, 0.0062, lz - 0.0016), (0.0218, 0.0076, lz - 0.0016), (0.0218, 0.0076, lz + 0.0016), normal=(1, 0, 0))
        ob.add_quad("prop_signal_red", (-0.0218, 0.0062, lz - 0.0018), (-0.0218, 0.0062, lz + 0.0018), (-0.0218, 0.0078, lz + 0.0018), (-0.0218, 0.0078, lz - 0.0018), normal=(-1, 0, 0))
    # Rear & front license plates
    _add_box_bounds(ob, "prop_white", -0.0221, -0.0216, 0.0046, 0.0058, -0.0020, 0.0020)
    _add_box_bounds(ob, "prop_white", 0.0216, 0.0221, 0.0046, 0.0058, -0.0020, 0.0020)
    # Roof illuminated taxi sign box for Taipei yellow taxi (小黃)
    if is_taxi:
        _add_box_bounds(ob, "prop_signal_body", -0.0022, 0.0022, 0.0145, 0.0151, -0.0028, 0.0028)
        _add_box_bounds(ob, "prop_lamp_glow", -0.0018, 0.0018, 0.0151, 0.0168, -0.0026, 0.0026)
        _add_box_bounds(ob, "prop_signal_body", -0.0018, 0.0018, 0.0168, 0.0172, -0.0026, 0.0026)
    label = "Taipei yellow taxi (小黃, faces +X)" if is_taxi else "Taipei commuter sedan (faces +X)"
    return ob.write(out_dir / fname, label)


def _gen_sedan_taxi_taipei(out_dir: pathlib.Path) -> int:
    return _build_sedan(out_dir, "sedan_taxi_taipei.obj", "prop_taxi_yellow", is_taxi=True)


def _gen_sedan_car_taipei(out_dir: pathlib.Path) -> int:
    return _build_sedan(out_dir, "sedan_car_taipei.obj", "prop_car_silver", is_taxi=False)


def _gen_city_bus_taipei(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # 11.2 m modern Taipei low-floor city bus facing +X (taillights -X)
    for wx in (-0.0320, 0.0320):
        for wz in (-0.0112, 0.0112):
            _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", wx, 0.0048, wz, 0.0048, 0.0028, 0.0015, segs=12)
    # Lower body skirt (emerald livery band)
    _add_box_bounds(ob, "prop_bus_emerald", -0.0560, 0.0560, 0.0036, 0.0124, -0.0122, 0.0122)
    # Upper white body framing panoramic tinted windows
    _add_box_bounds(ob, "prop_white", -0.0556, 0.0556, 0.0124, 0.0308, -0.0120, 0.0120)
    # Panoramic tinted side & front/rear windows
    _add_box_bounds(ob, "prop_glass_tint", -0.0500, 0.0510, 0.0138, 0.0258, -0.0122, 0.0122)
    ob.add_quad("prop_glass_tint", (0.0558, 0.0132, 0.0110), (0.0558, 0.0132, -0.0110), (0.0558, 0.0276, -0.0110), (0.0558, 0.0276, 0.0110), normal=(1, 0, 0))
    ob.add_quad("prop_glass_tint", (-0.0558, 0.0160, -0.0102), (-0.0558, 0.0160, 0.0102), (-0.0558, 0.0250, 0.0102), (-0.0558, 0.0250, -0.0102), normal=(-1, 0, 0))
    # Emerald roof stripe + HVAC pod
    _add_box_bounds(ob, "prop_bus_emerald", -0.0550, 0.0550, 0.0308, 0.0320, -0.0118, 0.0118)
    _add_box_bounds(ob, "prop_white", -0.0220, 0.0180, 0.0320, 0.0352, -0.0085, 0.0085)
    # Glowing amber LED route displays (front & rear)
    ob.add_quad("prop_amber_emissive", (0.0559, 0.0278, 0.0068), (0.0559, 0.0278, -0.0068), (0.0559, 0.0298, -0.0068), (0.0559, 0.0298, 0.0068), normal=(1, 0, 0))
    ob.add_quad("prop_amber_emissive", (-0.0559, 0.0268, -0.0052), (-0.0559, 0.0268, 0.0052), (-0.0559, 0.0288, 0.0052), (-0.0559, 0.0288, -0.0052), normal=(-1, 0, 0))
    # Headlights & glowing red taillights
    for lz in (-0.0086, 0.0086):
        ob.add_quad("prop_lamp_glow", (0.0562, 0.0068, lz + 0.0020), (0.0562, 0.0068, lz - 0.0020), (0.0562, 0.0086, lz - 0.0020), (0.0562, 0.0086, lz + 0.0020), normal=(1, 0, 0))
        ob.add_quad("prop_signal_red", (-0.0562, 0.0072, lz - 0.0018), (-0.0562, 0.0072, lz + 0.0018), (-0.0562, 0.0112, lz + 0.0018), (-0.0562, 0.0112, lz - 0.0018), normal=(-1, 0, 0))
    # Wide bus wing mirrors
    _add_box_bounds(ob, "prop_signal_body", 0.0560, 0.0586, 0.0210, 0.0246, -0.0138, -0.0124)
    _add_box_bounds(ob, "prop_signal_body", 0.0560, 0.0586, 0.0210, 0.0246, 0.0124, 0.0138)
    return ob.write(out_dir / "city_bus_taipei.obj", "Taipei low-floor city bus (11.2 m, faces +X)")


def _gen_shopfront_arcade_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Authentic Taipei qilou (騎樓) ground-floor bay: 10.0 m wide (X), 4.0 m deep (Z), 3.6 m tall
    # Open front faces local -Z (toward street).
    # Arcade floor slab
    _add_box_bounds(ob, "prop_concrete", -0.0500, 0.0500, 0.0, 0.0010, -0.0200, 0.0200)
    # 3 square tiled arcade pillars along the front edge (-Z)
    for px in (-0.0450, 0.0, 0.0450):
        _add_box_bounds(ob, "prop_concrete", px - 0.0036, px + 0.0036, 0.0010, 0.0320, -0.0195, -0.0125)
        _add_box_bounds(ob, "prop_curb_dark", px - 0.0038, px + 0.0038, 0.0010, 0.0070, -0.0197, -0.0123)
    # Upper overhanging fascia beam + dark transom
    _add_box_bounds(ob, "prop_curb_dark", -0.0500, 0.0500, 0.0310, 0.0385, -0.0205, 0.0200)
    # Matte plaster ceiling inlaid with 4 discrete recessed square warm-LED ceiling light panels (0.60x0.60m)
    ob.add_quad("prop_concrete", (-0.0480, 0.0309, -0.0160), (0.0480, 0.0309, -0.0160), (0.0480, 0.0309, 0.0180), (-0.0480, 0.0309, 0.0180), normal=(0, -1, 0))
    for lx in (-0.033, -0.011, 0.011, 0.033):
        _add_box_bounds(ob, "prop_steel_dark", lx - 0.0036, lx + 0.0036, 0.0304, 0.0309, -0.0036, 0.0036)
        ob.add_quad("prop_arcade_warm", (lx - 0.0030, 0.0303, -0.0030), (lx + 0.0030, 0.0303, -0.0030), (lx + 0.0030, 0.0303, 0.0030), (lx - 0.0030, 0.0303, 0.0030), normal=(0, -1, 0))
    # Rear warm-lit shop interior backdrop behind tinted glass storefront + dark vertical shelf mullions
    _add_box_bounds(ob, "prop_shop_interior", -0.0480, 0.0480, 0.0010, 0.0300, 0.0145, 0.0185)
    for sx in (-0.0345, -0.0115, 0.0115, 0.0345):
        _add_box_bounds(ob, "prop_curb_dark", sx - 0.0012, sx + 0.0012, 0.0010, 0.0285, 0.0140, 0.0148)
    # Storefront mullion dividers + tinted glass display front
    _add_box_bounds(ob, "prop_glass_tint", -0.0460, 0.0460, 0.0030, 0.0275, 0.0122, 0.0128)
    for mx in (-0.0460, -0.0230, 0.0, 0.0230, 0.0460):
        _add_box_bounds(ob, "prop_signal_body", mx - 0.0008, mx + 0.0008, 0.0010, 0.0300, 0.0118, 0.0136)
    return ob.write(out_dir / "shopfront_arcade_unit.obj", "Taipei qilou (騎樓) arcade with 4 discrete recessed LED panels (open -Z)")


def _gen_vertical_sign_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Single-material recessed glowing panel lightbox (0.64 x 2.66 m) slightly inset inside vertical_sign_frame.obj
    _add_box_bounds(ob, "prop_sign_panel", -0.0013, 0.0013, -0.0133, 0.0133, -0.0032, 0.0032)
    return ob.write(out_dir / "vertical_sign_unit.obj", "Taiwanese vertical projecting backlit signboard panel (single-material)")


def _gen_vertical_sign_frame(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Dark galvanized perimeter frame, top rain hood, iron wall brackets, & graphic divider bars
    _add_box_bounds(ob, "prop_steel_dark", -0.0018, 0.0018, 0.0133, 0.0145, -0.0039, 0.0039)
    _add_box_bounds(ob, "prop_steel_dark", -0.0018, 0.0018, -0.0145, -0.0133, -0.0039, 0.0039)
    _add_box_bounds(ob, "prop_steel_dark", -0.0018, 0.0018, -0.0133, 0.0133, -0.0039, -0.0032)
    _add_box_bounds(ob, "prop_steel_dark", -0.0018, 0.0018, -0.0133, 0.0133, 0.0032, 0.0039)
    # Overhanging rain hood & wall mounting brackets (+Z side)
    _add_box_bounds(ob, "prop_curb_dark", -0.0024, 0.0024, 0.0145, 0.0151, -0.0044, 0.0046)
    for by in (-0.0095, 0.0095):
        _add_box_bounds(ob, "prop_iron_dark", -0.0008, 0.0008, by - 0.0007, by + 0.0007, 0.0039, 0.0085)
    # Subtle horizontal graphic divider bars suggesting segmented Taiwanese shop sign typography
    for gy in (-0.0068, 0.0, 0.0068):
        _add_box_bounds(ob, "prop_signal_body", -0.0016, 0.0016, gy - 0.0005, gy + 0.0005, -0.0033, 0.0033)
    return ob.write(out_dir / "vertical_sign_frame.obj", "Galvanized steel frame & mounting brackets for vertical projecting sign")


def _gen_ac_unit_taipei(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Taiwanese split-AC outdoor condenser (冷氣室外機, 0.85 x 0.65 x 0.35 m), front faces -Z
    _add_box_bounds(ob, "prop_ac_body", -0.00425, 0.00425, 0.0, 0.0065, -0.00175, 0.00175)
    _add_box_bounds(ob, "prop_curb_dark", -0.0044, 0.0044, 0.0064, 0.0069, -0.0019, 0.0019)
    # Dark circular fan grille on front (-Z)
    segs = 10
    cx, cy, r = -0.0012, 0.0033, 0.0022
    for i in range(segs):
        a0 = (i / segs) * 2.0 * math.pi
        a1 = ((i + 1) / segs) * 2.0 * math.pi
        ob.add_tri(
            "prop_signal_body",
            (cx, cy, -0.00182),
            (cx + r * math.cos(a1), cy + r * math.sin(a1), -0.00182),
            (cx + r * math.cos(a0), cy + r * math.sin(a0), -0.00182),
            normal=(0, 0, -1),
        )
    # Side louver ribs & steel L-brackets
    for ly in (0.0016, 0.0028, 0.0040, 0.0052):
        _add_box_bounds(ob, "prop_curb_dark", 0.0018, 0.0036, ly, ly + 0.0004, -0.00185, -0.00175)
    for bx in (-0.0032, 0.0032):
        _add_box_bounds(ob, "prop_steel_dark", bx - 0.0003, bx + 0.0003, -0.0006, 0.0, -0.0016, 0.0022)
        _add_box_bounds(ob, "prop_steel_dark", bx - 0.0003, bx + 0.0003, -0.0034, 0.0004, 0.0018, 0.0024)
    return ob.write(out_dir / "ac_unit_taipei.obj", "Taiwanese split-AC outdoor condenser unit (冷氣室外機, front -Z)")


def _gen_balcony_bay_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # 3.6 m wide x 1.1 m deep recessed balcony/window ledge with dark metal railing, front faces -Z
    _add_box_bounds(ob, "prop_concrete", -0.0180, 0.0180, 0.0, 0.0022, -0.0110, 0.0)
    # Overhanging subtle drip cap
    _add_box_bounds(ob, "prop_curb_dark", -0.0182, 0.0182, -0.0005, 0.0002, -0.0112, -0.0098)
    # Top rail, bottom rail, end posts & balusters
    _add_box_bounds(ob, "prop_steel_dark", -0.0178, 0.0178, 0.0108, 0.0118, -0.0108, -0.0098)
    _add_box_bounds(ob, "prop_steel_dark", -0.0178, 0.0178, 0.0022, 0.0030, -0.0107, -0.0099)
    for bx in (-0.0175, -0.0125, -0.0075, -0.0025, 0.0025, 0.0075, 0.0125, 0.0175):
        _add_box_bounds(ob, "prop_steel_dark", bx - 0.00035, bx + 0.00035, 0.0022, 0.0112, -0.0106, -0.0100)
    for sx in (-0.0175, 0.0175):
        _add_box_bounds(ob, "prop_steel_dark", sx - 0.0004, sx + 0.0004, 0.0108, 0.0116, -0.0106, 0.0)
    return ob.write(out_dir / "balcony_bay_unit.obj", "3D concrete apartment balcony slab with dark metal safety railing (front -Z)")


def _gen_overhead_gantry_sign(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Taiwanese emerald-green overhead arterial directional gantry (13.5 m wide along Z, 6.2 m clear height)
    # Sign face looks toward -X (Westbound eye approaching from intersection).
    hz = 0.0675
    y_clear = 0.0620
    # Dual galvanized steel gantry legs & octagonal base collars at +/-Z
    for sz in (-hz, hz):
        _add_prism(ob, "prop_concrete", 0, sz, 0.0, 0.0040, 0.0045, 0.0038, segs=8, cap_top=True)
        _add_prism(ob, "prop_galvanized", 0, sz, 0.0040, y_clear + 0.0180, 0.0022, 0.0019, segs=10, cap_top=True)
    # Twin horizontal truss beams spanning Z
    for ty in (y_clear + 0.0025, y_clear + 0.0145):
        _add_box_bounds(ob, "prop_galvanized", -0.0014, 0.0014, ty - 0.0014, ty + 0.0014, -hz, hz)
    for dz in (-0.052, -0.032, -0.012, 0.008, 0.028, 0.048):
        _add_box_bounds(ob, "prop_steel_dark", -0.0010, 0.0010, y_clear + 0.0025, y_clear + 0.0145, dz - 0.0006, dz + 0.0006)
    # Two large emerald-green reflective directional sign boards facing -X
    for cz in (-0.028, 0.022):
        _add_box_bounds(ob, "prop_white", -0.0030, -0.0016, y_clear + 0.0010, y_clear + 0.0195, cz - 0.0215, cz + 0.0215)
        _add_box_bounds(ob, "prop_sign_green", -0.0032, -0.0015, y_clear + 0.0016, y_clear + 0.0189, cz - 0.0209, cz + 0.0209)
        # White directional text bars + upward lane arrow
        ob.add_quad("prop_white", (-0.0033, y_clear + 0.0128, cz - 0.015), (-0.0033, y_clear + 0.0128, cz + 0.015), (-0.0033, y_clear + 0.0154, cz + 0.015), (-0.0033, y_clear + 0.0154, cz - 0.015), normal=(-1, 0, 0))
        ob.add_quad("prop_white", (-0.0033, y_clear + 0.0092, cz - 0.010), (-0.0033, y_clear + 0.0092, cz + 0.010), (-0.0033, y_clear + 0.0110, cz + 0.010), (-0.0033, y_clear + 0.0110, cz - 0.010), normal=(-1, 0, 0))
        ob.add_quad("prop_white", (-0.0033, y_clear + 0.0028, cz - 0.0016), (-0.0033, y_clear + 0.0028, cz + 0.0016), (-0.0033, y_clear + 0.0066, cz + 0.0016), (-0.0033, y_clear + 0.0066, cz - 0.0016), normal=(-1, 0, 0))
        ob.add_tri("prop_white", (-0.0033, y_clear + 0.0058, cz - 0.0040), (-0.0033, y_clear + 0.0058, cz + 0.0040), (-0.0033, y_clear + 0.0086, cz), normal=(-1, 0, 0))
    return ob.write(out_dir / "overhead_gantry_sign.obj", "Taiwanese emerald-green overhead arterial directional gantry (faces -X)")


def _gen_mrt_entrance_canopy(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Taipei Metro curved steel-and-glass escalator entrance canopy (5.8 m X x 3.0 m Z x 3.4 m Y)
    _add_box_bounds(ob, "prop_concrete", -0.0290, 0.0290, 0.0, 0.0020, -0.0150, 0.0150)
    # Dark parapet curb walls flanking stairwell (-X open for entry)
    _add_box_bounds(ob, "prop_curb_dark", -0.0260, 0.0280, 0.0020, 0.0110, 0.0118, 0.0145)
    _add_box_bounds(ob, "prop_curb_dark", -0.0260, 0.0280, 0.0020, 0.0110, -0.0145, -0.0118)
    _add_box_bounds(ob, "prop_curb_dark", 0.0255, 0.0285, 0.0020, 0.0110, -0.0145, 0.0145)
    # Steel portal ribs + tinted glass side panels
    for px in (-0.024, -0.008, 0.008, 0.024):
        _add_box_bounds(ob, "prop_steel_dark", px - 0.0009, px + 0.0009, 0.0108, 0.0320, 0.0124, 0.0140)
        _add_box_bounds(ob, "prop_steel_dark", px - 0.0009, px + 0.0009, 0.0108, 0.0320, -0.0140, -0.0124)
    _add_box_bounds(ob, "prop_glass_tint", -0.024, 0.024, 0.0112, 0.0300, 0.0128, 0.0135)
    _add_box_bounds(ob, "prop_glass_tint", -0.024, 0.024, 0.0112, 0.0300, -0.0135, -0.0128)
    # Gently arched cantilevered canopy roof + Taipei Metro blue-accent fascia strip
    _add_box_bounds(ob, "prop_steel_dark", -0.0295, 0.0295, 0.0315, 0.0338, -0.0165, 0.0165)
    _add_box_bounds(ob, "prop_glass_tint", -0.0280, 0.0280, 0.0338, 0.0346, -0.0145, 0.0145)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0298, -0.0288, 0.0310, 0.0342, -0.0166, 0.0166)
    _add_box_bounds(ob, "prop_panel_glow", -0.0299, -0.0295, 0.0316, 0.0335, -0.0090, 0.0090)
    # Iconic Metro station totem pillar next to entry (-X, -Z)
    _add_box_bounds(ob, "prop_steel_dark", -0.0355, -0.0310, 0.0, 0.0390, -0.0165, -0.0125)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0357, -0.0308, 0.0285, 0.0378, -0.0167, -0.0123)
    _add_box_bounds(ob, "prop_hydrant_red", -0.0358, -0.0307, 0.0240, 0.0280, -0.0168, -0.0122)
    return ob.write(out_dir / "mrt_entrance_canopy.obj", "Taipei Metro curved steel-and-glass entrance canopy with totem pillar")


def _gen_youbike_rack_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Compact Taipei YouBike 2.0 sidewalk station (3 docking posts + 3 stylized yellow/white bikes along X)
    _add_box_bounds(ob, "prop_concrete", -0.0160, 0.0160, 0.0, 0.0008, -0.0045, 0.0045)
    for bx in (-0.0110, 0.0, 0.0110):
        # Docking post + white kiosk screen
        _add_box_bounds(ob, "prop_steel_dark", bx - 0.0008, bx + 0.0008, 0.0008, 0.0092, -0.0038, -0.0024)
        _add_box_bounds(ob, "prop_white", bx - 0.0011, bx + 0.0011, 0.0072, 0.0096, -0.0040, -0.0022)
        # Stylized parked bike extending along +Z
        _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", bx, 0.0030, -0.0008, 0.0030, 0.0019, 0.0004, segs=10)
        _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", bx, 0.0030, 0.0095, 0.0030, 0.0019, 0.0004, segs=10)
        _add_tube_segment(ob, "prop_youbike_yellow", (bx, 0.0030, 0.0095), (bx, 0.0072, 0.0068), 0.00032, 0.00032, segs=6)
        _add_tube_segment(ob, "prop_youbike_yellow", (bx, 0.0030, -0.0008), (bx, 0.0085, 0.0008), 0.00032, 0.00032, segs=6)
        _add_tube_segment(ob, "prop_white", (bx, 0.0062, 0.0068), (bx, 0.0065, 0.0005), 0.00034, 0.00034, segs=6)
        # Front basket + saddle + handlebars
        _add_box_bounds(ob, "prop_steel_dark", bx - 0.0014, bx + 0.0014, 0.0066, 0.0084, -0.0030, -0.0010)
        _add_box_bounds(ob, "prop_rubber", bx - 0.0010, bx + 0.0010, 0.0074, 0.0081, 0.0058, 0.0078)
        _add_tube_segment(ob, "prop_steel_dark", (bx - 0.0028, 0.0088, 0.0005), (bx + 0.0028, 0.0088, 0.0005), 0.00024, 0.00024, segs=5)
    return ob.write(out_dir / "youbike_rack_unit.obj", "Taipei YouBike 2.0 sidewalk bike-share dock (3 bikes)")


def _gen_planter_hedge_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # 4.5 m granite median/sidewalk planter box + trimmed multi-tone shrub hedge
    _add_box_bounds(ob, "prop_concrete", -0.0225, 0.0225, 0.0, 0.0040, -0.0065, 0.0065)
    _add_box_bounds(ob, "prop_soil", -0.0208, 0.0208, 0.0038, 0.0044, -0.0050, 0.0050)
    _add_box_bounds(ob, "prop_leaf_dark", -0.0205, 0.0205, 0.0042, 0.0092, -0.0052, 0.0052)
    for hx in (-0.014, -0.005, 0.005, 0.014):
        _add_ellipsoid(ob, "prop_leaf_bright", hx, 0.0088, 0.0, 0.0070, 0.0042, 0.0062, segs=7, rings=3)
    return ob.write(out_dir / "planter_hedge_unit.obj", "Granite median/sidewalk planter with trimmed shrub hedge (4.5 m)")


def _gen_drain_grate_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Slotted cast-iron gutter storm-drain grate (1.2 m x 0.44 m)
    _add_box_bounds(ob, "prop_iron_dark", -0.0060, 0.0060, 0.0, 0.0004, -0.0022, 0.0022)
    for sx in (-0.0048, -0.0032, -0.0016, 0.0, 0.0016, 0.0032, 0.0048):
        _add_box_bounds(ob, "prop_signal_body", sx - 0.0004, sx + 0.0004, 0.0004, 0.00055, -0.0018, 0.0018)
    return ob.write(out_dir / "drain_grate_unit.obj", "Roadside slotted cast-iron storm-drain gutter grate (1.2 x 0.44 m)")


def _gen_manhole_cover_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_prism(ob, "prop_iron_dark", 0, 0, 0.0, 0.00038, 0.0040, 0.0040, segs=12, cap_top=True)
    _add_prism(ob, "prop_curb_dark", 0, 0, 0.00038, 0.00048, 0.0032, 0.0032, segs=12, cap_top=True)
    return ob.write(out_dir / "manhole_cover_unit.obj", "Cast-iron circular street manhole cover (0.80 m dia)")


def _gen_lane_arrow_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # White thermoplastic straight arrow pointing +X (3.6 m long)
    _add_box_bounds(ob, "prop_white", -0.0180, 0.0040, 0.0, 0.00042, -0.0018, 0.0018)
    ob.add_tri("prop_white", (0.0040, 0.00042, -0.0052), (0.0180, 0.00042, 0.0), (0.0040, 0.00042, 0.0052), normal=(0, 1, 0))
    return ob.write(out_dir / "lane_arrow_unit.obj", "White thermoplastic straight lane-direction arrow (points +X)")


def _gen_rooftop_water_tank(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Classic Taipei stainless-steel cylindrical rooftop water tank (白鐵水塔)
    leg_pts = ((0.0048, 0.0048), (-0.0048, 0.0048), (0.0048, -0.0048), (-0.0048, -0.0048))
    for lx, lz in leg_pts:
        _add_tube_segment(ob, "prop_steel_dark", (lx * 1.15, 0.0, lz * 1.15), (lx * 0.85, 0.0075, lz * 0.85), 0.00042, 0.00038, segs=6)
    _add_prism(ob, "prop_steel_bright", 0, 0, 0.0072, 0.0215, 0.0068, 0.0068, segs=12, cap_top=True, cap_bot=True)
    # Stiffening horizontal ribs
    for ry in (0.0105, 0.0145, 0.0185):
        _add_prism(ob, "prop_galvanized", 0, 0, ry, ry + 0.0006, 0.0071, 0.0071, segs=12, cap_top=False)
    # Conical stainless top cap + inspection hatch
    _add_prism(ob, "prop_steel_bright", 0, 0, 0.0215, 0.0248, 0.0070, 0.0008, segs=12, cap_top=True)
    _add_prism(ob, "prop_galvanized", 0.0028, 0.0020, 0.0224, 0.0242, 0.0014, 0.0014, segs=6, cap_top=True)
    return ob.write(out_dir / "rooftop_water_tank.obj", "Taipei stainless cylindrical rooftop water tank on 4 angled legs")


def _merge_obj_parts(
    out_dir: pathlib.Path,
    out_name: str,
    comment: str,
    parts: list[tuple[str, float, float, float, float, float, str]],
) -> int:
    """Merge existing sub-unit .obj files into a single composite assembly OBJ (zero code duplication).

    Each part tuple: (filename, tx, ty, tz, rot_y_deg, scale, mat_override_or_empty).
    """
    ob = _new_ob()
    for fname, tx, ty, tz, rot_y_deg, sc, mat_ov in parts:
        raw = (out_dir / fname).read_text(encoding="utf-8")
        verts: list[tuple[float, float, float]] = []
        norms: list[tuple[float, float, float]] = []
        uvs: list[tuple[float, float]] = []
        cur_mat = "prop_steel_dark"
        rad = math.radians(rot_y_deg)
        cy, sy = math.cos(rad), math.sin(rad)

        def xform_p(p: tuple[float, float, float]) -> tuple[float, float, float]:
            lx, ly, lz = p[0] * sc, p[1] * sc, p[2] * sc
            return (tx + lx * cy + lz * sy, ty + ly, tz - lx * sy + lz * cy)

        def xform_n(n: tuple[float, float, float]) -> tuple[float, float, float]:
            nx = n[0] * cy + n[2] * sy
            ny = n[1]
            nz = -n[0] * sy + n[2] * cy
            nl = math.sqrt(nx * nx + ny * ny + nz * nz)
            return (nx / nl, ny / nl, nz / nl) if nl > 1e-6 else (0.0, 1.0, 0.0)

        for line in raw.splitlines():
            s = line.strip()
            if not s or s.startswith("#"):
                continue
            tok = s.split()
            cmd = tok[0]
            if cmd == "v":
                verts.append((float(tok[1]), float(tok[2]), float(tok[3])))
            elif cmd == "vt":
                uvs.append((float(tok[1]), float(tok[2])))
            elif cmd == "vn":
                norms.append((float(tok[1]), float(tok[2]), float(tok[3])))
            elif cmd == "usemtl":
                cur_mat = tok[1]
            elif cmd == "f":
                use_mat = mat_ov if mat_ov else cur_mat
                face_refs: list[tuple[int, int, int]] = []
                for ref in tok[1:]:
                    pieces = ref.split("/")
                    vi = int(pieces[0]) - 1
                    ti = int(pieces[1]) - 1 if len(pieces) > 1 and pieces[1] else -1
                    ni = int(pieces[2]) - 1 if len(pieces) > 2 and pieces[2] else -1
                    p = xform_p(verts[vi])
                    uv = uvs[ti] if 0 <= ti < len(uvs) else (0.0, 0.0)
                    nm = xform_n(norms[ni]) if 0 <= ni < len(norms) else (0.0, 1.0, 0.0)
                    face_refs.append((ob._add_vert(*p), ob._add_uv(*uv), ob._add_norm(*nm)))
                if len(face_refs) >= 3:
                    ob.faces.append((use_mat, face_refs))
    return ob.write(out_dir / out_name, comment)


def _gen_viaduct_pier_unit(out_dir: pathlib.Path) -> int:
    """Reusable concrete T-pier / hammerhead viaduct column (origin at TOP y=0.0 so cap seats flush under deck)."""
    ob = ObjBuilder("props.mtl", xz_decimals=4, y_decimals=4)
    # Hammerhead cap beam (-0.012 .. 0.0), spans local X (-3.6m..+3.6m), Z depth (-1.0m..+1.0m)
    _add_box_bounds(ob, "prop_concrete", -0.036, 0.036, -0.0085, 0.0, -0.0105, 0.0105)
    # Tapered underside haunch (-0.016 .. -0.0085)
    _add_prism(ob, "prop_concrete", 0.0, 0.0, -0.0160, -0.0085, 0.0125, 0.0220, segs=8, cap_top=False, cap_bot=False)
    # Weathering collar band
    _add_prism(ob, "prop_curb_dark", 0.0, 0.0, -0.0200, -0.0160, 0.0118, 0.0126, segs=8, cap_top=False, cap_bot=False)
    # Deep octagonal concrete shaft (-0.160 .. -0.020) embeds cleanly into sloped ground for layer 1..2 viaducts
    _add_prism(ob, "prop_concrete", 0.0, 0.0, -0.1600, -0.0200, 0.0112, 0.0112, segs=8, cap_top=False, cap_bot=True)
    return ob.write(out_dir / "viaduct_pier_unit.obj", "Reusable concrete hammerhead viaduct pier (origin at top deck soffit)")


def _gen_bus_stop_pole(out_dir: pathlib.Path) -> int:
    """Taipei smart E-paper solar bus stop sign pole (2.9 m tall, faces local -Z)."""
    ob = _new_ob()
    # Cast base plinth + slim vertical stanchion
    _add_prism(ob, "prop_curb_dark", 0.0, 0.0, 0.0, 0.0014, 0.0016, 0.0013, segs=8, cap_top=True)
    _add_prism(ob, "prop_steel_dark", 0.0, 0.0, 0.0014, 0.0285, 0.00055, 0.00055, segs=8, cap_top=False)
    # Recessed E-paper route/arrival timetable display panel (1.1..2.1 m)
    _add_box_bounds(ob, "prop_steel_dark", -0.0020, 0.0020, 0.0108, 0.0218, -0.0010, 0.0010)
    _add_box_bounds(ob, "prop_panel_glow", -0.0016, 0.0016, 0.0116, 0.0196, -0.0012, -0.0009)
    _add_box_bounds(ob, "prop_panel_glow", -0.0016, 0.0016, 0.0116, 0.0196, 0.0009, 0.0012)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0018, 0.0018, 0.0198, 0.0215, -0.0012, 0.0012)
    # Top blue circular bus icon disc
    _add_box_bounds(ob, "prop_mrt_blue", -0.0026, 0.0026, 0.0230, 0.0276, -0.0006, 0.0006)
    _add_box_bounds(ob, "prop_white", -0.0018, 0.0018, 0.0242, 0.0266, -0.0008, 0.0008)
    # Compact top solar panel cap (2.9 m)
    _add_box_bounds(ob, "prop_steel_dark", -0.0024, 0.0024, 0.0285, 0.0294, -0.0018, 0.0018)
    return ob.write(out_dir / "bus_stop_pole.obj", "Taipei smart E-paper solar bus stop sign pole (2.9 m)")


def _gen_bus_island_station(out_dir: pathlib.Path) -> int:
    """Taipei dedicated bus-lane median island station (16.0 m X x 2.3 m Z, 20 cm raised platform)."""
    ob = _new_ob()
    # Embedded concrete platform (-0.0025 .. +0.0020) with yellow tactile boarding strips on both sides
    _add_box_bounds(ob, "prop_concrete", -0.0680, 0.0680, -0.0025, 0.0020, -0.0115, 0.0115)
    _add_box_bounds(ob, "prop_curb_dark", -0.0685, 0.0685, -0.0025, 0.0021, -0.0118, -0.0108)
    _add_box_bounds(ob, "prop_curb_dark", -0.0685, 0.0685, -0.0025, 0.0021, 0.0108, 0.0118)
    _add_box_bounds(ob, "prop_yellow_tactile", -0.0620, 0.0620, 0.0020, 0.0022, -0.0102, -0.0080)
    _add_box_bounds(ob, "prop_yellow_tactile", -0.0620, 0.0620, 0.0020, 0.0022, 0.0080, 0.0102)
    # Barrier-free end ramp aprons (1.2 m taper at +/-X ends)
    for sx in (-1.0, 1.0):
        x_in = sx * 0.0680
        x_out = sx * 0.0800
        if sx > 0:
            ob.add_quad("prop_concrete", (x_in, 0.0020, 0.0115), (x_out, 0.0001, 0.0115), (x_out, 0.0001, -0.0115), (x_in, 0.0020, -0.0115))
        else:
            ob.add_quad("prop_concrete", (x_out, 0.0001, 0.0115), (x_in, 0.0020, 0.0115), (x_in, 0.0020, -0.0115), (x_out, 0.0001, -0.0115))
    # 5 slim steel support columns carrying long-corridor canopy (12.6 m span, 2.85 m headroom)
    for px in (-0.056, -0.028, 0.0, 0.028, 0.056):
        _add_box_bounds(ob, "prop_steel_dark", px - 0.0010, px + 0.0010, 0.0020, 0.0285, -0.0012, 0.0012)
    # Sleek cantilevered roof deck + skylight glass + blue transit fascia trim
    _add_box_bounds(ob, "prop_steel_dark", -0.0630, 0.0630, 0.0285, 0.0308, -0.0125, 0.0125)
    _add_box_bounds(ob, "prop_glass_tint", -0.0600, 0.0600, 0.0308, 0.0314, -0.0105, 0.0105)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0632, 0.0632, 0.0288, 0.0304, -0.0128, -0.0124)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0632, 0.0632, 0.0288, 0.0304, 0.0124, 0.0128)
    # Central frosted safety glass windscreen + slatted benches
    _add_box_bounds(ob, "prop_glass_tint", -0.0540, 0.0540, 0.0045, 0.0245, -0.0004, 0.0004)
    for bx in (-0.042, 0.014):
        _add_box_bounds(ob, "prop_wood_slat", bx, bx + 0.026, 0.0064, 0.0070, 0.0014, 0.0052)
        _add_box_bounds(ob, "prop_wood_slat", bx, bx + 0.026, 0.0064, 0.0070, -0.0052, -0.0014)
    # Glowing real-time LED arrival totem at +X boarding end
    _add_box_bounds(ob, "prop_steel_dark", 0.0610, 0.0645, 0.0020, 0.0278, -0.0045, 0.0045)
    _add_box_bounds(ob, "prop_panel_glow", 0.0608, 0.0647, 0.0080, 0.0238, -0.0034, 0.0034)
    _add_box_bounds(ob, "prop_mrt_blue", 0.0607, 0.0648, 0.0240, 0.0272, -0.0042, 0.0042)
    return ob.write(out_dir / "bus_island_station.obj", "Taipei dedicated bus-lane median island station (16 m platform + canopy)")


def generate_prop_library(out_dir: pathlib.Path) -> dict[str, int]:
    """Generate all reusable street-prop units + 4 composite assemblies and return {filename: tri_count}."""
    out_dir.mkdir(parents=True, exist_ok=True)
    _write_props_mtl(out_dir)
    generators = (
        ("pole_base_plinth.obj", _gen_pole_base_plinth),
        ("traffic_mast_cantilever.obj", _gen_traffic_mast_cantilever),
        ("traffic_signal_housing_3.obj", _gen_traffic_signal_housing_3),
        ("signal_lens.obj", _gen_signal_lens),
        ("pedestrian_signal_post.obj", _gen_pedestrian_signal_post),
        ("street_sign_blade.obj", _gen_street_sign_blade),
        ("street_sign_face.obj", _gen_street_sign_face),
        ("street_lamp_pole.obj", _gen_street_lamp_pole),
        ("street_lamp_arm.obj", _gen_street_lamp_arm),
        ("street_lamp_sign_frame.obj", _gen_street_lamp_sign_frame),
        ("street_lamp_sign_face.obj", _gen_street_lamp_sign_face),
        ("bollard_post.obj", _gen_bollard_post),
        ("tactile_tile_unit.obj", _gen_tactile_tile_unit),
        ("zebra_stripe_unit.obj", _gen_zebra_stripe_unit),
        ("utility_box_taipei.obj", _gen_utility_box_taipei),
        ("bus_shelter_unit.obj", _gen_bus_shelter_unit),
        ("hydrant_taipei.obj", _gen_hydrant_taipei),
        ("trash_bin_taipei.obj", _gen_trash_bin_taipei),
        ("scooter_taipei.obj", _gen_scooter_taipei),
        ("tree_trunk_unit.obj", _gen_tree_trunk_unit),
        ("tree_canopy_unit.obj", _gen_tree_canopy_unit),
        ("rooftop_water_tank.obj", _gen_rooftop_water_tank),
        ("sedan_taxi_taipei.obj", _gen_sedan_taxi_taipei),
        ("sedan_car_taipei.obj", _gen_sedan_car_taipei),
        ("city_bus_taipei.obj", _gen_city_bus_taipei),
        ("shopfront_arcade_unit.obj", _gen_shopfront_arcade_unit),
        ("vertical_sign_unit.obj", _gen_vertical_sign_unit),
        ("vertical_sign_frame.obj", _gen_vertical_sign_frame),
        ("ac_unit_taipei.obj", _gen_ac_unit_taipei),
        ("balcony_bay_unit.obj", _gen_balcony_bay_unit),
        ("overhead_gantry_sign.obj", _gen_overhead_gantry_sign),
        ("mrt_entrance_canopy.obj", _gen_mrt_entrance_canopy),
        ("youbike_rack_unit.obj", _gen_youbike_rack_unit),
        ("planter_hedge_unit.obj", _gen_planter_hedge_unit),
        ("drain_grate_unit.obj", _gen_drain_grate_unit),
        ("manhole_cover_unit.obj", _gen_manhole_cover_unit),
        ("lane_arrow_unit.obj", _gen_lane_arrow_unit),
        ("viaduct_pier_unit.obj", _gen_viaduct_pier_unit),
        ("bus_stop_pole.obj", _gen_bus_stop_pole),
        ("bus_island_station.obj", _gen_bus_island_station),
    )
    stats: dict[str, int] = {}
    for fname, fn in generators:
        stats[fname] = fn(out_dir)

    # Composite assemblies built verbatim from the modular sub-units above (zero geometry duplication)
    assemblies = (
        ("street_lamp_assembly.obj", "Composite sidewalk gooseneck LED street lamp (arm spans local -Z)", [
            ("pole_base_plinth.obj", 0.0, 0.0, 0.0, 0.0, 0.82, ""),
            ("street_lamp_pole.obj", 0.0, 0.0, 0.0, 0.0, 1.0, ""),
            ("street_lamp_arm.obj", 0.0, 0.0695, 0.0, 0.0, 1.0, ""),
        ]),
        ("street_lamp_median_assembly.obj", "Composite median dual-arm LED street lamp (arms span local +-Z)", [
            ("pole_base_plinth.obj", 0.0, 0.0, 0.0, 0.0, 0.78, ""),
            ("street_lamp_pole.obj", 0.0, 0.0, 0.0, 0.0, 1.0, ""),
            ("street_lamp_arm.obj", 0.0, 0.0695, 0.0, 0.0, 1.0, ""),
            ("street_lamp_arm.obj", 0.0, 0.0695, 0.0, 180.0, 1.0, ""),
        ]),
        ("tree_banyan_assembly.obj", "Composite Taipei banyan street tree (pit + trunk + sculpted smooth 11-tuft crown)", [
            ("tree_trunk_unit.obj", 0.0, 0.0, 0.0, 0.0, 1.0, ""),
            ("tree_canopy_unit.obj", 0.000, 0.029, 0.000, 0.0, 1.12, ""),
        ]),
        ("traffic_signal_assembly.obj", "Composite cantilever traffic mast + 3-aspect housing + glowing red lens + street sign", [
            ("pole_base_plinth.obj", 0.0, 0.0, 0.0, 0.0, 1.0, ""),
            ("traffic_mast_cantilever.obj", 0.0, 0.0, 0.0, 0.0, 1.0, ""),
            ("traffic_signal_housing_3.obj", 0.0, 0.0528, -0.064, 0.0, 1.0, ""),
            ("signal_lens.obj", -0.0021, 0.0528, -0.0688, 0.0, 1.0, "prop_signal_red"),
            ("signal_lens.obj", -0.0021, 0.0528, -0.0640, 0.0, 1.0, ""),
            ("signal_lens.obj", -0.0021, 0.0528, -0.0592, 0.0, 1.0, ""),
            ("street_sign_blade.obj", 0.0, 0.0525, -0.032, 0.0, 1.0, ""),
        ]),
    )
    for out_name, comment, parts in assemblies:
        stats[out_name] = _merge_obj_parts(out_dir, out_name, comment, parts)
    return stats
