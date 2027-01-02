"""Modular, zero-trademark 1 cm-precision reusable 3D street-prop & unit library.

Generates 34 standalone Wavefront .obj files under assets/props/ plus props.mtl.
Every unit is saved ONCE on disk and instanced across scenes via .scene manifests
(powered by ObjAssetCache + `include` in src/io/).

World scale: 1.0 unit = 100 m => 0.0100 = 1.0 m, 0.0010 = 10 cm, 0.0001 = 1 cm.
"""

from __future__ import annotations

from dataclasses import dataclass
import math
import pathlib

from .geometry import ObjBuilder
from .prop_textures import generate_prop_atlas, prop_tile_uv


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


def _add_foliage_clump(
    ob: ObjBuilder,
    mat: str,
    cx: float,
    cy: float,
    cz: float,
    rx: float,
    ry: float,
    rz: float,
    seed: int = 0,
) -> None:
    """Jittered 12-vertex / 20-triangle icosahedron with flat per-triangle outward normals."""
    phi = (1.0 + math.sqrt(5.0)) * 0.5
    inv_len = 1.0 / math.sqrt(1.0 + phi * phi)
    base_verts = (
        (-1.0,  phi, 0.0), ( 1.0,  phi, 0.0), (-1.0, -phi, 0.0), ( 1.0, -phi, 0.0),
        (0.0, -1.0,  phi), (0.0,  1.0,  phi), (0.0, -1.0, -phi), (0.0,  1.0, -phi),
        ( phi, 0.0, -1.0), ( phi, 0.0,  1.0), (-phi, 0.0, -1.0), (-phi, 0.0,  1.0),
    )
    ico_faces = (
        (0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11),
        (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
        (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9),
        (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1),
    )
    pts: list[tuple[float, float, float]] = []
    for vi, (bx, by, bz) in enumerate(base_verts):
        h = ((seed * 73856093) ^ (vi * 19349663) ^ 0x9E3779B9) & 0xFFFFFFFF
        h = ((h ^ (h >> 16)) * 0x7FEB352D) & 0xFFFFFFFF
        h = ((h ^ (h >> 15)) * 0x846CA68B) & 0xFFFFFFFF
        j = 0.84 + 0.34 * ((h & 0xFFFF) / 65535.0)
        pts.append((cx + bx * inv_len * rx * j, cy + by * inv_len * ry * j, cz + bz * inv_len * rz * j))
    for i0, i1, i2 in ico_faces:
        p0, p1, p2 = pts[i0], pts[i1], pts[i2]
        e1x, e1y, e1z = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
        e2x, e2y, e2z = p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]
        nx = e1y * e2z - e1z * e2y
        ny = e1z * e2x - e1x * e2z
        nz = e1x * e2y - e1y * e2x
        mx = (p0[0] + p1[0] + p2[0]) / 3.0 - cx
        my = (p0[1] + p1[1] + p2[1]) / 3.0 - cy
        mz = (p0[2] + p1[2] + p2[2]) / 3.0 - cz
        if nx * mx + ny * my + nz * mz < 0.0:
            ob.add_tri(mat, p0, p2, p1)
        else:
            ob.add_tri(mat, p0, p1, p2)


def _add_trapezoid_x(
    ob: ObjBuilder,
    mat: str,
    x0_bot: float,
    x1_bot: float,
    x0_top: float,
    x1_top: float,
    y0: float,
    y1: float,
    z_bot: float,
    z_top: float,
) -> None:
    """Closed tapered prism extruded along Y with outward CCW quads (for raked windshields & hoods)."""
    b00 = (x0_bot, y0, -z_bot)
    b10 = (x1_bot, y0, -z_bot)
    b11 = (x1_bot, y0,  z_bot)
    b01 = (x0_bot, y0,  z_bot)
    t00 = (x0_top, y1, -z_top)
    t10 = (x1_top, y1, -z_top)
    t11 = (x1_top, y1,  z_top)
    t01 = (x0_top, y1,  z_top)
    # Top (+Y), Bottom (-Y), Front (+X), Rear (-X), +Z side, -Z side
    ob.add_quad(mat, t01, t11, t10, t00)
    ob.add_quad(mat, b00, b10, b11, b01)
    ob.add_quad(mat, b11, b10, t10, t11)
    ob.add_quad(mat, b00, b01, t01, t00)
    ob.add_quad(mat, b01, b11, t11, t01)
    ob.add_quad(mat, b10, b00, t00, t10)


def _add_textured_box_z(
    ob: ObjBuilder,
    body_mat: str,
    x0: float,
    x1: float,
    y0: float,
    y1: float,
    z0: float,
    z1: float,
    front_mat: str | None = None,
    front_uv: tuple[float, float, float, float] | None = None,
    back_mat: str | None = None,
    back_uv: tuple[float, float, float, float] | None = None,
    top_mat: str | None = None,
) -> None:
    """Single 12-tri box with optional textured -Z (front) and +Z (back) faces (zero coplanar duplicates)."""
    if x1 <= x0 or y1 <= y0 or z1 <= z0:
        return
    # Front (-Z): viewer at -Z looking +Z has LEFT=+X (x1), RIGHT=-X (x0)
    if front_mat and front_uv:
        u0, v0, u1, v1 = front_uv
        ob.add_quad(front_mat, (x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, -1))
    else:
        ob.add_quad(body_mat, (x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), normal=(0, 0, -1))
    # Back (+Z): viewer at +Z looking -Z has LEFT=-X (x0), RIGHT=+X (x1)
    if back_mat and back_uv:
        u0, v0, u1, v1 = back_uv
        ob.add_quad(back_mat, (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, 1))
    else:
        ob.add_quad(body_mat, (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), normal=(0, 0, 1))
    # Left (-X), Right (+X), Top (+Y), Bottom (-Y)
    ob.add_quad(body_mat, (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), normal=(-1, 0, 0))
    ob.add_quad(body_mat, (x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), normal=(1, 0, 0))
    ob.add_quad(top_mat or body_mat, (x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0), normal=(0, 1, 0))
    ob.add_quad(body_mat, (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), normal=(0, -1, 0))


def _add_textured_box_x(
    ob: ObjBuilder,
    body_mat: str,
    x0: float,
    x1: float,
    y0: float,
    y1: float,
    z0: float,
    z1: float,
    neg_x_mat: str | None = None,
    neg_x_uv: tuple[float, float, float, float] | None = None,
) -> None:
    """Single 12-tri box with optional textured -X face (viewer LEFT=-Z, RIGHT=+Z)."""
    if x1 <= x0 or y1 <= y0 or z1 <= z0:
        return
    if neg_x_mat and neg_x_uv:
        u0, v0, u1, v1 = neg_x_uv
        ob.add_quad(neg_x_mat, (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(-1, 0, 0))
    else:
        ob.add_quad(body_mat, (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), normal=(-1, 0, 0))
    ob.add_quad(body_mat, (x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), normal=(1, 0, 0))
    ob.add_quad(body_mat, (x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), normal=(0, 0, -1))
    ob.add_quad(body_mat, (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), normal=(0, 0, 1))
    ob.add_quad(body_mat, (x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0), normal=(0, 1, 0))
    ob.add_quad(body_mat, (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), normal=(0, -1, 0))


def _add_textured_box_top(
    ob: ObjBuilder,
    body_mat: str,
    x0: float,
    x1: float,
    y0: float,
    y1: float,
    z0: float,
    z1: float,
    top_mat: str,
    top_uv: tuple[float, float, float, float],
) -> None:
    """Single 12-tri box with UV-mapped +Y top face."""
    if x1 <= x0 or y1 <= y0 or z1 <= z0:
        return
    u0, v0, u1, v1 = top_uv
    ob.add_quad(top_mat, (x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0), (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 1, 0))
    ob.add_quad(body_mat, (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1), normal=(0, -1, 0))
    ob.add_quad(body_mat, (x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0), normal=(0, 0, -1))
    ob.add_quad(body_mat, (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1), normal=(0, 0, 1))
    ob.add_quad(body_mat, (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0), normal=(-1, 0, 0))
    ob.add_quad(body_mat, (x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1), normal=(1, 0, 0))


def _add_textured_disc_z(
    ob: ObjBuilder,
    mat: str,
    cy: float,
    r: float,
    z_face: float,
    uv_rect: tuple[float, float, float, float],
    segs: int = 16,
    rot_deg: float = 0.0,
) -> None:
    """Single-layer UV-mapped n-gon disc facing -Z (viewer LEFT=+X maps to u0)."""
    u0, v0, u1, v1 = uv_rect
    uc = 0.5 * (u0 + u1)
    vc = 0.5 * (v0 + v1)
    hu = 0.5 * (u1 - u0)
    hv = 0.5 * (v1 - v0)
    c = (0.0, cy, z_face)
    r0 = math.radians(rot_deg)
    for i in range(segs):
        a0 = r0 + (i / segs) * 2.0 * math.pi
        a1 = r0 + ((i + 1) / segs) * 2.0 * math.pi
        x0, dy0 = r * math.cos(a0), r * math.sin(a0)
        x1, dy1 = r * math.cos(a1), r * math.sin(a1)
        p0 = (x0, cy + dy0, z_face)
        p1 = (x1, cy + dy1, z_face)
        t0 = (uc - (x0 / r) * hu, vc + (dy0 / r) * hv)
        t1 = (uc - (x1 / r) * hu, vc + (dy1 / r) * hv)
        ob.add_tri(mat, c, p1, p0, (uc, vc), t1, t0, normal=(0, 0, -1))


def _add_textured_tri_z(
    ob: ObjBuilder,
    mat: str,
    pts2d: tuple[tuple[float, float], tuple[float, float], tuple[float, float]],
    uvs2d: tuple[tuple[float, float], tuple[float, float], tuple[float, float]],
    z_face: float,
) -> None:
    """Single-triangle UV-mapped face facing -Z with exact per-vertex UV pairing."""
    (x0, y0), (x1, y1), (x2, y2) = pts2d
    p0, p1, p2 = (x0, y0, z_face), (x1, y1, z_face), (x2, y2, z_face)
    cross_z = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0)
    if cross_z > 0.0:
        ob.add_tri(mat, p0, p2, p1, uvs2d[0], uvs2d[2], uvs2d[1], normal=(0, 0, -1))
    else:
        ob.add_tri(mat, p0, p1, p2, uvs2d[0], uvs2d[1], uvs2d[2], normal=(0, 0, -1))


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

newmtl prop_mrt_brown
Kd 0.62 0.40 0.16
Ks 0.45 0.40 0.34
Pm 0.0
Pr 0.28
illum 2

newmtl prop_mrt_red
Kd 0.80 0.14 0.16
Ks 0.65 0.55 0.55
Pm 0.0
Pr 0.22
illum 2

newmtl prop_mrt_green
Kd 0.06 0.50 0.28
Ks 0.55 0.65 0.60
Pm 0.0
Pr 0.24
illum 2

newmtl prop_mrt_orange
Kd 0.90 0.52 0.08
Ks 0.65 0.58 0.46
Pm 0.0
Pr 0.22
illum 2

newmtl prop_mrt_yellow
Kd 0.88 0.72 0.08
Ks 0.65 0.62 0.46
Pm 0.0
Pr 0.22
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

newmtl prop_palm_trunk
Kd 0.56 0.54 0.50
illum 2

newmtl prop_palm_crown
Kd 0.14 0.34 0.16
illum 2

newmtl prop_awning_red
Kd 0.72 0.18 0.16
illum 2

newmtl prop_awning_teal
Kd 0.12 0.44 0.42
illum 2

newmtl prop_post_green
Kd 0.09 0.42 0.22
Ks 0.65 0.72 0.68
Pm 0.20
Pr 0.32
illum 2

newmtl prop_post_red
Kd 0.76 0.13 0.11
Ks 0.65 0.60 0.60
Pm 0.20
Pr 0.32
illum 2

newmtl prop_terracotta_roof
Kd 0.66 0.27 0.18
illum 2

newmtl prop_suv_navy
Kd 0.13 0.22 0.36
Ks 0.90 0.92 0.96
Pm 0.15
Pr 0.18
Ni 1.50
illum 2

newmtl prop_suv_white
Kd 0.88 0.89 0.90
Ks 0.90 0.92 0.94
Pm 0.0
Pr 0.18
Ni 1.50
illum 2

newmtl prop_police_blue
Kd 0.06 0.20 0.56
Ks 0.72 0.78 0.88
Pm 0.15
Pr 0.26
illum 2

newmtl prop_brick_school
Kd 0.62 0.29 0.21
illum 2

newmtl prop_elder_sage
Kd 0.38 0.56 0.44
Ks 0.45 0.52 0.48
Pm 0.10
Pr 0.34
illum 2

newmtl prop_beacon_blue
Kd 0.10 0.42 1.0
Ke 4.2 8.0 16.0
illum 2

newmtl prop_conv_orange
Kd 0.90 0.42 0.08
Ke 1.25 0.52 0.08
illum 2

newmtl prop_conv_green
Kd 0.06 0.56 0.28
Ke 0.10 0.92 0.42
illum 2

newmtl prop_bank_navy
Kd 0.07 0.14 0.30
Ks 0.72 0.76 0.84
Pm 0.25
Pr 0.24
illum 2

newmtl prop_bank_gold
Kd 0.78 0.62 0.24
Ks 0.92 0.86 0.62
Pm 0.88
Pr 0.22
illum 3

newmtl prop_sign_red
Kd 0.84 0.10 0.10
Ks 0.55 0.55 0.55
Pm 0.0
Pr 0.30
illum 2

newmtl prop_sign_yellow
Kd 0.96 0.78 0.08
Ks 0.55 0.55 0.50
Pm 0.0
Pr 0.28
illum 2

newmtl prop_mirror_chrome
Kd 0.94 0.95 0.97
Ks 0.98 0.99 1.00
Pm 1.0
Pr 0.004
illum 3

newmtl prop_safety_orange
Kd 0.92 0.34 0.04
Ks 0.65 0.55 0.45
Pm 0.0
Pr 0.24
Ni 1.48
illum 2

newmtl prop_atlas_sign
Kd 1.0 1.0 1.0
Ks 0.55 0.55 0.55
Pm 0.0
Pr 0.26
Ni 1.48
map_Kd prop_atlas.png
illum 2

newmtl prop_atlas_matte
Kd 1.0 1.0 1.0
map_Kd prop_atlas.png
illum 2

newmtl prop_atlas_lit
Kd 1.0 1.0 1.0
Ke 1.15 1.15 1.15
map_Kd prop_atlas.png
map_Ke prop_atlas.png
illum 2

newmtl prop_atlas_lightbox
Kd 1.0 1.0 1.0
Ke 0.32 0.32 0.32
map_Kd prop_atlas.png
map_Ke prop_atlas.png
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
    # Single 12-tri tactile paving slab with textured guide ribs on top (+Y)
    _add_textured_box_top(ob, "prop_yellow_tactile", -0.0030, 0.0030, 0.0, 0.00035, -0.0100, 0.0100,
                          "prop_atlas_matte", prop_tile_uv("tactile_tile_top"))
    return ob.write(out_dir / "tactile_tile_unit.obj", "Taipei yellow tactile paving module (textured ribs, 2.0 x 0.6 m)")

def _gen_zebra_stripe_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # 3.6 m long (X) x 0.54 m wide (Z) x 4 cm beveled paint stripe
    _add_box_bounds(ob, "prop_white", -0.0180, 0.0180, 0.0, 0.00042, -0.0027, 0.0027)
    return ob.write(out_dir / "zebra_stripe_unit.obj", "Crosswalk zebra stripe unit (3.6 x 0.54 m along X)")


def _gen_utility_box_taipei(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    door_uv = prop_tile_uv("utility_box_door")
    # Concrete plinth (1.36 x 0.88 x 0.24 m) + textured sage-green cabinet + rain cap
    _add_box_bounds(ob, "prop_concrete", -0.0068, 0.0068, 0.0, 0.0024, -0.0044, 0.0044)
    _add_textured_box_z(ob, "prop_utility_sage", -0.0062, 0.0062, 0.0024, 0.0144, -0.0038, 0.0038,
                        "prop_atlas_matte", door_uv, "prop_atlas_matte", door_uv)
    _add_box_bounds(ob, "prop_curb_dark", -0.0066, 0.0066, 0.0144, 0.0154, -0.0042, 0.0042)
    return ob.write(out_dir / "utility_box_taipei.obj", "Taipei sage-green sidewalk transformer/signal cabinet (textured doors)")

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
    bin_uv = prop_tile_uv("trash_bin_front")
    _add_box_bounds(ob, "prop_curb_dark", -0.0044, 0.0044, 0.0, 0.0008, -0.0022, 0.0022)
    _add_textured_box_z(ob, "prop_steel_bright", -0.0045, 0.0045, 0.0008, 0.0086, -0.0023, 0.0023,
                        "prop_atlas_matte", bin_uv, "prop_atlas_matte", bin_uv)
    _add_box_bounds(ob, "prop_steel_dark", -0.0047, 0.0047, 0.0086, 0.0108, -0.0024, 0.0024)
    return ob.write(out_dir / "trash_bin_taipei.obj", "Dual-compartment brushed stainless Taipei trash/recycling bin (textured)")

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
    # Flared root collar + tall 2.6 m clear trunk + organic spreading forked banyan limbs & twigs
    _add_prism(ob, "prop_bark", 0, 0, 0.0005, 0.0070, 0.0036, 0.0022, segs=8)
    _add_tube_segment(ob, "prop_bark", (0.0, 0.0065, 0.0), (0.0009, 0.0205, -0.0006), 0.0022, 0.0017, segs=7)
    _add_tube_segment(ob, "prop_bark", (0.0009, 0.0200, -0.0006), (0.0, 0.0320, 0.0005), 0.0017, 0.0013, segs=7)
    limbs = (
        ((0.0002, 0.0265, 0.0), (0.0135, 0.0395, 0.0075), 0.0011, 0.0006),
        ((0.0, 0.0278, 0.0002), (-0.0128, 0.0415, 0.0062), 0.0010, 0.0006),
        ((0.0, 0.0290, 0.0), (-0.0018, 0.0425, -0.0125), 0.0010, 0.0006),
        ((0.0005, 0.0280, -0.0002), (0.0095, 0.0405, -0.0092), 0.0009, 0.0005),
    )
    twigs = (
        ((0.0080, 0.0345, 0.0045), (0.0185, 0.0455, 0.0022)),
        ((0.0095, 0.0365, 0.0058), (0.0110, 0.0468, 0.0155)),
        ((-0.0075, 0.0360, 0.0038), (-0.0178, 0.0460, 0.0102)),
        ((-0.0088, 0.0380, 0.0044), (-0.0152, 0.0475, -0.0042)),
        ((-0.0012, 0.0375, -0.0072), (0.0072, 0.0470, -0.0152)),
        ((-0.0014, 0.0390, -0.0088), (-0.0102, 0.0480, -0.0160)),
    )
    for p0, p1, r0, r1 in limbs:
        _add_tube_segment(ob, "prop_bark", p0, p1, r0, r1, segs=6, cap_end=True)
    for p0, p1 in twigs:
        _add_tube_segment(ob, "prop_bark", p0, p1, 0.00050, 0.00025, segs=5, cap_end=True)
    return ob.write(out_dir / "tree_trunk_unit.obj", "Granite tree pit + flared branching boulevard trunk (2.6 m clear)")


def _gen_tree_canopy_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Organic 13-cluster layered umbrella banyan crown with flat-faceted leaf clumps & sunlit air gaps (~260 tris)
    tufts = (
        ("prop_leaf_deep",    0.0000, 0.0110,  0.0000, 0.0146, 0.0068, 0.0140),
        ("prop_leaf_deep",   -0.0185, 0.0094, -0.0102, 0.0124, 0.0060, 0.0108),
        ("prop_leaf_deep",    0.0190, 0.0098, -0.0094, 0.0118, 0.0058, 0.0112),
        ("prop_leaf_dark",   -0.0218, 0.0142,  0.0096, 0.0116, 0.0066, 0.0108),
        ("prop_leaf_dark",    0.0226, 0.0148,  0.0092, 0.0122, 0.0064, 0.0102),
        ("prop_leaf_dark",    0.0018, 0.0144, -0.0214, 0.0124, 0.0068, 0.0108),
        ("prop_leaf_dark",   -0.0032, 0.0138,  0.0204, 0.0128, 0.0062, 0.0104),
        ("prop_leaf_bright",  0.0148, 0.0208,  0.0098, 0.0112, 0.0066, 0.0106),
        ("prop_leaf_bright", -0.0156, 0.0214,  0.0104, 0.0114, 0.0064, 0.0102),
        ("prop_leaf_bright",  0.0008, 0.0228, -0.0136, 0.0118, 0.0066, 0.0106),
        ("prop_leaf_sun",    -0.0092, 0.0272,  0.0036, 0.0102, 0.0058, 0.0094),
        ("prop_leaf_sun",     0.0096, 0.0278, -0.0046, 0.0098, 0.0056, 0.0090),
        ("prop_leaf_sun",    -0.0012, 0.0298, -0.0012, 0.0092, 0.0052, 0.0086),
    )
    for ti, (mat, cx, cy, cz, rx, ry, rz) in enumerate(tufts):
        _add_foliage_clump(ob, mat, cx, cy, cz, rx, ry, rz, seed=101 + ti * 37)
    return ob.write(out_dir / "tree_canopy_unit.obj", "Organic 13-cluster faceted subtropical banyan crown (4 natural greens)")


def _build_sedan(out_dir: pathlib.Path, fname: str, body_mat: str, is_taxi: bool) -> int:
    ob = _new_ob()
    # 4.4 m long along local +X (front +X, glowing red taillights -X)
    # 4 tires + alloy rims
    for wx in (-0.0135, 0.0135):
        for wz in (-0.0078, 0.0078):
            _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", wx, 0.0031, wz, 0.0031, 0.0018, 0.0010, segs=10)
    # Lower chassis skirt & bumpers
    _add_box_bounds(ob, "prop_signal_body", -0.0220, 0.0220, 0.0028, 0.0046, -0.0088, 0.0088)
    # Main sculpted sedan lower body
    _add_box_bounds(ob, body_mat, -0.0216, 0.0216, 0.0044, 0.0086, -0.0086, 0.0086)
    # Sloped hood nose & slightly tapered trunk deck
    _add_trapezoid_x(ob, body_mat, 0.0088, 0.0218, 0.0088, 0.0206, 0.0082, 0.0094, 0.0084, 0.0079)
    _add_trapezoid_x(ob, body_mat, -0.0216, -0.0110, -0.0206, -0.0110, 0.0082, 0.0093, 0.0084, 0.0079)
    # Front dark grille inset
    _add_box_bounds(ob, "prop_signal_body", 0.0215, 0.0221, 0.0048, 0.0070, -0.0044, 0.0044)
    # Sleek raked-windshield greenhouse cabin (tapered inward toward roof)
    _add_trapezoid_x(ob, "prop_glass_tint", -0.0135, 0.0108, -0.0092, 0.0046, 0.0088, 0.0140, 0.0078, 0.0068)
    # Body-colored roof panel & slender A/C pillar accent trim
    _add_trapezoid_x(ob, body_mat, -0.0094, 0.0048, -0.0090, 0.0044, 0.0138, 0.0146, 0.0069, 0.0066)
    for px in (-0.0022,):
        _add_box_bounds(ob, body_mat, px - 0.0005, px + 0.0005, 0.0090, 0.0138, -0.0073, -0.0068)
        _add_box_bounds(ob, body_mat, px - 0.0005, px + 0.0005, 0.0090, 0.0138, 0.0068, 0.0073)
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
        _add_box_bounds(ob, "prop_signal_body", -0.0022, 0.0022, 0.0146, 0.0152, -0.0028, 0.0028)
        _add_box_bounds(ob, "prop_lamp_glow", -0.0018, 0.0018, 0.0152, 0.0169, -0.0026, 0.0026)
        _add_box_bounds(ob, "prop_signal_body", -0.0018, 0.0018, 0.0169, 0.0173, -0.0026, 0.0026)
    label = "Taipei yellow taxi (小黃, raked cabin, faces +X)" if is_taxi else "Taipei commuter sedan (raked cabin, faces +X)"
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
    # Taiwanese split-AC outdoor condenser (0.85 x 0.65 x 0.35 m), textured front grille (-Z)
    _add_textured_box_z(ob, "prop_ac_body", -0.00425, 0.00425, 0.0, 0.0065, -0.00175, 0.00175,
                        "prop_atlas_matte", prop_tile_uv("ac_unit_front"))
    _add_box_bounds(ob, "prop_curb_dark", -0.0044, 0.0044, 0.0064, 0.0069, -0.0019, 0.0019)
    for bx in (-0.0032, 0.0032):
        _add_box_bounds(ob, "prop_steel_dark", bx - 0.0003, bx + 0.0003, -0.0006, 0.0, -0.0016, 0.0022)
        _add_box_bounds(ob, "prop_steel_dark", bx - 0.0003, bx + 0.0003, -0.0034, 0.0004, 0.0018, 0.0024)
    return ob.write(out_dir / "ac_unit_taipei.obj", "Taiwanese split-AC outdoor condenser unit (textured fan front, -Z)")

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
    hz = 0.0675
    y_clear = 0.0620
    board_uv = prop_tile_uv("overhead_gantry_board")
    for sz in (-hz, hz):
        _add_prism(ob, "prop_concrete", 0, sz, 0.0, 0.0040, 0.0045, 0.0038, segs=8, cap_top=True)
        _add_prism(ob, "prop_galvanized", 0, sz, 0.0040, y_clear + 0.0180, 0.0022, 0.0019, segs=10, cap_top=True)
    for ty in (y_clear + 0.0025, y_clear + 0.0145):
        _add_box_bounds(ob, "prop_galvanized", -0.0014, 0.0014, ty - 0.0014, ty + 0.0014, -hz, hz)
    for dz in (-0.052, -0.032, -0.012, 0.008, 0.028, 0.048):
        _add_box_bounds(ob, "prop_steel_dark", -0.0010, 0.0010, y_clear + 0.0025, y_clear + 0.0145, dz - 0.0006, dz + 0.0006)
    # Two clean UV-mapped emerald-green directional boards facing -X (zero coplanar layers)
    for cz in (-0.028, 0.022):
        _add_textured_box_x(ob, "prop_sign_green", -0.0032, -0.0015, y_clear + 0.0010, y_clear + 0.0195,
                            cz - 0.0215, cz + 0.0215, "prop_atlas_sign", board_uv)
    return ob.write(out_dir / "overhead_gantry_sign.obj", "Taiwanese emerald-green overhead directional gantry (textured boards, -X)")

def _gen_mrt_entrance_canopy(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Taipei Metro curved steel-and-glass escalator entrance canopy (5.8 m X x 3.0 m Z x 3.45 m Y, open -X)
    # Sidewalk collar plinth framing a dark sunken stairwell throat opening
    _add_box_bounds(ob, "prop_concrete", -0.0290, 0.0290, 0.0, 0.0018, 0.0112, 0.0150)
    _add_box_bounds(ob, "prop_concrete", -0.0290, 0.0290, 0.0, 0.0018, -0.0150, -0.0112)
    _add_box_bounds(ob, "prop_concrete", 0.0245, 0.0290, 0.0, 0.0018, -0.0112, 0.0112)
    # Dark recessed descending stairwell throat + stepped stair treads + stainless center handrail
    _add_box_bounds(ob, "prop_signal_body", -0.0260, 0.0250, 0.0, 0.0005, -0.0112, 0.0112)
    for si in range(6):
        sx0 = -0.0240 + si * 0.0076
        sy_top = 0.0018 - si * 0.00022
        _add_box_bounds(ob, "prop_curb_dark", sx0, sx0 + 0.0068, 0.0005, max(0.0007, sy_top), -0.0108, 0.0108)
    _add_tube_segment(ob, "prop_steel_bright", (-0.0265, 0.0092, 0.0), (0.0220, 0.0092, 0.0), 0.00040, 0.00040, segs=6, cap_end=True)
    for hx in (-0.024, -0.008, 0.008, 0.021):
        _add_prism(ob, "prop_steel_bright", hx, 0.0, 0.0006, 0.0092, 0.00036, 0.00036, segs=6, cap_top=True)
    # Dark granite parapet curb walls flanking stairwell
    _add_box_bounds(ob, "prop_curb_dark", -0.0260, 0.0280, 0.0018, 0.0110, 0.0118, 0.0145)
    _add_box_bounds(ob, "prop_curb_dark", -0.0260, 0.0280, 0.0018, 0.0110, -0.0145, -0.0118)
    _add_box_bounds(ob, "prop_curb_dark", 0.0255, 0.0285, 0.0018, 0.0110, -0.0145, 0.0145)
    # Steel portal ribs + tinted glass side panels
    for px in (-0.024, -0.008, 0.008, 0.024):
        _add_box_bounds(ob, "prop_steel_dark", px - 0.0009, px + 0.0009, 0.0108, 0.0320, 0.0124, 0.0140)
        _add_box_bounds(ob, "prop_steel_dark", px - 0.0009, px + 0.0009, 0.0108, 0.0320, -0.0140, -0.0124)
    _add_box_bounds(ob, "prop_glass_tint", -0.024, 0.024, 0.0112, 0.0300, 0.0128, 0.0135)
    _add_box_bounds(ob, "prop_glass_tint", -0.024, 0.024, 0.0112, 0.0300, -0.0135, -0.0128)
    # Barrel-vault arched glass canopy roof + Taipei Metro blue accent fascia
    _add_box_bounds(ob, "prop_steel_dark", -0.0295, 0.0295, 0.0315, 0.0334, -0.0165, 0.0165)
    _add_prism(ob, "prop_glass_tint", -0.0280, 0.0, 0.0334, 0.0368, 0.0148, 0.0095, segs=6, cap_top=True)
    _add_box_bounds(ob, "prop_glass_tint", -0.0285, 0.0285, 0.0334, 0.0358, -0.0142, 0.0142)
    _add_box_bounds(ob, "prop_steel_bright", -0.0292, 0.0292, 0.0356, 0.0366, -0.0095, 0.0095)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0298, -0.0288, 0.0308, 0.0342, -0.0166, 0.0166)
    _add_box_bounds(ob, "prop_panel_glow", -0.0299, -0.0295, 0.0314, 0.0334, -0.0095, 0.0095)
    # Iconic Metro station totem pillar next to entry (-X, -Z)
    _add_box_bounds(ob, "prop_steel_dark", -0.0355, -0.0310, 0.0, 0.0390, -0.0165, -0.0125)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0357, -0.0308, 0.0285, 0.0378, -0.0167, -0.0123)
    _add_box_bounds(ob, "prop_hydrant_red", -0.0358, -0.0307, 0.0240, 0.0280, -0.0168, -0.0122)
    return ob.write(out_dir / "mrt_entrance_canopy.obj", "Taipei Metro curved steel-and-glass entrance canopy with totem pillar")


def _gen_mrt_exit_box_canopy(out_dir: pathlib.Path) -> int:
    """Modern Taipei Metro cantilevered flat architectural box pavilion (5.8 m X x 3.0 m Z x 3.5 m Y, open -X)."""
    ob = _new_ob()
    # Flush sidewalk coping around dark descending stairwell throat
    _add_box_bounds(ob, "prop_concrete", -0.0290, 0.0290, 0.0, 0.0018, 0.0114, 0.0150)
    _add_box_bounds(ob, "prop_concrete", -0.0290, 0.0290, 0.0, 0.0018, -0.0150, -0.0114)
    _add_box_bounds(ob, "prop_concrete", 0.0245, 0.0290, 0.0, 0.0018, -0.0114, 0.0114)
    _add_box_bounds(ob, "prop_signal_body", -0.0265, 0.0248, 0.0, 0.0005, -0.0114, 0.0114)
    for si in range(6):
        sx0 = -0.0242 + si * 0.0076
        sy_top = 0.0018 - si * 0.00022
        _add_box_bounds(ob, "prop_curb_dark", sx0, sx0 + 0.0068, 0.0005, max(0.0007, sy_top), -0.0108, 0.0108)
    # Sleek rear brushed-steel column wall & frameless tinted glass side windwalls
    _add_box_bounds(ob, "prop_steel_dark", 0.0220, 0.0278, 0.0018, 0.0320, -0.0142, 0.0142)
    _add_box_bounds(ob, "prop_white", 0.0216, 0.0282, 0.0018, 0.0310, -0.0128, 0.0128)
    _add_box_bounds(ob, "prop_glass_tint", -0.0235, 0.0220, 0.0030, 0.0312, 0.0130, 0.0138)
    _add_box_bounds(ob, "prop_glass_tint", -0.0235, 0.0220, 0.0030, 0.0312, -0.0138, -0.0130)
    for px in (-0.0235, 0.0):
        _add_box_bounds(ob, "prop_steel_bright", px - 0.0008, px + 0.0008, 0.0018, 0.0315, 0.0126, 0.0142)
        _add_box_bounds(ob, "prop_steel_bright", px - 0.0008, px + 0.0008, 0.0018, 0.0315, -0.0142, -0.0126)
    # Cantilevered crisp white/silver flat roof slab + illuminated header band + blue accent trim
    _add_box_bounds(ob, "prop_white", -0.0315, 0.0298, 0.0315, 0.0352, -0.0170, 0.0170)
    _add_box_bounds(ob, "prop_steel_dark", -0.0316, 0.0299, 0.0308, 0.0316, -0.0171, 0.0171)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0318, -0.0308, 0.0312, 0.0348, -0.0172, 0.0172)
    _add_box_bounds(ob, "prop_panel_glow", -0.0319, -0.0315, 0.0318, 0.0340, -0.0110, 0.0110)
    # Slender vertical Taipei Metro totem beside front corner (-X, -Z)
    _add_box_bounds(ob, "prop_steel_dark", -0.0365, -0.0325, 0.0, 0.0398, -0.0170, -0.0132)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0367, -0.0323, 0.0290, 0.0384, -0.0172, -0.0130)
    _add_box_bounds(ob, "prop_panel_glow", -0.0368, -0.0322, 0.0248, 0.0286, -0.0173, -0.0129)
    return ob.write(out_dir / "mrt_exit_box_canopy.obj", "Modern Taipei Metro cantilevered box pavilion exit (5.8x3.0x3.5m, -X)")


def _gen_mrt_exit_open_stair(out_dir: pathlib.Path) -> int:
    """Open-air granite-parapet sunken Taipei MRT stairwell (5.4 m X x 2.6 m Z x 1.15 m parapet + 3.8 m totem arch, -X)."""
    ob = _new_ob()
    # Low granite parapet curb walls flanking sunken stairs + rear safety wall
    _add_box_bounds(ob, "prop_concrete", -0.0270, 0.0270, 0.0, 0.0112, 0.0102, 0.0132)
    _add_box_bounds(ob, "prop_concrete", -0.0270, 0.0270, 0.0, 0.0112, -0.0132, -0.0102)
    _add_box_bounds(ob, "prop_concrete", 0.0240, 0.0272, 0.0, 0.0118, -0.0132, 0.0132)
    _add_box_bounds(ob, "prop_curb_dark", -0.0274, 0.0274, 0.0112, 0.0122, 0.0100, 0.0134)
    _add_box_bounds(ob, "prop_curb_dark", -0.0274, 0.0274, 0.0112, 0.0122, -0.0134, -0.0100)
    # Dark recessed stair throat + treads + dual stainless handrails
    _add_box_bounds(ob, "prop_signal_body", -0.0265, 0.0242, 0.0, 0.0005, -0.0102, 0.0102)
    for si in range(6):
        sx0 = -0.0245 + si * 0.0074
        sy_top = 0.0016 - si * 0.00018
        _add_box_bounds(ob, "prop_curb_dark", sx0, sx0 + 0.0066, 0.0005, max(0.0007, sy_top), -0.0098, 0.0098)
    for hz in (-0.0092, 0.0, 0.0092):
        _add_tube_segment(ob, "prop_steel_bright", (-0.0265, 0.0094, hz), (0.0215, 0.0094, hz), 0.00038, 0.00038, segs=5, cap_end=True)
    # Entry portal arch frame + illuminated Taipei Metro header sign at -X mouth
    for sz in (-0.0124, 0.0124):
        _add_box_bounds(ob, "prop_steel_dark", -0.0278, -0.0248, 0.0, 0.0378, sz - 0.0014, sz + 0.0014)
    _add_box_bounds(ob, "prop_steel_dark", -0.0282, -0.0244, 0.0315, 0.0382, -0.0142, 0.0142)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0284, -0.0242, 0.0322, 0.0374, -0.0136, 0.0136)
    _add_box_bounds(ob, "prop_panel_glow", -0.0286, -0.0282, 0.0332, 0.0362, -0.0095, 0.0095)
    return ob.write(out_dir / "mrt_exit_open_stair.obj", "Open-air granite-parapet sunken Taipei MRT stairwell + arch (-X)")


def _gen_mrt_exit_elevator(out_dir: pathlib.Path) -> int:
    """Taipei Metro accessible glass elevator kiosk (2.4 m x 2.4 m x 3.9 m, door faces -Z)."""
    ob = _new_ob()
    # Concrete pad & yellow tactile warning apron ahead of sliding door (-Z)
    _add_box_bounds(ob, "prop_concrete", -0.0125, 0.0125, 0.0, 0.0012, -0.0125, 0.0125)
    _add_box_bounds(ob, "prop_yellow_tactile", -0.0090, 0.0090, 0.0012, 0.0015, -0.0145, -0.0108)
    # 4 brushed-steel corner structural columns
    for sx in (-0.0110, 0.0110):
        for sz in (-0.0110, 0.0110):
            _add_box_bounds(ob, "prop_steel_bright", sx - 0.0012, sx + 0.0012, 0.0012, 0.0362, sz - 0.0012, sz + 0.0012)
    # Panoramic tinted-glass shaft walls (left, right, rear) + dark stainless elevator doors (-Z)
    _add_box_bounds(ob, "prop_glass_tint", -0.0112, -0.0104, 0.0020, 0.0345, -0.0102, 0.0102)
    _add_box_bounds(ob, "prop_glass_tint", 0.0104, 0.0112, 0.0020, 0.0345, -0.0102, 0.0102)
    _add_box_bounds(ob, "prop_glass_tint", -0.0102, 0.0102, 0.0020, 0.0345, 0.0104, 0.0112)
    _add_box_bounds(ob, "prop_signal_body", -0.0092, 0.0092, 0.0012, 0.0235, -0.0110, -0.0100)
    _add_box_bounds(ob, "prop_steel_bright", -0.0004, 0.0004, 0.0012, 0.0235, -0.0112, -0.0106)
    _add_box_bounds(ob, "prop_glass_tint", -0.0098, 0.0098, 0.0235, 0.0345, -0.0110, -0.0102)
    # Flat cantilevered rain visor, blue accessible header band & roof cap
    _add_box_bounds(ob, "prop_steel_dark", -0.0140, 0.0140, 0.0358, 0.0390, -0.0165, 0.0140)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0142, 0.0142, 0.0362, 0.0384, -0.0168, -0.0162)
    _add_box_bounds(ob, "prop_panel_glow", -0.0085, 0.0085, 0.0242, 0.0268, -0.0116, -0.0108)
    _add_box_bounds(ob, "prop_white", -0.0128, 0.0128, 0.0390, 0.0398, -0.0130, 0.0130)
    return ob.write(out_dir / "mrt_exit_elevator.obj", "Taipei Metro accessible glass elevator kiosk (2.4x2.4x3.9m, -Z)")


def _gen_overpass_stair_tower(out_dir: pathlib.Path) -> int:
    """Pedestrian overpass access staircase (2.2 m Z x 6.4 m X x 5.4 m Y; top landing at +X connects to layer=1 skybridge)."""
    ob = _new_ob()
    # Top connecting bridge landing at +X (y = 0.054, matching skybridge layer=1)
    _add_box_bounds(ob, "prop_concrete", 0.0160, 0.0320, 0.0490, 0.0545, -0.0110, 0.0110)
    # Twin galvanized support columns under top landing + mid-flight columns
    for sx in (0.0185, 0.0295):
        for sz in (-0.0095, 0.0095):
            _add_box_bounds(ob, "prop_galvanized", sx - 0.0012, sx + 0.0012, 0.0, 0.0495, sz - 0.0012, sz + 0.0012)
    for sz in (-0.0095, 0.0095):
        _add_box_bounds(ob, "prop_galvanized", -0.0080, -0.0058, 0.0, 0.0280, sz - 0.0011, sz + 0.0011)
    # 12 stepped concrete stair treads climbing from (-0.032, 0.0) up to (+0.016, 0.054)
    n_steps = 12
    for i in range(n_steps):
        t0 = i / n_steps
        t1 = (i + 1) / n_steps
        x0 = -0.0320 + t0 * 0.0480
        x1 = -0.0320 + t1 * 0.0480
        yt = (t1) * 0.0540
        yb = max(0.0, yt - 0.0068)
        _add_box_bounds(ob, "prop_concrete", x0, x1 + 0.0005, yb, yt, -0.0108, 0.0108)
    # Side steel stringer beams & safety handrails along both edges (+/-Z)
    for sz in (-0.0106, 0.0106):
        _add_tube_segment(ob, "prop_steel_dark", (-0.0320, 0.0015, sz), (0.0160, 0.0510, sz), 0.0010, 0.0010, segs=4)
        _add_tube_segment(ob, "prop_steel_bright", (-0.0320, 0.0110, sz), (0.0160, 0.0640, sz), 0.0005, 0.0005, segs=5, cap_end=True)
        _add_tube_segment(ob, "prop_steel_bright", (0.0160, 0.0640, sz), (0.0320, 0.0640, sz), 0.0005, 0.0005, segs=5, cap_end=True)
        for pi in range(5):
            tp = pi / 4.0
            px = -0.0320 + tp * 0.0480
            py_b = tp * 0.0540
            _add_box_bounds(ob, "prop_steel_dark", px - 0.0004, px + 0.0004, py_b, py_b + 0.0105, sz - 0.0004, sz + 0.0004)
        _add_box_bounds(ob, "prop_steel_dark", 0.0308, 0.0318, 0.0540, 0.0645, sz - 0.0004, sz + 0.0004)
    return ob.write(out_dir / "overpass_stair_tower.obj", "Pedestrian overpass access staircase (2.2x6.4x5.4m, top at +X)")


def _gen_ped_underpass_entry(out_dir: pathlib.Path) -> int:
    """Taipei pedestrian underpass portal (人行地下道出入口, 4.8 m X x 2.5 m Z x 2.9 m Y, open -X)."""
    ob = _new_ob()
    # Low granite parapet side walls + rear closing wall
    _add_box_bounds(ob, "prop_concrete", -0.0240, 0.0240, 0.0, 0.0098, 0.0098, 0.0125)
    _add_box_bounds(ob, "prop_concrete", -0.0240, 0.0240, 0.0, 0.0098, -0.0125, -0.0098)
    _add_box_bounds(ob, "prop_concrete", 0.0215, 0.0242, 0.0, 0.0104, -0.0125, 0.0125)
    # Dark recessed descending stairwell throat + center stainless handrail
    _add_box_bounds(ob, "prop_signal_body", -0.0235, 0.0216, 0.0, 0.0005, -0.0098, 0.0098)
    for si in range(5):
        sx0 = -0.0215 + si * 0.0078
        sy_top = 0.0015 - si * 0.00020
        _add_box_bounds(ob, "prop_curb_dark", sx0, sx0 + 0.0070, 0.0005, max(0.0007, sy_top), -0.0094, 0.0094)
    _add_tube_segment(ob, "prop_steel_bright", (-0.0235, 0.0088, 0.0), (0.0185, 0.0088, 0.0), 0.00038, 0.00038, segs=5, cap_end=True)
    # Galvanized steel frame columns + sloped translucent-green rain canopy
    for px in (-0.0225, -0.0010, 0.0210):
        _add_box_bounds(ob, "prop_steel_dark", px - 0.0008, px + 0.0008, 0.0095, 0.0278, 0.0105, 0.0120)
        _add_box_bounds(ob, "prop_steel_dark", px - 0.0008, px + 0.0008, 0.0095, 0.0278, -0.0120, -0.0105)
    _add_box_bounds(ob, "prop_steel_dark", -0.0255, 0.0245, 0.0268, 0.0285, -0.0140, 0.0140)
    _add_box_bounds(ob, "prop_glass_tint", -0.0245, 0.0235, 0.0285, 0.0296, -0.0125, 0.0125)
    # Blue pedestrian-underpass guide header plaque above entry (-X)
    _add_box_bounds(ob, "prop_mrt_blue", -0.0260, -0.0242, 0.0250, 0.0296, -0.0135, 0.0135)
    _add_box_bounds(ob, "prop_white", -0.0262, -0.0258, 0.0262, 0.0284, -0.0088, 0.0088)
    return ob.write(out_dir / "ped_underpass_entry.obj", "Taipei pedestrian underpass portal (人行地下道, 4.8x2.5x2.9m, -X)")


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
    _add_box_bounds(ob, "prop_leaf_dark", -0.0205, 0.0205, 0.0042, 0.0088, -0.0052, 0.0052)
    for hi, hx in enumerate((-0.014, -0.005, 0.005, 0.014)):
        _add_foliage_clump(ob, "prop_leaf_bright", hx, 0.0090, 0.0, 0.0074, 0.0046, 0.0064, seed=401 + hi * 19)
    return ob.write(out_dir / "planter_hedge_unit.obj", "Granite median/sidewalk planter with faceted shrub hedge (4.5 m)")


def _gen_drain_grate_unit(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    # Single 12-tri slotted cast-iron gutter storm-drain grate (textured top face)
    _add_textured_box_top(ob, "prop_iron_dark", -0.0060, 0.0060, 0.0, 0.00042, -0.0022, 0.0022,
                          "prop_atlas_matte", prop_tile_uv("drain_grate_top"))
    return ob.write(out_dir / "drain_grate_unit.obj", "Roadside slotted cast-iron storm-drain gutter grate (textured, 1.2 x 0.44 m)")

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


def _gen_tree_palm_taipei(out_dir: pathlib.Path) -> int:
    """Iconic Taipei Royal Palm (大王椰子, 7.8 m tall ringed trunk + emerald crownshaft + 10 arched fronds)."""
    ob = _new_ob()
    _add_box_bounds(ob, "prop_soil", -0.0068, 0.0068, 0.0, 0.0006, -0.0068, 0.0068)
    _add_box_bounds(ob, "prop_concrete", -0.0076, 0.0076, 0.0, 0.0012, 0.0066, 0.0076)
    _add_box_bounds(ob, "prop_concrete", -0.0076, 0.0076, 0.0, 0.0012, -0.0076, -0.0066)
    _add_box_bounds(ob, "prop_concrete", -0.0076, -0.0066, 0.0, 0.0012, -0.0066, 0.0066)
    _add_box_bounds(ob, "prop_concrete", 0.0066, 0.0076, 0.0, 0.0012, -0.0066, 0.0066)
    # Slightly swollen ringed columnar Royal Palm trunk (0.0006 .. 0.0580)
    rings_y = (
        (0.0006, 0.0120, 0.0029, 0.0033),
        (0.0120, 0.0280, 0.0033, 0.0028),
        (0.0280, 0.0440, 0.0028, 0.0024),
        (0.0440, 0.0580, 0.0024, 0.0020),
    )
    for y0, y1, r0, r1 in rings_y:
        _add_prism(ob, "prop_palm_trunk", 0.0, 0.0, y0, y1, r0, r1, segs=8, cap_top=False)
    # Smooth emerald crownshaft (5.8..7.0 m)
    _add_prism(ob, "prop_palm_crown", 0.0, 0.0, 0.0580, 0.0700, 0.0021, 0.0017, segs=8, cap_top=True)
    # 10 arched pinnate palm fronds radiating cleanly in two tiers
    for i in range(10):
        ang = (i / 10.0) * 2.0 * math.pi + (0.18 if (i & 1) else 0.0)
        ca, sa = math.cos(ang), math.sin(ang)
        px, pz = -sa, ca
        y_base = 0.0685 + (0.0025 if (i & 1) else 0.0)
        elev = 0.0080 if (i & 1) else 0.0032
        mat = "prop_leaf_sun" if (i & 1) else ("prop_leaf_bright" if i % 3 == 0 else "prop_leaf_dark")
        p0 = (0.0, y_base, 0.0)
        p1 = (ca * 0.0110, y_base + elev, sa * 0.0110)
        p2 = (ca * 0.0225, y_base + elev * 0.45 - 0.0030, sa * 0.0225)
        p3 = (ca * 0.0305, y_base - 0.0095 + elev * 0.15, sa * 0.0305)
        # Double-sided tapered frond blade ribbon
        for qa, qb, wa, wb in ((p0, p1, 0.0014, 0.0038), (p1, p2, 0.0038, 0.0032), (p2, p3, 0.0032, 0.0005)):
            a0 = (qa[0] - px * wa, qa[1], qa[2] - pz * wa)
            a1 = (qa[0] + px * wa, qa[1], qa[2] + pz * wa)
            b1 = (qb[0] + px * wb, qb[1], qb[2] + pz * wb)
            b0 = (qb[0] - px * wb, qb[1], qb[2] - pz * wb)
            ob.add_quad(mat, a0, a1, b1, b0)
            ob.add_quad(mat, b0, b1, a1, a0)
    return ob.write(out_dir / "tree_palm_taipei.obj", "Iconic Taipei Royal Palm boulevard tree (7.8 m, 10 arched fronds)")


def _gen_tree_camphor_tall(out_dir: pathlib.Path) -> int:
    """Tall upright Taiwanese boulevard Camphor tree (樟樹, 8.2 m, 3.0 m clear trunk + asymmetric faceted crown)."""
    ob = _new_ob()
    _add_box_bounds(ob, "prop_soil", -0.0080, 0.0080, 0.0, 0.0006, -0.0080, 0.0080)
    _add_box_bounds(ob, "prop_concrete", -0.0090, 0.0090, 0.0, 0.0012, 0.0078, 0.0090)
    _add_box_bounds(ob, "prop_concrete", -0.0090, 0.0090, 0.0, 0.0012, -0.0090, -0.0078)
    _add_box_bounds(ob, "prop_concrete", -0.0090, -0.0078, 0.0, 0.0012, -0.0078, 0.0078)
    _add_box_bounds(ob, "prop_concrete", 0.0078, 0.0090, 0.0, 0.0012, -0.0078, 0.0078)
    _add_prism(ob, "prop_bark", 0, 0, 0.0005, 0.0085, 0.0031, 0.0021, segs=8)
    _add_tube_segment(ob, "prop_bark", (0.0, 0.0080, 0.0), (-0.0008, 0.0305, 0.0005), 0.0021, 0.0016, segs=7)
    _add_tube_segment(ob, "prop_bark", (-0.0008, 0.0298, 0.0005), (0.0004, 0.0470, -0.0004), 0.0016, 0.0009, segs=6)
    for p0, p1 in (
        ((-0.0005, 0.0320, 0.0), (0.0135, 0.0475, 0.0072)),
        ((-0.0006, 0.0340, 0.0), (-0.0130, 0.0485, -0.0068)),
        ((0.0, 0.0365, 0.0), (0.0018, 0.0505, 0.0125)),
    ):
        _add_tube_segment(ob, "prop_bark", p0, p1, 0.0010, 0.0004, segs=5, cap_end=True)
    # Asymmetric broad faceted crown (9 clumps, ~180 tris total)
    tufts = (
        ("prop_leaf_deep",    0.0000, 0.0470,  0.0000, 0.0175, 0.0092, 0.0165),
        ("prop_leaf_dark",   -0.0162, 0.0498,  0.0082, 0.0136, 0.0080, 0.0122),
        ("prop_leaf_dark",    0.0168, 0.0510, -0.0078, 0.0132, 0.0078, 0.0118),
        ("prop_leaf_dark",    0.0032, 0.0492, -0.0148, 0.0128, 0.0076, 0.0114),
        ("prop_leaf_bright", -0.0098, 0.0598, -0.0072, 0.0134, 0.0084, 0.0122),
        ("prop_leaf_bright",  0.0112, 0.0612,  0.0078, 0.0126, 0.0080, 0.0116),
        ("prop_leaf_bright", -0.0022, 0.0628,  0.0115, 0.0122, 0.0078, 0.0112),
        ("prop_leaf_sun",     0.0058, 0.0702, -0.0030, 0.0112, 0.0070, 0.0102),
        ("prop_leaf_sun",    -0.0056, 0.0728,  0.0028, 0.0104, 0.0066, 0.0096),
    )
    for ti, (mat, cx, cy, cz, rx, ry, rz) in enumerate(tufts):
        _add_foliage_clump(ob, mat, cx, cy, cz, rx, ry, rz, seed=709 + ti * 53)
    return ob.write(out_dir / "tree_camphor_tall.obj", "Tall upright Taiwanese boulevard Camphor tree (8.2 m, faceted crown)")


def _gen_shop_awning_unit(out_dir: pathlib.Path) -> int:
    """4.8 m wide striped retractable Taiwanese 1F storefront awning (faces local -Z)."""
    ob = _new_ob()
    # 6 alternating canvas stripes sloped from y=3.0m wall (z=0) down to y=2.35m tip (z=-0.0155)
    stripe_w = 0.0080
    for i in range(6):
        x0 = -0.0240 + i * stripe_w
        x1 = x0 + stripe_w
        mat = "prop_awning_red" if (i & 1) == 0 else "prop_white"
        ob.add_quad(mat, (x0, 0.0235, -0.0155), (x1, 0.0235, -0.0155), (x1, 0.0300, 0.0), (x0, 0.0300, 0.0))
        ob.add_quad(mat, (x0, 0.0300, 0.0), (x1, 0.0300, 0.0), (x1, 0.0235, -0.0155), (x0, 0.0235, -0.0155))
        # Front vertical valance skirt (22 cm drop)
        ob.add_quad(mat, (x0, 0.0213, -0.0155), (x1, 0.0213, -0.0155), (x1, 0.0235, -0.0155), (x0, 0.0235, -0.0155), normal=(0, 0, -1))
        ob.add_quad(mat, (x1, 0.0213, -0.0154), (x0, 0.0213, -0.0154), (x0, 0.0235, -0.0154), (x1, 0.0235, -0.0154), normal=(0, 0, 1))
    # Side triangular canvas flaps
    for sx, nx in ((-0.0240, -1.0), (0.0240, 1.0)):
        if nx < 0:
            ob.add_tri("prop_awning_red", (sx, 0.0235, -0.0155), (sx, 0.0300, 0.0), (sx, 0.0235, 0.0), normal=(-1, 0, 0))
        else:
            ob.add_tri("prop_awning_red", (sx, 0.0235, 0.0), (sx, 0.0300, 0.0), (sx, 0.0235, -0.0155), normal=(1, 0, 0))
    # Wall mounting bar & diagonal steel support arms
    _add_box_bounds(ob, "prop_steel_dark", -0.0245, 0.0245, 0.0295, 0.0308, -0.0008, 0.0005)
    for bx in (-0.022, 0.0, 0.022):
        _add_tube_segment(ob, "prop_steel_dark", (bx, 0.0215, 0.0), (bx, 0.0235, -0.0148), 0.00035, 0.00035, segs=5)
    return ob.write(out_dir / "shop_awning_unit.obj", "Striped retractable Taiwanese 1F storefront awning (4.8 m, -Z)")


def _gen_storefront_sign_horiz(out_dir: pathlib.Path) -> int:
    """4.2 m x 0.85 m framed horizontal 1F commercial fascia signboard (textured, faces local -Z)."""
    ob = _new_ob()
    _add_textured_box_z(ob, "prop_steel_dark", -0.0210, 0.0210, 0.0355, 0.0440, -0.0028, 0.0,
                        "prop_atlas_lit", prop_tile_uv("storefront_horiz_fascia"))
    return ob.write(out_dir / "storefront_sign_horiz.obj", "Framed horizontal 1F commercial fascia signboard (textured, 4.2x0.85 m, -Z)")

def _gen_postbox_taipei(out_dir: pathlib.Path) -> int:
    """Iconic Red & Green Twin Chunghwa Post Mailbox (紅綠雙色郵筒, 1.45 m tall, faces -Z)."""
    ob = _new_ob()
    _add_box_bounds(ob, "prop_concrete", -0.0062, 0.0062, 0.0, 0.0008, -0.0036, 0.0036)
    for sx, mat, tile in ((-0.0028, "prop_post_red", "postbox_red"), (0.0028, "prop_post_green", "postbox_green")):
        _add_prism(ob, "prop_steel_dark", sx, 0.0, 0.0008, 0.0062, 0.0007, 0.0007, segs=6, cap_top=True)
        _add_textured_box_z(ob, mat, sx - 0.0022, sx + 0.0022, 0.0062, 0.0138, -0.0022, 0.0022,
                            "prop_atlas_matte", prop_tile_uv(tile))
        _add_box_bounds(ob, mat, sx - 0.0024, sx + 0.0024, 0.0138, 0.0146, -0.0024, 0.0024)
    return ob.write(out_dir / "postbox_taipei.obj", "Iconic Red & Green Twin Taipei Post Mailbox (textured fronts, -Z)")

def _gen_park_bench_taipei(out_dir: pathlib.Path) -> int:
    """1.8 m wood-slat & cast-iron Taipei park bench (faces local -Z)."""
    ob = _new_ob()
    # Cast-iron side & center legs + curved armrests
    for lx in (-0.0080, 0.0, 0.0080):
        _add_box_bounds(ob, "prop_iron_dark", lx - 0.0004, lx + 0.0004, 0.0, 0.0044, -0.0024, 0.0024)
        _add_box_bounds(ob, "prop_iron_dark", lx - 0.0004, lx + 0.0004, 0.0044, 0.0086, 0.0016, 0.0024)
    for lx in (-0.0080, 0.0080):
        _add_box_bounds(ob, "prop_iron_dark", lx - 0.0004, lx + 0.0004, 0.0062, 0.0068, -0.0022, 0.0020)
        _add_box_bounds(ob, "prop_iron_dark", lx - 0.0004, lx + 0.0004, 0.0044, 0.0064, -0.0022, -0.0016)
    # Wood seat slats
    for sz in (-0.0020, -0.0006, 0.0008):
        _add_box_bounds(ob, "prop_wood_slat", -0.0090, 0.0090, 0.0044, 0.0049, sz, sz + 0.0011)
    # Wood backrest slats
    for sy in (0.0058, 0.0074):
        _add_box_bounds(ob, "prop_wood_slat", -0.0090, 0.0090, sy, sy + 0.0012, 0.0012, 0.0018)
    return ob.write(out_dir / "park_bench_taipei.obj", "Taipei wood-slat & cast-iron park bench (1.8 m, faces -Z)")


def _gen_park_pavilion_unit(out_dir: pathlib.Path) -> int:
    """5.2 m octagonal Taiwanese park gazebo (涼亭) with crimson columns & terracotta upturned eaves."""
    ob = _new_ob()
    r_base = 0.0260
    r_col = 0.0215
    # Raised octagonal granite platform (28 cm)
    _add_prism(ob, "prop_concrete", 0.0, 0.0, 0.0, 0.0028, r_base, r_base, segs=8, cap_top=True)
    _add_prism(ob, "prop_curb_dark", 0.0, 0.0, 0.0, 0.0029, r_base + 0.0008, r_base + 0.0008, segs=8, cap_top=False)
    # 8 crimson lacquer columns + wooden perimeter seat ring (leaving 2 opposite entry openings)
    for i in range(8):
        a = (i / 8.0) * 2.0 * math.pi
        cx, cz = r_col * math.cos(a), r_col * math.sin(a)
        _add_prism(ob, "prop_concrete", cx, cz, 0.0028, 0.0052, 0.0020, 0.0016, segs=6, cap_top=True)
        _add_prism(ob, "prop_post_red", cx, cz, 0.0052, 0.0295, 0.0014, 0.0013, segs=8, cap_top=True)
        if i % 4 != 0:
            a1 = ((i + 1) / 8.0) * 2.0 * math.pi
            p0 = (r_col * math.cos(a), 0.0074, r_col * math.sin(a))
            p1 = (r_col * math.cos(a1), 0.0074, r_col * math.sin(a1))
            _add_tube_segment(ob, "prop_wood_slat", p0, p1, 0.0014, 0.0014, segs=5, cap_end=True)
    # Crimson upper ring beam
    _add_prism(ob, "prop_post_red", 0.0, 0.0, 0.0278, 0.0308, r_col + 0.0016, r_col + 0.0016, segs=8, cap_top=True)
    # Two-tier upturned octagonal terracotta tiled roof + brass finial
    _add_prism(ob, "prop_terracotta_roof", 0.0, 0.0, 0.0298, 0.0410, 0.0335, 0.0155, segs=8, cap_top=True, cap_bot=True)
    _add_prism(ob, "prop_terracotta_roof", 0.0, 0.0, 0.0410, 0.0505, 0.0175, 0.0020, segs=8, cap_top=True, cap_bot=True)
    _add_prism(ob, "prop_youbike_yellow", 0.0, 0.0, 0.0505, 0.0545, 0.0020, 0.0005, segs=6, cap_top=True)
    return ob.write(out_dir / "park_pavilion_unit.obj", "Octagonal Taiwanese park gazebo (涼亭, 5.2 m dia)")


def _gen_street_barrier_rail(out_dir: pathlib.Path) -> int:
    """3.0 m galvanized tubular Taipei pedestrian sidewalk guardrail (人行道護欄)."""
    ob = _new_ob()
    for px in (-0.0145, 0.0, 0.0145):
        _add_prism(ob, "prop_galvanized", px, 0.0, 0.0, 0.0095, 0.0006, 0.0006, segs=6, cap_top=True)
    _add_tube_segment(ob, "prop_steel_bright", (-0.0150, 0.0090, 0.0), (0.0150, 0.0090, 0.0), 0.00055, 0.00055, segs=6, cap_end=True)
    _add_tube_segment(ob, "prop_steel_bright", (-0.0145, 0.0046, 0.0), (0.0145, 0.0046, 0.0), 0.00042, 0.00042, segs=6, cap_end=True)
    return ob.write(out_dir / "street_barrier_rail.obj", "Galvanized tubular Taipei sidewalk pedestrian guardrail (3.0 m)")


def _gen_suv_van_taipei(out_dir: pathlib.Path) -> int:
    """4.6 m modern compact SUV / delivery van facing +X (sloped hood & raked cabin, taillights -X)."""
    ob = _new_ob()
    for wx in (-0.0142, 0.0142):
        for wz in (-0.0084, 0.0084):
            _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", wx, 0.0036, wz, 0.0036, 0.0020, 0.0011, segs=10)
    _add_box_bounds(ob, "prop_signal_body", -0.0230, 0.0230, 0.0032, 0.0052, -0.0094, 0.0094)
    _add_box_bounds(ob, "prop_suv_navy", -0.0226, 0.0226, 0.0050, 0.0106, -0.0092, 0.0092)
    # Sloped hood nose & dark front grille
    _add_trapezoid_x(ob, "prop_suv_navy", 0.0110, 0.0226, 0.0110, 0.0212, 0.0102, 0.0114, 0.0090, 0.0084)
    _add_box_bounds(ob, "prop_signal_body", 0.0224, 0.0230, 0.0056, 0.0088, -0.0048, 0.0048)
    # Raked SUV/wagon greenhouse cabin (tapered inward toward roof, ~34 deg windshield rake)
    _add_trapezoid_x(ob, "prop_glass_tint", -0.0218, 0.0115, -0.0192, 0.0052, 0.0106, 0.0172, 0.0086, 0.0074)
    # Body-colored tapered roof panel & rear spoiler lip
    _add_trapezoid_x(ob, "prop_suv_navy", -0.0194, 0.0054, -0.0190, 0.0050, 0.0170, 0.0180, 0.0075, 0.0072)
    for px in (-0.0090, -0.0005):
        _add_box_bounds(ob, "prop_suv_navy", px - 0.0006, px + 0.0006, 0.0108, 0.0170, -0.0080, -0.0074)
        _add_box_bounds(ob, "prop_suv_navy", px - 0.0006, px + 0.0006, 0.0108, 0.0170, 0.0074, 0.0080)
    # Side mirrors
    _add_box_bounds(ob, "prop_suv_navy", 0.0074, 0.0090, 0.0110, 0.0124, -0.0104, -0.0084)
    _add_box_bounds(ob, "prop_suv_navy", 0.0074, 0.0090, 0.0110, 0.0124, 0.0084, 0.0104)
    # Roof rails
    for rz in (-0.0058, 0.0058):
        _add_box_bounds(ob, "prop_steel_bright", -0.0172, 0.0038, 0.0180, 0.0186, rz - 0.0004, rz + 0.0004)
    # Headlights (+X) & glowing red taillights (-X)
    for lz in (-0.0070, 0.0070):
        ob.add_quad("prop_lamp_glow", (0.0228, 0.0076, lz + 0.0018), (0.0228, 0.0076, lz - 0.0018), (0.0228, 0.0094, lz - 0.0018), (0.0228, 0.0094, lz + 0.0018), normal=(1, 0, 0))
        ob.add_quad("prop_signal_red", (-0.0228, 0.0080, lz - 0.0019), (-0.0228, 0.0080, lz + 0.0019), (-0.0228, 0.0102, lz + 0.0019), (-0.0228, 0.0102, lz - 0.0019), normal=(-1, 0, 0))
    return ob.write(out_dir / "suv_van_taipei.obj", "Modern compact SUV / utility van (4.6 m, raked cabin, faces +X)")


def _gen_scooter_row_taipei(out_dir: pathlib.Path) -> int:
    """Lean cluster of 4 staggered parked scooters (3.2 m X x 1.5 m Z; front +Z onto sidewalk, red taillights -Z toward street)."""
    ob = _new_ob()
    # Each parked scooter uses 6-segment wheels & crisp body parts (~80 tris each -> ~320 faces total vs 1,116 old).
    slots = (
        (-0.0126, -0.0004, "prop_scooter_body",   "prop_scooter_accent"),
        (-0.0042,  0.0006, "prop_car_silver",     "prop_signal_body"),
        ( 0.0042, -0.0005, "prop_scooter_accent", "prop_scooter_body"),
        ( 0.0126,  0.0004, "prop_scooter_body",   "prop_hydrant_red"),
    )
    for sx, sz, bmat, amat in slots:
        # Front (+Z) and rear (-Z) tires (axle along X)
        for wz in (-0.0052, 0.0050):
            cx, cy, cz = sx, 0.0022, sz + wz
            r, hw = 0.0022, 0.00065
            segs = 6
            for i in range(segs):
                a0 = (i / segs) * 2.0 * math.pi
                a1 = ((i + 1) / segs) * 2.0 * math.pi
                y0, z0 = cy + r * math.sin(a0), cz + r * math.cos(a0)
                y1, z1 = cy + r * math.sin(a1), cz + r * math.cos(a1)
                ob.add_quad("prop_rubber", (cx - hw, y0, z0), (cx + hw, y0, z0), (cx + hw, y1, z1), (cx - hw, y1, z1))
                ob.add_tri("prop_steel_bright", (cx + hw, cy, cz), (cx + hw, y0, z0), (cx + hw, y1, z1), normal=(1, 0, 0))
                ob.add_tri("prop_steel_bright", (cx - hw, cy, cz), (cx - hw, y1, z1), (cx - hw, y0, z0), normal=(-1, 0, 0))
        # Footrest floorboard
        _add_box_bounds(ob, "prop_signal_body", sx - 0.0019, sx + 0.0019, 0.0022, 0.0033, sz - 0.0038, sz + 0.0038)
        # Rear body panel (-Z side) + front leg-shield fairing (+Z side)
        _add_box_bounds(ob, bmat, sx - 0.0022, sx + 0.0022, 0.0032, 0.0068, sz - 0.0072, sz - 0.0006)
        _add_box_bounds(ob, amat, sx - 0.0020, sx + 0.0020, 0.0034, 0.0092, sz + 0.0030, sz + 0.0058)
        # Saddle seat (-Z) + handlebar bar (+Z)
        _add_box_bounds(ob, "prop_rubber", sx - 0.0018, sx + 0.0018, 0.0068, 0.0080, sz - 0.0064, sz + 0.0002)
        _add_box_bounds(ob, "prop_steel_dark", sx - 0.0032, sx + 0.0032, 0.0096, 0.0103, sz + 0.0035, sz + 0.0043)
        _add_box_bounds(ob, bmat, sx - 0.0016, sx + 0.0016, 0.0092, 0.0106, sz + 0.0033, sz + 0.0049)
        # Glowing red taillight bar (-Z facing street) + rear white license plate
        ob.add_quad("prop_signal_red", (sx + 0.0014, 0.0052, sz - 0.0073), (sx - 0.0014, 0.0052, sz - 0.0073),
                    (sx - 0.0014, 0.0064, sz - 0.0073), (sx + 0.0014, 0.0064, sz - 0.0073), normal=(0, 0, -1))
        _add_box_bounds(ob, "prop_white", sx - 0.0010, sx + 0.0010, 0.0032, 0.0044, sz - 0.0075, sz - 0.0072)
    return ob.write(out_dir / "scooter_row_taipei.obj", "Lean cluster of 4 staggered parked scooters (3.2x1.5m, nose +Z, taillights -Z)")


def _gen_rooftop_hvac_unit(out_dir: pathlib.Path) -> int:
    """Commercial rooftop chiller, twin cooling fans & ductwork assembly (3.6 x 2.4 m)."""
    ob = _new_ob()
    _add_box_bounds(ob, "prop_concrete", -0.0185, 0.0185, 0.0, 0.0018, -0.0125, 0.0125)
    _add_box_bounds(ob, "prop_galvanized", -0.0165, 0.0165, 0.0018, 0.0138, -0.0102, 0.0102)
    # Louver grilles on long sides
    for sz in (-0.0104, 0.0104):
        for lx in (-0.010, 0.0, 0.010):
            _add_box_bounds(ob, "prop_curb_dark", lx - 0.0038, lx + 0.0038, 0.0040, 0.0110, min(sz, sz * 0.98), max(sz, sz * 0.98))
    # Twin top cooling fan shrouds
    for fx in (-0.0078, 0.0078):
        _add_prism(ob, "prop_steel_dark", fx, 0.0, 0.0138, 0.0162, 0.0056, 0.0056, segs=10, cap_top=True)
        _add_prism(ob, "prop_signal_body", fx, 0.0, 0.0162, 0.0165, 0.0046, 0.0046, segs=10, cap_top=True)
    # Side galvanized duct elbow
    _add_box_bounds(ob, "prop_steel_bright", 0.0165, 0.0235, 0.0050, 0.0105, -0.0038, 0.0038)
    return ob.write(out_dir / "rooftop_hvac_unit.obj", "Commercial rooftop chiller & twin cooling fan unit (3.6 x 2.4 m)")


def _gen_park_lamp_globe(out_dir: pathlib.Path) -> int:
    """3.8 m Taipei park & riverside promenade dual-globe LED path lamp."""
    ob = _new_ob()
    _add_prism(ob, "prop_iron_dark", 0.0, 0.0, 0.0, 0.0028, 0.0018, 0.0013, segs=8, cap_top=True)
    _add_prism(ob, "prop_iron_dark", 0.0, 0.0, 0.0028, 0.0320, 0.00085, 0.00065, segs=8, cap_top=True)
    _add_tube_segment(ob, "prop_iron_dark", (-0.0056, 0.0310, 0.0), (0.0056, 0.0310, 0.0), 0.00045, 0.00045, segs=6, cap_end=True)
    for gx in (-0.0056, 0.0056):
        _add_ellipsoid(ob, "prop_lamp_glow", gx, 0.0338, 0.0, 0.0023, 0.0023, 0.0023, segs=8, rings=4)
        _add_prism(ob, "prop_iron_dark", gx, 0.0, 0.0358, 0.0366, 0.0024, 0.0008, segs=8, cap_top=True)
    return ob.write(out_dir / "park_lamp_globe.obj", "Taipei park & riverside dual-globe LED path lamp (3.8 m)")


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
    panel_uv = prop_tile_uv("bus_stop_panel")
    _add_prism(ob, "prop_curb_dark", 0.0, 0.0, 0.0, 0.0014, 0.0016, 0.0013, segs=8, cap_top=True)
    _add_prism(ob, "prop_steel_dark", 0.0, 0.0, 0.0014, 0.0285, 0.00055, 0.00055, segs=8, cap_top=False)
    # Double-sided backlit E-paper timetable display panel (1.08..2.18 m)
    _add_textured_box_z(ob, "prop_steel_dark", -0.0020, 0.0020, 0.0108, 0.0218, -0.0010, 0.0010,
                        "prop_atlas_lit", panel_uv, "prop_atlas_lit", panel_uv)
    # Top blue circular bus icon disc
    _add_box_bounds(ob, "prop_mrt_blue", -0.0026, 0.0026, 0.0230, 0.0276, -0.0006, 0.0006)
    _add_box_bounds(ob, "prop_white", -0.0018, 0.0018, 0.0242, 0.0266, -0.0008, 0.0008)
    _add_box_bounds(ob, "prop_steel_dark", -0.0024, 0.0024, 0.0285, 0.0294, -0.0018, 0.0018)
    return ob.write(out_dir / "bus_stop_pole.obj", "Taipei smart E-paper solar bus stop sign pole (textured display, 2.9 m)")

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


def _gen_civic_police_totem(out_dir: pathlib.Path) -> int:
    """3.8 m Taipei police station beacon pillar & projecting illuminated canopy header (faces -Z)."""
    ob = _new_ob()
    _add_box_bounds(ob, "prop_concrete", -0.0046, 0.0046, 0.0, 0.0020, -0.0046, 0.0046)
    _add_box_bounds(ob, "prop_police_blue", -0.0028, 0.0028, 0.0020, 0.0340, -0.0028, 0.0028)
    # Glowing red/blue patrol beacon lantern atop pillar (3.4..3.8 m)
    _add_box_bounds(ob, "prop_signal_red", -0.0024, 0.0, 0.0340, 0.0378, -0.0022, 0.0022)
    _add_box_bounds(ob, "prop_beacon_blue", 0.0, 0.0024, 0.0340, 0.0378, -0.0022, 0.0022)
    _add_box_bounds(ob, "prop_steel_dark", -0.0028, 0.0028, 0.0378, 0.0384, -0.0026, 0.0026)
    # Projecting cobalt-blue police station sign canopy header (3.6 m wide, y=2.8..3.4 m)
    _add_box_bounds(ob, "prop_police_blue", -0.0180, 0.0180, 0.0280, 0.0340, -0.0055, -0.0005)
    _add_box_bounds(ob, "prop_white", -0.0145, 0.0145, 0.0302, 0.0320, -0.0058, -0.0054)
    _add_box_bounds(ob, "prop_panel_glow", -0.0140, 0.0140, 0.0284, 0.0294, -0.0057, -0.0053)
    return ob.write(out_dir / "civic_police_totem.obj", "Taipei police station beacon totem & header (3.8 m, -Z)")


def _gen_civic_fire_bay(out_dir: pathlib.Path) -> int:
    """6.0 m wide x 4.2 m tall crimson fire station apparatus bay portal & warning strobes (faces -Z)."""
    ob = _new_ob()
    for sx in (-0.0275, 0.0275):
        _add_box_bounds(ob, "prop_concrete", sx - 0.0030, sx + 0.0030, 0.0, 0.0032, -0.0050, 0.0020)
        _add_box_bounds(ob, "prop_hydrant_red", sx - 0.0026, sx + 0.0026, 0.0032, 0.0420, -0.0046, 0.0018)
    # Single textured corrugated roll-up shutter door (zero stacked rib boxes)
    _add_textured_box_z(ob, "prop_galvanized", -0.0248, 0.0248, 0.0, 0.0342, 0.0000, 0.0016,
                        "prop_atlas_matte", prop_tile_uv("civic_fire_shutter"))
    _add_box_bounds(ob, "prop_hydrant_red", -0.0302, 0.0302, 0.0342, 0.0422, -0.0054, 0.0020)
    _add_box_bounds(ob, "prop_white", -0.0235, 0.0235, 0.0354, 0.0408, -0.0058, -0.0053)
    _add_box_bounds(ob, "prop_signal_red", -0.0290, -0.0256, 0.0365, 0.0398, -0.0064, -0.0052)
    _add_box_bounds(ob, "prop_amber_emissive", 0.0256, 0.0290, 0.0365, 0.0398, -0.0064, -0.0052)
    return ob.write(out_dir / "civic_fire_bay.obj", "Taipei crimson fire station bay portal (textured shutter, 6.0x4.2m, -Z)")

def _gen_civic_hospital_sign(out_dir: pathlib.Path) -> int:
    """4.4 m illuminated hospital/clinic totem with medical cross & 4.2 m drop-off canopy (faces -Z)."""
    ob = _new_ob()
    cross_uv = prop_tile_uv("civic_hospital_cross")
    _add_box_bounds(ob, "prop_concrete", -0.0052, 0.0052, 0.0, 0.0020, -0.0046, 0.0046)
    _add_box_bounds(ob, "prop_white", -0.0040, 0.0040, 0.0020, 0.0345, -0.0030, 0.0030)
    _add_box_bounds(ob, "prop_bus_emerald", -0.0042, 0.0042, 0.0110, 0.0245, -0.0032, 0.0032)
    # Single double-sided textured medical cross emblem box atop pillar
    _add_textured_box_z(ob, "prop_white", -0.0056, 0.0056, 0.0345, 0.0442, -0.0024, 0.0024,
                        "prop_atlas_matte", cross_uv, "prop_atlas_matte", cross_uv)
    # Cantilevered 4.2 m white/glass patient drop-off canopy (y=3.0..3.3 m)
    _add_box_bounds(ob, "prop_white", -0.0210, 0.0210, 0.0300, 0.0328, -0.0145, 0.0020)
    _add_box_bounds(ob, "prop_glass_tint", -0.0195, 0.0195, 0.0296, 0.0301, -0.0132, 0.0008)
    _add_box_bounds(ob, "prop_bus_emerald", -0.0212, 0.0212, 0.0302, 0.0318, -0.0148, -0.0143)
    return ob.write(out_dir / "civic_hospital_sign.obj", "Taipei hospital/clinic cross totem & drop-off canopy (textured cross, -Z)")

def _gen_civic_school_gate(out_dir: pathlib.Path) -> int:
    """5.6 m wide x 3.6 m tall brick & granite Taiwanese school gate with zone beacon (faces -Z)."""
    ob = _new_ob()
    # Twin terracotta-brick pillars with granite stone caps
    for sx in (-0.0240, 0.0240):
        _add_box_bounds(ob, "prop_concrete", sx - 0.0040, sx + 0.0040, 0.0, 0.0035, -0.0040, 0.0040)
        _add_box_bounds(ob, "prop_brick_school", sx - 0.0034, sx + 0.0034, 0.0035, 0.0305, -0.0034, 0.0034)
        _add_box_bounds(ob, "prop_concrete", sx - 0.0042, sx + 0.0042, 0.0305, 0.0330, -0.0042, 0.0042)
    # Overhead cream/white school nameplate fascia beam
    _add_box_bounds(ob, "prop_concrete", -0.0282, 0.0282, 0.0292, 0.0352, -0.0028, 0.0028)
    _add_box_bounds(ob, "prop_white", -0.0220, 0.0220, 0.0302, 0.0342, -0.0032, -0.0027)
    # Low flanking brick wing walls with dark iron security pickets
    for side in (-1.0, 1.0):
        wx0 = side * 0.0274 if side > 0 else -0.0360
        wx1 = 0.0360 if side > 0 else side * 0.0274
        _add_box_bounds(ob, "prop_brick_school", wx0, wx1, 0.0, 0.0095, -0.0018, 0.0018)
        _add_box_bounds(ob, "prop_concrete", wx0, wx1, 0.0095, 0.0108, -0.0022, 0.0022)
        _add_box_bounds(ob, "prop_iron_dark", wx0, wx1, 0.0178, 0.0186, -0.0006, 0.0006)
        for k in range(4):
            px = wx0 + (k + 0.5) * ((wx1 - wx0) / 4.0)
            _add_box_bounds(ob, "prop_iron_dark", px - 0.0003, px + 0.0003, 0.0108, 0.0182, -0.0004, 0.0004)
    # Yellow school-zone flashing beacon pole atop left pillar
    _add_prism(ob, "prop_galvanized", -0.0240, 0.0, 0.0330, 0.0410, 0.0006, 0.0006, segs=6, cap_top=True)
    _add_box_bounds(ob, "prop_amber_emissive", -0.0258, -0.0222, 0.0398, 0.0432, -0.0018, 0.0018)
    return ob.write(out_dir / "civic_school_gate.obj", "Taiwanese brick & granite school gate with zone beacon (5.6x3.6m, -Z)")


def _gen_civic_elder_care_canopy(out_dir: pathlib.Path) -> int:
    """4.6 m wide x 3.4 m tall accessible elder-care day-center canopy with dual handrails (faces -Z)."""
    ob = _new_ob()
    # Gentle barrier-free entry platform (20 cm rise)
    _add_box_bounds(ob, "prop_concrete", -0.0230, 0.0230, 0.0, 0.0020, -0.0110, 0.0030)
    _add_box_bounds(ob, "prop_yellow_tactile", -0.0210, 0.0210, 0.0020, 0.0023, -0.0104, -0.0080)
    # Dual-height accessible stainless handrails (0.65 m & 0.85 m per Taiwan Accessible Code)
    for sx in (-0.0215, 0.0215):
        _add_prism(ob, "prop_steel_bright", sx, -0.0095, 0.0020, 0.0088, 0.0004, 0.0004, segs=6, cap_top=True)
        _add_prism(ob, "prop_steel_bright", sx, 0.0015, 0.0020, 0.0088, 0.0004, 0.0004, segs=6, cap_top=True)
        _add_tube_segment(ob, "prop_steel_bright", (sx, 0.0065, -0.0095), (sx, 0.0065, 0.0015), 0.00032, 0.00032, segs=5)
        _add_tube_segment(ob, "prop_steel_bright", (sx, 0.0085, -0.0095), (sx, 0.0085, 0.0015), 0.00032, 0.00032, segs=5)
        # Canopy timber-clad support posts
        _add_box_bounds(ob, "prop_wood_slat", sx - 0.0010, sx + 0.0010, 0.0020, 0.0285, -0.0092, -0.0072)
    # Sage-green & warm wood-slat entrance canopy (y=2.8..3.35 m) + warm glowing cream signboard
    _add_box_bounds(ob, "prop_elder_sage", -0.0235, 0.0235, 0.0282, 0.0322, -0.0115, 0.0030)
    _add_box_bounds(ob, "prop_wood_slat", -0.0230, 0.0230, 0.0276, 0.0282, -0.0108, 0.0025)
    _add_box_bounds(ob, "prop_arcade_warm", -0.0165, 0.0165, 0.0288, 0.0316, -0.0120, -0.0114)
    _add_box_bounds(ob, "prop_elder_sage", -0.0180, 0.0180, 0.0322, 0.0340, -0.0115, -0.0095)
    return ob.write(out_dir / "civic_elder_care_canopy.obj", "Accessible elder-care day-center canopy with dual handrails (4.6x3.4m, -Z)")


def _gen_civic_ambulance_taipei(out_dir: pathlib.Path) -> int:
    """5.2 m Taiwanese white-and-crimson emergency ambulance (救護車, faces +X, taillights -X)."""
    ob = _new_ob()
    for wx in (-0.0155, 0.0155):
        for wz in (-0.0088, 0.0088):
            _add_wheel_x(ob, "prop_rubber", "prop_steel_bright", wx, 0.0036, wz, 0.0036, 0.0020, 0.0011, segs=10)
    _add_box_bounds(ob, "prop_signal_body", -0.0260, 0.0260, 0.0032, 0.0052, -0.0096, 0.0096)
    # Forward cab lower body + sloped hood + raked windshield
    _add_box_bounds(ob, "prop_suv_white", 0.0040, 0.0258, 0.0050, 0.0110, -0.0094, 0.0094)
    _add_trapezoid_x(ob, "prop_suv_white", 0.0155, 0.0258, 0.0155, 0.0242, 0.0108, 0.0122, 0.0092, 0.0086)
    _add_trapezoid_x(ob, "prop_glass_tint", 0.0040, 0.0162, 0.0040, 0.0112, 0.0110, 0.0182, 0.0088, 0.0078)
    _add_trapezoid_x(ob, "prop_suv_white", 0.0038, 0.0114, 0.0038, 0.0110, 0.0180, 0.0190, 0.0080, 0.0078)
    # High-roof white medical box + crimson chevron stripe
    _add_box_bounds(ob, "prop_suv_white", -0.0256, 0.0045, 0.0050, 0.0228, -0.0098, 0.0098)
    _add_box_bounds(ob, "prop_hydrant_red", -0.0258, 0.0250, 0.0084, 0.0106, -0.0100, 0.0100)
    # Glowing red/blue roof emergency lightbar
    _add_box_bounds(ob, "prop_signal_red", 0.0062, 0.0090, 0.0226, 0.0244, -0.0058, 0.0)
    _add_box_bounds(ob, "prop_beacon_blue", 0.0062, 0.0090, 0.0226, 0.0244, 0.0, 0.0058)
    _add_box_bounds(ob, "prop_signal_red", -0.0250, -0.0226, 0.0228, 0.0242, -0.0052, 0.0052)
    # Headlights (+X) & glowing red taillights (-X)
    for lz in (-0.0070, 0.0070):
        ob.add_quad("prop_lamp_glow", (0.0260, 0.0074, lz + 0.0018), (0.0260, 0.0074, lz - 0.0018), (0.0260, 0.0092, lz - 0.0018), (0.0260, 0.0092, lz + 0.0018), normal=(1, 0, 0))
        ob.add_quad("prop_signal_red", (-0.0259, 0.0078, lz - 0.0019), (-0.0259, 0.0078, lz + 0.0019), (-0.0259, 0.0110, lz + 0.0019), (-0.0259, 0.0110, lz - 0.0019), normal=(-1, 0, 0))
    return ob.write(out_dir / "civic_ambulance_taipei.obj", "Taiwanese white-and-crimson emergency ambulance (5.2 m, +X)")


def _gen_storefront_convenience(out_dir: pathlib.Path) -> int:
    """4.8 m backlit tri-stripe convenience-store fascia with projecting mini-blade (zero trademark, faces -Z)."""
    ob = _new_ob()
    hw, y0, y1, zf = 0.0240, 0.0315, 0.0415, -0.0034
    _add_textured_box_z(ob, "prop_steel_dark", -hw, hw, y0, y1, zf, 0.0,
                        "prop_atlas_lit", prop_tile_uv("storefront_convenience_fascia"))
    # Compact projecting mini-blade perpendicular to facade (-Z side, right end)
    _add_box_bounds(ob, "prop_steel_dark", hw - 0.0012, hw + 0.0004, 0.0318, 0.0412, -0.0120, zf + 0.0004)
    _add_box_bounds(ob, "prop_conv_orange", hw - 0.0014, hw + 0.0006, 0.0386, 0.0408, -0.0116, -0.0038)
    _add_box_bounds(ob, "prop_conv_green",  hw - 0.0014, hw + 0.0006, 0.0358, 0.0380, -0.0116, -0.0038)
    return ob.write(out_dir / "storefront_convenience.obj", "Generic tri-stripe convenience store fascia (textured, 4.8 m, -Z)")

def _gen_storefront_pharmacy(out_dir: pathlib.Path) -> int:
    """4.6 m crisp white/emerald pharmacy fascia with glowing green cross (+) & mini-blade (faces -Z)."""
    ob = _new_ob()
    hw, y0, y1, zf = 0.0230, 0.0315, 0.0412, -0.0034
    _add_textured_box_z(ob, "prop_steel_dark", -hw, hw, y0, y1, zf, 0.0,
                        "prop_atlas_lit", prop_tile_uv("storefront_pharmacy_fascia"))
    # Compact projecting emerald cross mini-blade (-Z side, left end)
    _add_box_bounds(ob, "prop_panel_glow", -hw - 0.0004, -hw + 0.0012, 0.0322, 0.0404, -0.0114, zf + 0.0004)
    _add_box_bounds(ob, "prop_conv_green", -hw - 0.0006, -hw + 0.0014, 0.0338, 0.0388, -0.0086, -0.0066)
    _add_box_bounds(ob, "prop_conv_green", -hw - 0.0006, -hw + 0.0014, 0.0354, 0.0372, -0.0102, -0.0050)
    return ob.write(out_dir / "storefront_pharmacy.obj", "Generic white & emerald pharmacy fascia (textured, 4.6 m, -Z)")

def _gen_storefront_bank_fascia(out_dir: pathlib.Path) -> int:
    """5.4 m deep navy architectural bank fascia with brushed gold trims & flank pilasters (faces -Z)."""
    ob = _new_ob()
    hw, y0, y1, zf = 0.0270, 0.0315, 0.0425, -0.0034
    # Deep navy architectural main band
    _add_box_bounds(ob, "prop_bank_navy", -hw, hw, y0, y1, zf + 0.0004, 0.0)
    # Brushed brass/gold cornice & soffit trim moldings
    _add_box_bounds(ob, "prop_bank_gold", -hw - 0.0006, hw + 0.0006, y1 - 0.0012, y1 + 0.0002, zf - 0.0002, 0.0002)
    _add_box_bounds(ob, "prop_bank_gold", -hw - 0.0004, hw + 0.0004, y0 - 0.0002, y0 + 0.0009, zf, 0.0001)
    # Subtle flanking metallic pilasters
    for sx in (-hw + 0.0016, hw - 0.0016):
        _add_box_bounds(ob, "prop_bank_gold", sx - 0.0010, sx + 0.0010, y0 + 0.0009, y1 - 0.0012, zf - 0.0001, zf + 0.0005)
    # Subtle warm backlit nameplate bar centered inside navy field
    _add_box_bounds(ob, "prop_arcade_warm", -0.0155, 0.0155, 0.0354, 0.0384, zf, zf + 0.0005)
    _add_box_bounds(ob, "prop_bank_gold", -0.0162, 0.0162, 0.0348, 0.0354, zf - 0.0001, zf + 0.0005)
    return ob.write(out_dir / "storefront_bank_fascia.obj", "Architectural navy & gold bank fascia (5.4 m, -Z)")


def _add_sign_post(ob: ObjBuilder, y_top: float = 0.0255) -> None:
    """Shared compact galvanized MOTC road-sign post (plinth + 6-sided mast)."""
    _add_prism(ob, "prop_concrete", 0.0, 0.0, 0.0, 0.0014, 0.0014, 0.0011, segs=6, cap_top=True)
    _add_prism(ob, "prop_galvanized", 0.0, 0.0, 0.0014, y_top, 0.00045, 0.00042, segs=6, cap_top=True)


def _add_disc_z(ob: ObjBuilder, mat: str, cy: float, r: float, z_face: float, segs: int = 12, rot_deg: float = 0.0) -> None:
    """Flat n-gon disc facing -Z (front) with optional rotation in XY plane."""
    c = (0.0, cy, z_face)
    r0 = math.radians(rot_deg)
    for i in range(segs):
        a0 = r0 + (i / segs) * 2.0 * math.pi
        a1 = r0 + ((i + 1) / segs) * 2.0 * math.pi
        p0 = (r * math.cos(a0), cy + r * math.sin(a0), z_face)
        p1 = (r * math.cos(a1), cy + r * math.sin(a1), z_face)
        ob.add_tri(mat, c, p1, p0, normal=(0, 0, -1))


def _add_disc_back_z(ob: ObjBuilder, mat: str, cy: float, r: float, z_face: float, segs: int = 12, rot_deg: float = 0.0) -> None:
    """Flat n-gon galvanized back plate facing +Z."""
    c = (0.0, cy, z_face)
    r0 = math.radians(rot_deg)
    for i in range(segs):
        a0 = r0 + (i / segs) * 2.0 * math.pi
        a1 = r0 + ((i + 1) / segs) * 2.0 * math.pi
        p0 = (r * math.cos(a0), cy + r * math.sin(a0), z_face)
        p1 = (r * math.cos(a1), cy + r * math.sin(a1), z_face)
        ob.add_tri(mat, c, p0, p1, normal=(0, 0, 1))


def _add_tri_z(ob: ObjBuilder, mat: str, pts2d: tuple[tuple[float, float], tuple[float, float], tuple[float, float]], z_face: float) -> None:
    (x0, y0), (x1, y1), (x2, y2) = pts2d
    p0, p1, p2 = (x0, y0, z_face), (x1, y1, z_face), (x2, y2, z_face)
    cross_z = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0)
    if cross_z > 0.0:
        ob.add_tri(mat, p0, p2, p1, normal=(0, 0, -1))
    else:
        ob.add_tri(mat, p0, p1, p2, normal=(0, 0, -1))


def _add_tri_back_z(ob: ObjBuilder, mat: str, pts2d: tuple[tuple[float, float], tuple[float, float], tuple[float, float]], z_face: float) -> None:
    (x0, y0), (x1, y1), (x2, y2) = pts2d
    p0, p1, p2 = (x0, y0, z_face), (x1, y1, z_face), (x2, y2, z_face)
    cross_z = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0)
    if cross_z > 0.0:
        ob.add_tri(mat, p0, p1, p2, normal=(0, 0, 1))
    else:
        ob.add_tri(mat, p0, p2, p1, normal=(0, 0, 1))


def _gen_sign_stop_tw(out_dir: pathlib.Path) -> int:
    """MOTC octagonal red '停' stop sign (75 cm face, single textured octagon, faces -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0245)
    cy = 0.0245
    _add_textured_disc_z(ob, "prop_atlas_sign", cy, 0.0040, -0.00062, prop_tile_uv("sign_stop_tw"), segs=8, rot_deg=22.5)
    _add_disc_back_z(ob, "prop_galvanized", cy, 0.0040, 0.00050, segs=8, rot_deg=22.5)
    return ob.write(out_dir / "sign_stop_tw.obj", "MOTC red octagon STOP sign (textured, 停車再開, 75 cm, -Z)")

def _gen_sign_yield_tw(out_dir: pathlib.Path) -> int:
    """MOTC inverted red-bordered white triangle '讓路' yield sign (90 cm, single textured tri, faces -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0245)
    cy = 0.0248
    u0, v0, u1, v1 = prop_tile_uv("sign_yield_tw")
    uc = 0.5 * (u0 + u1)
    # Viewer LEFT = +X -> u0; RIGHT = -X -> u1; bottom apex -> (uc, v0)
    outer = ((0.0, cy - 0.0046), (-0.0048, cy + 0.0038), (0.0048, cy + 0.0038))
    uvs = ((uc, v0), (u1, v1), (u0, v1))
    _add_textured_tri_z(ob, "prop_atlas_sign", outer, uvs, -0.00062)
    _add_tri_back_z(ob, "prop_galvanized", outer, 0.00050)
    return ob.write(out_dir / "sign_yield_tw.obj", "MOTC inverted triangle YIELD sign (textured, 讓路, 90 cm, -Z)")

def _gen_sign_speed_50_tw(out_dir: pathlib.Path) -> int:
    """MOTC circular speed limit 50 sign (65 cm, single textured disc, faces -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0248)
    cy = 0.0250
    _add_textured_disc_z(ob, "prop_atlas_sign", cy, 0.0036, -0.00062, prop_tile_uv("sign_speed_50_tw"), segs=16)
    _add_disc_back_z(ob, "prop_galvanized", cy, 0.0036, 0.00050, segs=16)
    return ob.write(out_dir / "sign_speed_50_tw.obj", "MOTC circular Speed Limit 50 sign (textured, 速限50, 65 cm, -Z)")

def _gen_sign_no_entry_tw(out_dir: pathlib.Path) -> int:
    """MOTC solid red circular NO ENTRY sign (65 cm, single textured disc, faces -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0245)
    cy = 0.0248
    _add_textured_disc_z(ob, "prop_atlas_sign", cy, 0.0037, -0.00062, prop_tile_uv("sign_no_entry_tw"), segs=16)
    _add_disc_back_z(ob, "prop_galvanized", cy, 0.0037, 0.00050, segs=16)
    return ob.write(out_dir / "sign_no_entry_tw.obj", "MOTC red NO ENTRY sign (textured, 禁止進入, 65 cm, -Z)")

def _gen_sign_oneway_tw(out_dir: pathlib.Path) -> int:
    """MOTC vertical blue rectangular ONE WAY sign (遵20.1 單行道, 45x75 cm, textured box, -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0240)
    cy = 0.0258
    _add_textured_box_z(ob, "prop_galvanized", -0.0025, 0.0025, cy - 0.0039, cy + 0.0039, -0.00062, 0.00050,
                        "prop_atlas_sign", prop_tile_uv("sign_oneway_tw"))
    return ob.write(out_dir / "sign_oneway_tw.obj", "MOTC blue vertical ONE WAY sign (textured, 單行道, 45x75 cm, -Z)")

def _gen_sign_no_parking_tw(out_dir: pathlib.Path) -> int:
    """MOTC circular blue/red NO STOPPING sign (禁止臨時停車, 65 cm, flat textured disc — zero 3D X tubes)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0245)
    cy = 0.0248
    _add_textured_disc_z(ob, "prop_atlas_sign", cy, 0.0036, -0.00062, prop_tile_uv("sign_no_parking_tw"), segs=16)
    _add_disc_back_z(ob, "prop_galvanized", cy, 0.0036, 0.00050, segs=16)
    return ob.write(out_dir / "sign_no_parking_tw.obj", "MOTC blue/red NO STOPPING sign (textured, 禁止臨時停車, 65 cm, -Z)")

def _gen_sign_hook_turn_tw(out_dir: pathlib.Path) -> int:
    """MOTC blue circular two-stage left-turn sign (機慢車兩段左轉, 65 cm, textured disc, -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0252)
    cy = 0.0254
    _add_textured_disc_z(ob, "prop_atlas_sign", cy, 0.0036, -0.00062, prop_tile_uv("sign_hook_turn_tw"), segs=16)
    _add_disc_back_z(ob, "prop_galvanized", cy, 0.0036, 0.00050, segs=16)
    return ob.write(out_dir / "sign_hook_turn_tw.obj", "MOTC two-stage left-turn sign (textured, 兩段左轉, 65 cm, -Z)")

def _gen_sign_warn_ped_tw(out_dir: pathlib.Path) -> int:
    """MOTC upright red-bordered white triangle warning sign + yellow auxiliary plate (textured, -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0245)
    cy = 0.0248
    u0, v0, u1, v1 = prop_tile_uv("sign_warn_ped_tw")
    uc = 0.5 * (u0 + u1)
    # Upright triangle: top apex -> (uc, v1), bottom-left (+X) -> (u0, v0), bottom-right (-X) -> (u1, v0)
    outer = ((0.0, cy + 0.0046), (-0.0048, cy - 0.0038), (0.0048, cy - 0.0038))
    uvs = ((uc, v1), (u1, v0), (u0, v0))
    _add_textured_tri_z(ob, "prop_atlas_sign", outer, uvs, -0.00062)
    _add_tri_back_z(ob, "prop_galvanized", outer, 0.00050)
    # Textured yellow auxiliary plate ('注意行人')
    _add_textured_box_z(ob, "prop_sign_yellow", -0.0036, 0.0036, cy - 0.0064, cy - 0.0042, -0.00062, 0.00050,
                        "prop_atlas_sign", prop_tile_uv("sign_warn_ped_aux"))
    return ob.write(out_dir / "sign_warn_ped_tw.obj", "MOTC warning PEDESTRIAN sign + yellow aux plate (textured, -Z)")

def _gen_sign_warn_signal_tw(out_dir: pathlib.Path) -> int:
    """MOTC upright warning traffic-signal-ahead sign (注意號誌, 90 cm, textured tri, -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0245)
    cy = 0.0248
    u0, v0, u1, v1 = prop_tile_uv("sign_warn_signal_tw")
    uc = 0.5 * (u0 + u1)
    outer = ((0.0, cy + 0.0046), (-0.0048, cy - 0.0038), (0.0048, cy - 0.0038))
    uvs = ((uc, v1), (u1, v0), (u0, v0))
    _add_textured_tri_z(ob, "prop_atlas_sign", outer, uvs, -0.00062)
    _add_tri_back_z(ob, "prop_galvanized", outer, 0.00050)
    return ob.write(out_dir / "sign_warn_signal_tw.obj", "MOTC warning TRAFFIC SIGNAL AHEAD sign (textured, 注意號誌, -Z)")

def _gen_sign_guide_crossing_tw(out_dir: pathlib.Path) -> int:
    """MOTC blue square pedestrian crossing guide sign (行人穿越道, 70x70 cm, textured box, -Z)."""
    ob = _new_ob()
    _add_sign_post(ob, 0.0252)
    cy = 0.0254
    _add_textured_box_z(ob, "prop_galvanized", -0.0037, 0.0037, cy - 0.0037, cy + 0.0037, -0.00062, 0.00050,
                        "prop_atlas_sign", prop_tile_uv("sign_guide_crossing_tw"))
    return ob.write(out_dir / "sign_guide_crossing_tw.obj", "MOTC blue square PEDESTRIAN CROSSING guide sign (textured, -Z)")

def _gen_sign_chevron_hazard_tw(out_dir: pathlib.Path) -> int:
    """MOTC yellow/black refuge-island hazard chevron marker post (1.4 m tall, diagonal texture, -Z)."""
    ob = _new_ob()
    chev_uv = prop_tile_uv("sign_chevron_hazard_tw")
    _add_box_bounds(ob, "prop_concrete", -0.0018, 0.0018, 0.0, 0.0012, -0.0018, 0.0018)
    _add_box_bounds(ob, "prop_galvanized", -0.0006, 0.0006, 0.0012, 0.0068, -0.0006, 0.0006)
    _add_textured_box_z(ob, "prop_sign_yellow", -0.0022, 0.0022, 0.0068, 0.0140, -0.0006, 0.0006,
                        "prop_atlas_sign", chev_uv, "prop_atlas_sign", chev_uv)
    _add_box_bounds(ob, "prop_amber_emissive", -0.0012, 0.0012, 0.0140, 0.0156, -0.0008, 0.0008)
    return ob.write(out_dir / "sign_chevron_hazard_tw.obj", "MOTC diagonal yellow/black hazard chevron post (textured, 1.4 m, -Z)")

def _gen_convex_mirror_tw(out_dir: pathlib.Path) -> int:
    """2.6 m galvanized pole + 80 cm circular safety-orange hooded convex mirror dome (true mirror chrome, -Z)."""
    ob = ObjBuilder("props.mtl", xz_decimals=5, y_decimals=5)
    _add_sign_post(ob, 0.0245)
    cy = 0.0252
    r_m = 0.00385
    r_rim = 0.00445
    R_sph = 0.0056
    z_rim = -0.0004
    dz_c = math.sqrt(R_sph * R_sph - r_m * r_m)
    z_c = z_rim + dz_c
    segs = 20
    rings = 5

    # Curved convex chrome spherical cap bulging toward -Z with exact radial outward normals
    def _dome_pt_n(rho: float, ang: float) -> tuple[tuple[float, float, float], tuple[float, float, float]]:
        ca, sa = math.cos(ang), math.sin(ang)
        x = rho * ca
        y = cy + rho * sa
        dz = math.sqrt(max(0.0, R_sph * R_sph - rho * rho))
        z = z_c - dz
        return ((x, y, z), (x / R_sph, (y - cy) / R_sph, -dz / R_sph))

    apex_p, apex_n = _dome_pt_n(0.0, 0.0)
    for ri in range(rings):
        rho0 = (ri / rings) * r_m
        rho1 = ((ri + 1) / rings) * r_m
        for si in range(segs):
            a0 = (si / segs) * 2.0 * math.pi
            a1 = ((si + 1) / segs) * 2.0 * math.pi
            if ri == 0:
                p1, n1 = _dome_pt_n(rho1, a0)
                p2, n2 = _dome_pt_n(rho1, a1)
                ob.add_tri("prop_mirror_chrome", apex_p, p2, p1, normals=(apex_n, n2, n1))
            else:
                p00, n00 = _dome_pt_n(rho0, a0)
                p01, n01 = _dome_pt_n(rho0, a1)
                p11, n11 = _dome_pt_n(rho1, a1)
                p10, n10 = _dome_pt_n(rho1, a0)
                ob.add_quad("prop_mirror_chrome", p00, p01, p11, p10, normals=(n00, n01, n11, n10))

    # Non-emissive safety-orange circular rim bezel & back housing
    for si in range(segs):
        a0 = (si / segs) * 2.0 * math.pi
        a1 = ((si + 1) / segs) * 2.0 * math.pi
        c0, s0 = math.cos(a0), math.sin(a0)
        c1, s1 = math.cos(a1), math.sin(a1)
        # Front bezel ring connecting mirror edge to outer orange rim
        ob.add_quad("prop_safety_orange",
                    (r_m * c0, cy + r_m * s0, z_rim), (r_m * c1, cy + r_m * s1, z_rim),
                    (r_rim * c1, cy + r_rim * s1, z_rim), (r_rim * c0, cy + r_rim * s0, z_rim),
                    normal=(0, 0, -1))
        # Outer cylindrical side shell (-0.0004 .. +0.0005)
        ob.add_quad("prop_safety_orange",
                    (r_rim * c0, cy + r_rim * s0, z_rim), (r_rim * c0, cy + r_rim * s0, 0.0005),
                    (r_rim * c1, cy + r_rim * s1, 0.0005), (r_rim * c1, cy + r_rim * s1, z_rim))
    _add_disc_back_z(ob, "prop_safety_orange", cy, r_rim, 0.0005, segs=segs)

    # Seamless upper 180-deg safety-orange rain hood visor flush with housing shell (z=0.0005 -> -0.0026)
    hood_segs = 16
    r_h_in = r_rim - 0.00010
    r_h_out = r_rim + 0.00042
    for hi in range(hood_segs):
        t0 = hi / hood_segs
        t1 = (hi + 1) / hood_segs
        a0 = math.pi * t0
        a1 = math.pi * t1
        c0, s0 = math.cos(a0), math.sin(a0)
        c1, s1 = math.cos(a1), math.sin(a1)
        tip0 = z_rim - 0.0022 * (math.sin(a0) ** 0.75)
        tip1 = z_rim - 0.0022 * (math.sin(a1) ** 0.75)
        # Outer hood shell
        ob.add_quad("prop_safety_orange",
                    (r_h_out * c0, cy + r_h_out * s0, 0.0005), (r_h_out * c1, cy + r_h_out * s1, 0.0005),
                    (r_h_out * c1, cy + r_h_out * s1, tip1), (r_h_out * c0, cy + r_h_out * s0, tip0))
        # Inner hood underside
        ob.add_quad("prop_safety_orange",
                    (r_h_in * c0, cy + r_h_in * s0, tip0), (r_h_in * c1, cy + r_h_in * s1, tip1),
                    (r_h_in * c1, cy + r_h_in * s1, 0.0005), (r_h_in * c0, cy + r_h_in * s0, 0.0005))
        # Front thin rim lip
        ob.add_quad("prop_safety_orange",
                    (r_h_in * c0, cy + r_h_in * s0, tip0), (r_h_out * c0, cy + r_h_out * s0, tip0),
                    (r_h_out * c1, cy + r_h_out * s1, tip1), (r_h_in * c1, cy + r_h_in * s1, tip1),
                    normal=(0, 0, -1))
    # Rear galvanized mounting bracket
    _add_box_bounds(ob, "prop_galvanized", -0.0008, 0.0008, cy - 0.0008, cy + 0.0008, 0.0004, 0.0012)
    return ob.write(out_dir / "convex_mirror_tw.obj", "Taipei blind-corner hooded convex mirror dome (true chrome, 2.6 m, -Z)")

def _gen_signal_controller_box(out_dir: pathlib.Path) -> int:
    """MOTC Art. 225 stainless-steel traffic-signal controller cabinet (textured front, 0.72x0.52x1.42 m, -Z)."""
    ob = _new_ob()
    _add_box_bounds(ob, "prop_concrete", -0.0042, 0.0042, 0.0, 0.0018, -0.0032, 0.0032)
    _add_textured_box_z(ob, "prop_galvanized", -0.0036, 0.0036, 0.0018, 0.0136, -0.0026, 0.0026,
                        "prop_atlas_matte", prop_tile_uv("signal_controller_door"))
    _add_box_bounds(ob, "prop_curb_dark", -0.0040, 0.0040, 0.0136, 0.0144, -0.0030, 0.0030)
    return ob.write(out_dir / "signal_controller_box.obj", "MOTC Art. 225 stainless traffic-signal controller cabinet (textured, -Z)")

def _gen_delineator_post_tw(out_dir: pathlib.Path) -> int:
    """75 cm elastic orange flexible delineator post (回復式導桿) with 5 flush stacked bands (zero overlap)."""
    ob = _new_ob()
    _add_prism(ob, "prop_rubber", 0.0, 0.0, 0.0, 0.0008, 0.0013, 0.0011, segs=6, cap_top=True)
    bands = (
        (0.0008, 0.0038, "prop_safety_orange", False),
        (0.0038, 0.0048, "prop_white", False),
        (0.0048, 0.0056, "prop_safety_orange", False),
        (0.0056, 0.0066, "prop_white", False),
        (0.0066, 0.0075, "prop_safety_orange", True),
    )
    for y0, y1, mat, cap in bands:
        _add_prism(ob, mat, 0.0, 0.0, y0, y1, 0.00050, 0.00050, segs=6, cap_top=cap)
    return ob.write(out_dir / "delineator_post_tw.obj", "Taipei 75 cm orange flexible delineator post (non-overlapping bands)")

def _gen_speed_camera_tw(out_dir: pathlib.Path) -> int:
    """3.6 m grey steel pole + rectangular dual-lens speed-camera housing (textured front, -Z)."""
    ob = _new_ob()
    _add_prism(ob, "prop_concrete", 0.0, 0.0, 0.0, 0.0022, 0.0020, 0.0016, segs=6, cap_top=True)
    _add_prism(ob, "prop_galvanized", 0.0, 0.0, 0.0022, 0.0320, 0.00075, 0.00062, segs=6, cap_top=True)
    _add_textured_box_z(ob, "prop_concrete", -0.0024, 0.0024, 0.0315, 0.0378, -0.0022, 0.0022,
                        "prop_atlas_matte", prop_tile_uv("speed_camera_front"))
    _add_box_bounds(ob, "prop_steel_dark", -0.0026, 0.0026, 0.0376, 0.0384, -0.0032, 0.0024)
    return ob.write(out_dir / "speed_camera_tw.obj", "Taiwanese fixed speed-camera enforcement pole (textured front, 3.6 m, -Z)")

def _gen_potted_plants_tw(out_dir: pathlib.Path) -> int:
    """Lean 3-pot residential doorstep planter cluster (1.4 x 0.55 m, terracotta & dark planters)."""
    ob = _new_ob()
    pots = (
        (-0.0046, 0.0, 0.0020, 0.0032, "prop_brick_school", "prop_leaf_bright", 101),
        ( 0.0002, 0.0004, 0.0024, 0.0038, "prop_curb_dark", "prop_leaf_dark", 211),
        ( 0.0048, -0.0002, 0.0018, 0.0028, "prop_brick_school", "prop_leaf_sun", 317),
    )
    for px, pz, pr, ph, pmat, lmat, seed in pots:
        _add_prism(ob, pmat, px, pz, 0.0, ph, pr * 0.78, pr, segs=6, cap_top=True, top_mat="prop_soil")
        _add_foliage_clump(ob, lmat, px, ph + pr * 1.45, pz, pr * 1.55, pr * 1.85, pr * 1.45, seed=seed)
    return ob.write(out_dir / "potted_plants_tw.obj", "Lean 3-pot residential doorstep planter cluster (1.4x0.55 m)")


def _add_fascia_with_blade(
    ob: ObjBuilder,
    tile_name: str,
    hw: float,
    y0: float,
    y1: float,
    zf: float,
    blade_side: int = 0,
    blade_top_mat: str = "prop_mrt_blue",
    blade_bot_mat: str = "prop_bus_emerald",
) -> None:
    """Shared lean texture-first horizontal fascia + optional projecting mini-blade (faces -Z)."""
    _add_textured_box_z(ob, "prop_steel_dark", -hw, hw, y0, y1, zf, 0.0,
                        "prop_atlas_lit", prop_tile_uv(tile_name))
    if blade_side != 0:
        bx0 = hw - 0.0012 if blade_side > 0 else -hw - 0.0004
        bx1 = hw + 0.0004 if blade_side > 0 else -hw + 0.0012
        _add_box_bounds(ob, "prop_steel_dark", bx0, bx1, y0 + 0.0004, y1 - 0.0003, -0.0114, zf + 0.0004)
        ym = 0.5 * (y0 + y1)
        _add_box_bounds(ob, blade_top_mat, bx0 - 0.0002, bx1 + 0.0002, ym + 0.0002, y1 - 0.0008, -0.0110, -0.0040)
        _add_box_bounds(ob, blade_bot_mat, bx0 - 0.0002, bx1 + 0.0002, y0 + 0.0009, ym - 0.0002, -0.0110, -0.0040)


def _gen_storefront_cvs_bluegreen(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_fascia_with_blade(ob, "storefront_cvs_bluegreen", 0.0240, 0.0315, 0.0415, -0.0034,
                           blade_side=1, blade_top_mat="prop_mrt_blue", blade_bot_mat="prop_conv_green")
    return ob.write(out_dir / "storefront_cvs_bluegreen.obj", "Generic blue/white/green convenience store fascia (4.8 m, -Z)")


def _gen_storefront_cvs_redwhite(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_fascia_with_blade(ob, "storefront_cvs_redwhite", 0.0240, 0.0315, 0.0415, -0.0034,
                           blade_side=1, blade_top_mat="prop_hydrant_red", blade_bot_mat="prop_white")
    return ob.write(out_dir / "storefront_cvs_redwhite.obj", "Generic crimson/white convenience store fascia (4.8 m, -Z)")


def _gen_storefront_supermarket(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_textured_box_z(ob, "prop_bank_navy", -0.0290, 0.0290, 0.0315, 0.0428, -0.0036, 0.0,
                        "prop_atlas_lit", prop_tile_uv("storefront_supermarket"))
    return ob.write(out_dir / "storefront_supermarket.obj", "Generic royal-blue supermarket fascia (5.8 m, -Z)")


def _gen_storefront_drugstore_coral(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_fascia_with_blade(ob, "storefront_drugstore_coral", 0.0235, 0.0315, 0.0415, -0.0034,
                           blade_side=-1, blade_top_mat="prop_safety_orange", blade_bot_mat="prop_white")
    return ob.write(out_dir / "storefront_drugstore_coral.obj", "Generic coral/white drugstore fascia (4.7 m, -Z)")


def _gen_storefront_cafe_green(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_fascia_with_blade(ob, "storefront_cafe_green", 0.0235, 0.0315, 0.0412, -0.0034,
                           blade_side=1, blade_top_mat="prop_bus_emerald", blade_bot_mat="prop_white")
    return ob.write(out_dir / "storefront_cafe_green.obj", "Generic forest-green coffee chain fascia (4.7 m, -Z)")


def _gen_storefront_cafe_amber(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_textured_box_z(ob, "prop_steel_dark", -0.0225, 0.0225, 0.0315, 0.0410, -0.0034, 0.0,
                        "prop_atlas_lit", prop_tile_uv("storefront_cafe_amber"))
    return ob.write(out_dir / "storefront_cafe_amber.obj", "Generic amber/espresso coffee chain fascia (4.5 m, -Z)")


def _gen_storefront_tea_shop(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_textured_box_z(ob, "prop_bank_navy", -0.0210, 0.0210, 0.0315, 0.0408, -0.0034, 0.0,
                        "prop_atlas_lit", prop_tile_uv("storefront_tea_shop"))
    return ob.write(out_dir / "storefront_tea_shop.obj", "Generic yellow/navy tea shop fascia (4.2 m, -Z)")


def _gen_storefront_fastfood(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_fascia_with_blade(ob, "storefront_fastfood", 0.0255, 0.0315, 0.0420, -0.0035,
                           blade_side=1, blade_top_mat="prop_hydrant_red", blade_bot_mat="prop_sign_yellow")
    return ob.write(out_dir / "storefront_fastfood.obj", "Generic crimson/gold fast-food fascia (5.1 m, -Z)")


def _gen_storefront_eatery_chain(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_textured_box_z(ob, "prop_steel_dark", -0.0225, 0.0225, 0.0315, 0.0410, -0.0034, 0.0,
                        "prop_atlas_lit", prop_tile_uv("storefront_eatery_chain"))
    return ob.write(out_dir / "storefront_eatery_chain.obj", "Generic terracotta/cream chain eatery fascia (4.5 m, -Z)")


def _gen_storefront_telecom_3c(out_dir: pathlib.Path) -> int:
    ob = _new_ob()
    _add_textured_box_z(ob, "prop_bank_navy", -0.0235, 0.0235, 0.0315, 0.0412, -0.0034, 0.0,
                        "prop_atlas_lit", prop_tile_uv("storefront_telecom_3c"))
    return ob.write(out_dir / "storefront_telecom_3c.obj", "Generic blue/orange telecom & 3C chain fascia (4.7 m, -Z)")


def _gen_fuel_canopy_tw(out_dir: pathlib.Path) -> int:
    """Zero-trademark Taipei service-station canopy (10.0x6.4x4.6 m) with 4 columns & twin pump islands."""
    ob = _new_ob()
    hw_x, hw_z = 0.0500, 0.0320
    y0, y1 = 0.0385, 0.0465
    fuv = prop_tile_uv("fuel_canopy_fascia")
    u0, v0, u1, v1 = fuv
    # Concrete forecourt apron pad (subtle 8 cm curb slab)
    _add_box_bounds(ob, "prop_concrete", -hw_x - 0.004, hw_x + 0.004, 0.0, 0.0008, -hw_z - 0.004, hw_z + 0.004)
    # Canopy roof slab with textured frieze on all 4 vertical perimeter faces
    ob.add_quad("prop_white", (-hw_x, y1, hw_z), (hw_x, y1, hw_z), (hw_x, y1, -hw_z), (-hw_x, y1, -hw_z), normal=(0, 1, 0))
    ob.add_quad("prop_white", (-hw_x, y0, -hw_z), (hw_x, y0, -hw_z), (hw_x, y0, hw_z), (-hw_x, y0, hw_z), normal=(0, -1, 0))
    ob.add_quad("prop_atlas_lit", (hw_x, y0, -hw_z), (-hw_x, y0, -hw_z), (-hw_x, y1, -hw_z), (hw_x, y1, -hw_z), (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, -1))
    ob.add_quad("prop_atlas_lit", (-hw_x, y0, hw_z), (hw_x, y0, hw_z), (hw_x, y1, hw_z), (-hw_x, y1, hw_z), (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, 1))
    ob.add_quad("prop_atlas_lit", (-hw_x, y0, -hw_z), (-hw_x, y0, hw_z), (-hw_x, y1, hw_z), (-hw_x, y1, -hw_z), (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(-1, 0, 0))
    ob.add_quad("prop_atlas_lit", (hw_x, y0, hw_z), (hw_x, y0, -hw_z), (hw_x, y1, -hw_z), (hw_x, y1, hw_z), (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(1, 0, 0))
    # Warm under-canopy LED soffit panels
    for lx in (-0.024, 0.024):
        ob.add_quad("prop_panel_glow", (lx - 0.008, y0 - 0.0004, -0.014), (lx + 0.008, y0 - 0.0004, -0.014),
                    (lx + 0.008, y0 - 0.0004, 0.014), (lx - 0.008, y0 - 0.0004, 0.014), normal=(0, -1, 0))
    # 4 steel canopy support columns seated on twin concrete pump islands
    for ix in (-0.024, 0.024):
        _add_box_bounds(ob, "prop_curb_dark", ix - 0.0045, ix + 0.0045, 0.0008, 0.0024, -0.0220, 0.0220)
        for cz in (-0.0185, 0.0185):
            _add_box_bounds(ob, "prop_white", ix - 0.0022, ix + 0.0022, 0.0024, y0, cz - 0.0022, cz + 0.0022)
        # Dual fuel dispensers per island (blue lower body + crimson upper bezel)
        for dz in (-0.0075, 0.0075):
            _add_box_bounds(ob, "prop_mrt_blue", ix - 0.0030, ix + 0.0030, 0.0024, 0.0148, dz - 0.0028, dz + 0.0028)
            _add_box_bounds(ob, "prop_hydrant_red", ix - 0.0032, ix + 0.0032, 0.0148, 0.0176, dz - 0.0030, dz + 0.0030)
            _add_box_bounds(ob, "prop_panel_glow", ix - 0.0033, ix + 0.0033, 0.0110, 0.0140, dz - 0.0018, dz + 0.0018)
    return ob.write(out_dir / "fuel_canopy_tw.obj", "Generic Taipei service-station canopy & twin pump islands (10x6.4x4.6 m)")


def _gen_underground_parking_entry(out_dir: pathlib.Path) -> int:
    """Zero-trademark Taipei underground parking ramp portal (5.2x3.4x4.2 m, -Z opening)."""
    ob = _new_ob()
    # Retaining side walls & rear concrete lintel framing the dark descending ramp throat
    _add_box_bounds(ob, "prop_concrete", -0.0260, -0.0205, 0.0, 0.0320, -0.0200, 0.0220)
    _add_box_bounds(ob, "prop_concrete", 0.0205, 0.0260, 0.0, 0.0320, -0.0200, 0.0220)
    _add_box_bounds(ob, "prop_concrete", -0.0265, 0.0265, 0.0265, 0.0345, -0.0210, 0.0225)
    # Dark interior tunnel mouth & sloping concrete ramp floor leading underground
    _add_box_bounds(ob, "prop_frame_dark", -0.0205, 0.0205, 0.0005, 0.0265, 0.0060, 0.0220)
    ob.add_quad("prop_curb_dark", (-0.0202, 0.0006, -0.0200), (0.0202, 0.0006, -0.0200),
                (0.0202, 0.0002, 0.0065), (-0.0202, 0.0002, 0.0065), normal=(0, 1, 0))
    # Front-facing blue P + hazard height-clearance fascia board (proud on -Z)
    puv = prop_tile_uv("parking_underground_fascia")
    u0, v0, u1, v1 = puv
    ob.add_quad("prop_atlas_lit", (0.0255, 0.0265, -0.0216), (-0.0255, 0.0265, -0.0216),
                (-0.0255, 0.0345, -0.0216), (0.0255, 0.0345, -0.0216),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, -1))
    # Rear return fascia (subtle blue box) & pair of safety yellow entrance bollards
    _add_box_bounds(ob, "prop_mrt_blue", -0.0255, 0.0255, 0.0265, 0.0345, -0.0215, -0.0206)
    for bx in (-0.0232, 0.0232):
        _add_box_bounds(ob, "prop_sign_yellow", bx - 0.0012, bx + 0.0012, 0.0, 0.0092, -0.0245, -0.0221)
    # Suspended overhead height-clearance bar
    _add_box_bounds(ob, "prop_sign_yellow", -0.0202, 0.0202, 0.0238, 0.0252, -0.0206, -0.0196)
    return ob.write(out_dir / "underground_parking_entry.obj", "Taipei underground parking ramp portal (5.2x3.4x4.2 m, -Z)")


def _gen_civic_church_facade(out_dir: pathlib.Path) -> int:
    """Zero-trademark Taipei Christian church entrance frontage (5.0x4.6 m, -Z facing)."""
    ob = _new_ob()
    # Sandstone base pilasters flanking glazed/wood double entrance doors (extended -20 cm for sloped sidewalks)
    _add_box_bounds(ob, "prop_concrete", -0.0250, -0.0185, -0.0020, 0.0390, -0.0040, 0.0060)
    _add_box_bounds(ob, "prop_concrete", 0.0185, 0.0250, -0.0020, 0.0390, -0.0040, 0.0060)
    _add_box_bounds(ob, "prop_brick_school", -0.0185, 0.0185, -0.0020, 0.0265, -0.0010, 0.0050)
    # Warm timber double door panel
    _add_box_bounds(ob, "prop_bench_wood", -0.0105, 0.0105, -0.0010, 0.0230, -0.0022, -0.0004)
    # Pitched gable canopy cornice + textured church transom board
    _add_box_bounds(ob, "prop_concrete", -0.0265, 0.0265, 0.0265, 0.0385, -0.0055, 0.0060)
    cuv = prop_tile_uv("civic_church_fascia")
    u0, v0, u1, v1 = cuv
    ob.add_quad("prop_atlas_lit", (0.0245, 0.0278, -0.0061), (-0.0245, 0.0278, -0.0061),
                (-0.0245, 0.0372, -0.0061), (0.0245, 0.0372, -0.0061),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, -1))
    # Gable pediment roof cap
    ob.add_tri("prop_brick_school", (0.0270, 0.0385, -0.0062), (-0.0270, 0.0385, -0.0062), (0.0, 0.0475, -0.0062), normal=(0, 0, -1))
    ob.add_tri("prop_brick_school", (-0.0270, 0.0385, 0.0062), (0.0270, 0.0385, 0.0062), (0.0, 0.0475, 0.0062), normal=(0, 0, 1))
    ob.add_quad("prop_brick_school", (-0.0270, 0.0385, -0.0062), (0.0, 0.0475, -0.0062),
                (0.0, 0.0475, 0.0062), (-0.0270, 0.0385, 0.0062), normal=(-0.31, 0.95, 0))
    ob.add_quad("prop_brick_school", (0.0, 0.0475, -0.0062), (0.0270, 0.0385, -0.0062),
                (0.0270, 0.0385, 0.0062), (0.0, 0.0475, 0.0062), normal=(0.31, 0.95, 0))
    # Golden Latin cross atop gable apex
    _add_box_bounds(ob, "prop_bank_gold", -0.0010, 0.0010, 0.0468, 0.0605, -0.0038, -0.0018)
    _add_box_bounds(ob, "prop_bank_gold", -0.0046, 0.0046, 0.0542, 0.0562, -0.0038, -0.0018)
    return ob.write(out_dir / "civic_church_facade.obj", "Taipei Christian church entrance frontage with gable & cross (5x6 m, -Z)")


def _gen_doorplate_taipei_green(out_dir: pathlib.Path) -> int:
    """Authentic Taipei City emerald-green enamel wall doorplate (0.48x0.24 m, mounted at y=2.35 m, -Z)."""
    ob = _new_ob()
    duv = prop_tile_uv("taipei_doorplate_green")
    u0, v0, u1, v1 = duv
    # Separate enamel face cleanly from dark backing plate (> float32 shadow bias across city coords)
    _add_box_bounds(ob, "prop_frame_dark", -0.0025, 0.0025, 0.0223, 0.0247, -0.0002, 0.0004)
    ob.add_quad("prop_atlas_sign", (0.0024, 0.02235, -0.00095), (-0.0024, 0.02235, -0.00095),
                (-0.0024, 0.02465, -0.00095), (0.0024, 0.02465, -0.00095),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, -1))
    return ob.write(out_dir / "doorplate_taipei_green.obj", "Taipei emerald-green enamel wall doorplate (0.48x0.24 m, -Z)")


def _gen_mall_crown_sign(out_dir: pathlib.Path, fname: str, tile: str, desc: str) -> int:
    """Gigantic backlit shopping-mall / commercial crown sign (12.0 m x 3.0 m x 0.55 m, faces -Z)."""
    ob = _new_ob()
    u0, v0, u1, v1 = prop_tile_uv(tile)
    hx, hy = 0.0600, 0.0150
    _add_box_bounds(ob, "prop_frame_dark", -hx - 0.0012, hx + 0.0012, -hy - 0.0012, hy + 0.0012, -0.0022, 0.0033)
    # Recessed mounting brackets connecting sign to facade at z=0.0033
    for bx in (-0.042, 0.0, 0.042):
        _add_box_bounds(ob, "prop_galvanized", bx - 0.0018, bx + 0.0018, -hy * 0.7, hy * 0.7, 0.0033, 0.0068)
    # Front backlit panel pushed 1.5 mm ahead of dark bezel to eliminate z-fighting
    ob.add_quad("prop_atlas_lightbox", (hx, -hy, -0.0037), (-hx, -hy, -0.0037),
                (-hx, hy, -0.0037), (hx, hy, -0.0037),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, -1))
    return ob.write(out_dir / fname, desc)


def _gen_mall_vertical_sign_mega(out_dir: pathlib.Path) -> int:
    """Giant double-sided commercial vertical LED blade (2.2 m wide x 10.5 m tall, projects -Z)."""
    ob = _new_ob()
    u0, v0, u1, v1 = prop_tile_uv("mall_sign_vertical_led")
    hx, y0, y1, z_tip = 0.00225, 0.0, 0.1050, -0.0220
    _add_box_bounds(ob, "prop_frame_dark", -hx, hx, y0, y1, z_tip, 0.0)
    # Dual galvanized steel cantilever wall brackets
    for by in (0.018, 0.087):
        _add_box_bounds(ob, "prop_galvanized", -0.0016, 0.0016, by - 0.0014, by + 0.0014, 0.0, 0.0135)
    # +X side (screen-right is -Z)
    ob.add_quad("prop_atlas_lightbox",
                (hx + 0.0012, y0 + 0.0012, -0.0012), (hx + 0.0012, y0 + 0.0012, z_tip + 0.0012),
                (hx + 0.0012, y1 - 0.0012, z_tip + 0.0012), (hx + 0.0012, y1 - 0.0012, -0.0012),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(1, 0, 0))
    # -X side (screen-right is +Z)
    ob.add_quad("prop_atlas_lightbox",
                (-hx - 0.0012, y0 + 0.0012, z_tip + 0.0012), (-hx - 0.0012, y0 + 0.0012, -0.0012),
                (-hx - 0.0012, y1 - 0.0012, -0.0012), (-hx - 0.0012, y1 - 0.0012, z_tip + 0.0012),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(-1, 0, 0))
    return ob.write(out_dir / "mall_vertical_sign_mega.obj", "Giant double-sided commercial vertical LED blade (2.2x10.5 m, -Z)")


def _gen_directory_totem(out_dir: pathlib.Path, fname: str, tile: str, hx: float, y_bot: float, y_top: float, hz: float, plinth_mat: str, desc: str) -> int:
    """Double-sided backlit entrance directory monolith / tenant board (faces -Z and +Z)."""
    ob = _new_ob()
    u0, v0, u1, v1 = prop_tile_uv(tile)
    _add_box_bounds(ob, plinth_mat, -hx - 0.0012, hx + 0.0012, 0.0, y_bot, -hz - 0.0014, hz + 0.0014)
    _add_box_bounds(ob, "prop_frame_dark", -hx, hx, y_bot, y_top, -hz, hz)
    zf = -hz - 0.0012
    zb = hz + 0.0012
    ob.add_quad("prop_atlas_lightbox", (hx - 0.0005, y_bot + 0.0008, zf), (-hx + 0.0005, y_bot + 0.0008, zf),
                (-hx + 0.0005, y_top - 0.0008, zf), (hx - 0.0005, y_top - 0.0008, zf),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, -1))
    ob.add_quad("prop_atlas_lightbox", (-hx + 0.0005, y_bot + 0.0008, zb), (hx - 0.0005, y_bot + 0.0008, zb),
                (hx - 0.0005, y_top - 0.0008, zb), (-hx + 0.0005, y_top - 0.0008, zb),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, 1))
    return ob.write(out_dir / fname, desc)


@dataclass(frozen=True)
class PylonSignSpec:
    """Validated parametric descriptor for a standalone high-rise Taipei pylon pole sign (高立柱招牌)."""
    fname: str
    tile: str
    desc: str
    plinth_h: float
    plinth_hx: float
    plinth_mat: str
    pole_r: float
    pole_mat: str
    cab_hx: float
    cab_y0: float
    cab_y1: float
    cab_hz: float
    cap_h: float
    trim_mat: str

    def __post_init__(self) -> None:
        if not (self.plinth_h > 0.0 and self.plinth_hx > 0.0):
            raise ValueError(f"{self.fname}: plinth dimensions must be > 0")
        if not (self.pole_r > 0.0 and self.cab_hx > 0.0 and self.cab_hz > 0.0 and self.cap_h > 0.0):
            raise ValueError(f"{self.fname}: pole/cabinet/cap dimensions must be > 0")
        if not (self.cab_y0 > self.plinth_h + 0.01 and self.cab_y1 > self.cab_y0):
            raise ValueError(f"{self.fname}: cabinet Y range must sit cleanly above plinth")


def _gen_pylon_pole_sign(out_dir: pathlib.Path, spec: PylonSignSpec) -> int:
    """Double-sided backlit high-rise pylon cabinet atop an octagonal steel monopole (faces -Z/+Z)."""
    ob = _new_ob()
    u0, v0, u1, v1 = prop_tile_uv(spec.tile)
    ph = spec.plinth_h
    phx = spec.plinth_hx
    # Stepped reinforced concrete pedestal plinth + bolted galvanized steel flange collar
    _add_box_bounds(ob, spec.plinth_mat, -phx - 0.0014, phx + 0.0014, 0.0, ph * 0.35, -phx - 0.0014, phx + 0.0014)
    _add_box_bounds(ob, spec.plinth_mat, -phx, phx, ph * 0.35, ph, -phx, phx)
    _add_prism(ob, "prop_galvanized", 0.0, 0.0, ph, ph + 0.0022, spec.pole_r * 1.65, spec.pole_r * 1.55, segs=8, cap_top=True, cap_bot=False)
    # 8-sided vertical steel monopole column + mid structural ring collar + top T-yoke crosshead
    _add_prism(ob, spec.pole_mat, 0.0, 0.0, ph, spec.cab_y0, spec.pole_r, spec.pole_r * 0.96, segs=8, cap_top=False, cap_bot=False)
    mid_y = 0.5 * (ph + spec.cab_y0)
    _add_prism(ob, spec.trim_mat, 0.0, 0.0, mid_y - 0.0014, mid_y + 0.0014, spec.pole_r * 1.24, spec.pole_r * 1.24, segs=8, cap_top=True, cap_bot=True)
    yoke_hx = spec.cab_hx * 0.68
    _add_box_bounds(ob, spec.trim_mat, -yoke_hx, yoke_hx, spec.cab_y0 - 0.0038, spec.cab_y0, -spec.cab_hz * 0.92, spec.cab_hz * 0.92)
    # Double-sided backlit cabinet + top weather cap
    _add_box_bounds(ob, "prop_frame_dark", -spec.cab_hx, spec.cab_hx, spec.cab_y0, spec.cab_y1, -spec.cab_hz, spec.cab_hz)
    _add_box_bounds(ob, spec.trim_mat, -spec.cab_hx - 0.0012, spec.cab_hx + 0.0012, spec.cab_y1, spec.cab_y1 + spec.cap_h, -spec.cab_hz - 0.0012, spec.cab_hz + 0.0012)
    # Textured lightbox faces pushed 14 cm (0.0014 u) ahead of frame bezel for float32 shadow-bias safety
    zf = -spec.cab_hz - 0.0014
    zb = spec.cab_hz + 0.0014
    inset = 0.0012
    ob.add_quad("prop_atlas_lightbox",
                (spec.cab_hx - inset, spec.cab_y0 + inset, zf), (-spec.cab_hx + inset, spec.cab_y0 + inset, zf),
                (-spec.cab_hx + inset, spec.cab_y1 - inset, zf), (spec.cab_hx - inset, spec.cab_y1 - inset, zf),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, -1))
    ob.add_quad("prop_atlas_lightbox",
                (-spec.cab_hx + inset, spec.cab_y0 + inset, zb), (spec.cab_hx - inset, spec.cab_y0 + inset, zb),
                (spec.cab_hx - inset, spec.cab_y1 - inset, zb), (-spec.cab_hx + inset, spec.cab_y1 - inset, zb),
                (u0, v0), (u1, v0), (u1, v1), (u0, v1), normal=(0, 0, 1))
    return ob.write(out_dir / spec.fname, spec.desc)


_PYLON_SPECS: tuple[PylonSignSpec, ...] = (
    PylonSignSpec(
        fname="pylon_sign_retail_tall.obj",
        tile="pylon_sign_retail",
        desc="High-rise hypermarket/shopping-center standalone pylon sign (14.2 m, faces +-Z)",
        plinth_h=0.0135, plinth_hx=0.0068, plinth_mat="prop_concrete",
        pole_r=0.0028, pole_mat="prop_galvanized",
        cab_hx=0.0270, cab_y0=0.1020, cab_y1=0.1400, cab_hz=0.0028,
        cap_h=0.0020, trim_mat="prop_frame_dark",
    ),
    PylonSignSpec(
        fname="pylon_sign_corporate_tall.obj",
        tile="pylon_sign_corporate",
        desc="High-rise corporate HQ / tech-park standalone pylon sign (15.8 m, faces +-Z)",
        plinth_h=0.0150, plinth_hx=0.0062, plinth_mat="prop_curb_dark",
        pole_r=0.0025, pole_mat="prop_frame_dark",
        cab_hx=0.0190, cab_y0=0.1160, cab_y1=0.1560, cab_hz=0.0025,
        cap_h=0.0022, trim_mat="prop_galvanized",
    ),
    PylonSignSpec(
        fname="pylon_sign_fuel_tall.obj",
        tile="pylon_sign_fuel",
        desc="Arterial Taipei fuel-station LED price pylon pole sign (9.6 m, faces +-Z)",
        plinth_h=0.0100, plinth_hx=0.0048, plinth_mat="prop_concrete",
        pole_r=0.0020, pole_mat="prop_galvanized",
        cab_hx=0.0110, cab_y0=0.0620, cab_y1=0.0940, cab_hz=0.0021,
        cap_h=0.0018, trim_mat="prop_frame_dark",
    ),
)


def generate_prop_library(out_dir: pathlib.Path) -> dict[str, int]:
    """Generate all reusable street-prop units + 4 composite assemblies and return {filename: tri_count}."""
    out_dir.mkdir(parents=True, exist_ok=True)
    _write_props_mtl(out_dir)
    generate_prop_atlas(out_dir)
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
        ("mrt_exit_box_canopy.obj", _gen_mrt_exit_box_canopy),
        ("mrt_exit_open_stair.obj", _gen_mrt_exit_open_stair),
        ("mrt_exit_elevator.obj", _gen_mrt_exit_elevator),
        ("overpass_stair_tower.obj", _gen_overpass_stair_tower),
        ("ped_underpass_entry.obj", _gen_ped_underpass_entry),
        ("youbike_rack_unit.obj", _gen_youbike_rack_unit),
        ("planter_hedge_unit.obj", _gen_planter_hedge_unit),
        ("drain_grate_unit.obj", _gen_drain_grate_unit),
        ("manhole_cover_unit.obj", _gen_manhole_cover_unit),
        ("lane_arrow_unit.obj", _gen_lane_arrow_unit),
        ("viaduct_pier_unit.obj", _gen_viaduct_pier_unit),
        ("bus_stop_pole.obj", _gen_bus_stop_pole),
        ("bus_island_station.obj", _gen_bus_island_station),
        ("tree_palm_taipei.obj", _gen_tree_palm_taipei),
        ("tree_camphor_tall.obj", _gen_tree_camphor_tall),
        ("shop_awning_unit.obj", _gen_shop_awning_unit),
        ("storefront_sign_horiz.obj", _gen_storefront_sign_horiz),
        ("postbox_taipei.obj", _gen_postbox_taipei),
        ("park_bench_taipei.obj", _gen_park_bench_taipei),
        ("park_pavilion_unit.obj", _gen_park_pavilion_unit),
        ("street_barrier_rail.obj", _gen_street_barrier_rail),
        ("suv_van_taipei.obj", _gen_suv_van_taipei),
        ("scooter_row_taipei.obj", _gen_scooter_row_taipei),
        ("rooftop_hvac_unit.obj", _gen_rooftop_hvac_unit),
        ("park_lamp_globe.obj", _gen_park_lamp_globe),
        ("civic_police_totem.obj", _gen_civic_police_totem),
        ("civic_fire_bay.obj", _gen_civic_fire_bay),
        ("civic_hospital_sign.obj", _gen_civic_hospital_sign),
        ("civic_school_gate.obj", _gen_civic_school_gate),
        ("civic_elder_care_canopy.obj", _gen_civic_elder_care_canopy),
        ("civic_ambulance_taipei.obj", _gen_civic_ambulance_taipei),
        ("storefront_convenience.obj", _gen_storefront_convenience),
        ("storefront_pharmacy.obj", _gen_storefront_pharmacy),
        ("storefront_bank_fascia.obj", _gen_storefront_bank_fascia),
        ("sign_stop_tw.obj", _gen_sign_stop_tw),
        ("sign_yield_tw.obj", _gen_sign_yield_tw),
        ("sign_speed_50_tw.obj", _gen_sign_speed_50_tw),
        ("sign_no_entry_tw.obj", _gen_sign_no_entry_tw),
        ("sign_oneway_tw.obj", _gen_sign_oneway_tw),
        ("sign_no_parking_tw.obj", _gen_sign_no_parking_tw),
        ("sign_hook_turn_tw.obj", _gen_sign_hook_turn_tw),
        ("sign_warn_ped_tw.obj", _gen_sign_warn_ped_tw),
        ("sign_warn_signal_tw.obj", _gen_sign_warn_signal_tw),
        ("sign_guide_crossing_tw.obj", _gen_sign_guide_crossing_tw),
        ("sign_chevron_hazard_tw.obj", _gen_sign_chevron_hazard_tw),
        ("convex_mirror_tw.obj", _gen_convex_mirror_tw),
        ("signal_controller_box.obj", _gen_signal_controller_box),
        ("delineator_post_tw.obj", _gen_delineator_post_tw),
        ("speed_camera_tw.obj", _gen_speed_camera_tw),
        ("potted_plants_tw.obj", _gen_potted_plants_tw),
        ("storefront_cvs_bluegreen.obj", _gen_storefront_cvs_bluegreen),
        ("storefront_cvs_redwhite.obj", _gen_storefront_cvs_redwhite),
        ("storefront_supermarket.obj", _gen_storefront_supermarket),
        ("storefront_drugstore_coral.obj", _gen_storefront_drugstore_coral),
        ("storefront_cafe_green.obj", _gen_storefront_cafe_green),
        ("storefront_cafe_amber.obj", _gen_storefront_cafe_amber),
        ("storefront_tea_shop.obj", _gen_storefront_tea_shop),
        ("storefront_fastfood.obj", _gen_storefront_fastfood),
        ("storefront_eatery_chain.obj", _gen_storefront_eatery_chain),
        ("storefront_telecom_3c.obj", _gen_storefront_telecom_3c),
        ("fuel_canopy_tw.obj", _gen_fuel_canopy_tw),
        ("underground_parking_entry.obj", _gen_underground_parking_entry),
        ("civic_church_facade.obj", _gen_civic_church_facade),
        ("doorplate_taipei_green.obj", _gen_doorplate_taipei_green),
        ("mall_crown_sign_gold.obj", lambda d: _gen_mall_crown_sign(d, "mall_crown_sign_gold.obj", "mall_sign_crown_gold", "Gigantic gold-trimmed shopping mall crown sign (12x3 m, -Z)")),
        ("mall_crown_sign_red.obj", lambda d: _gen_mall_crown_sign(d, "mall_crown_sign_red.obj", "mall_sign_crown_red", "Gigantic crimson department store crown sign (12x3 m, -Z)")),
        ("mall_vertical_sign_mega.obj", _gen_mall_vertical_sign_mega),
        ("mall_directory_totem.obj", lambda d: _gen_directory_totem(d, "mall_directory_totem.obj", "mall_directory_totem", 0.00725, 0.0032, 0.0285, 0.0014, "prop_concrete", "Backlit shopping mall floor directory monolith (1.45x2.85 m)")),
        ("commercial_directory_board.obj", lambda d: _gen_directory_totem(d, "commercial_directory_board.obj", "commercial_directory_board", 0.00675, 0.0032, 0.0265, 0.0012, "prop_curb_dark", "Commercial tower tenant directory board (1.35x2.65 m)")),
        *[(s.fname, (lambda sp: lambda d: _gen_pylon_pole_sign(d, sp))(s)) for s in _PYLON_SPECS],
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
