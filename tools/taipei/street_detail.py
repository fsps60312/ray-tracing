"""Centimeter-precision 3D streetscape at Xinyi Rd Sec. 4 & Keelung Rd intersection.

Provides an authentic pedestrian eye-level view (1.70 m above the SW sidewalk)
waiting at a red light facing East-Northeast toward Taipei 101:
  - Raised concrete curbs, sidewalks, yellow tactile paving, and bollards
  - Level asphalt intersection + terrain-hugging Xinyi Rd boulevard & median
  - Zebra crosswalks, stop lines, scooter waiting box, lane dividers
  - Taiwanese cantilever traffic lights with glowing emissive RED aspects
    plus far-corner pedestrian red signal
  - Curved street lamps and boulevard street trees framing the avenue
"""

from __future__ import annotations

import math
import pathlib

from .coords import wgs84_to_world_xz
from .geometry import ObjBuilder
from .loaders import TerrainSampler

# Intersection center (real OSM Xinyi Rd Sec. 4 & Keelung Rd Sec. 1/2)
INTER_X = 43.04
INTER_Z = 16.165

# World scale: 1.0 unit = 100 m => 0.01 = 1 m, 0.001 = 10 cm, 0.0001 = 1 cm.
_ROAD_HALF_Z = 0.155       # 15.5 m half-width (31 m wide Xinyi Rd carriageway)
_CROSS_HALF_X = 0.130      # 13.0 m half-width (26 m wide Keelung Rd carriageway)
_SW_DEPTH = 0.100          # 10.0 m sidewalk band on each side
_CURB_H = 0.0020           # 20 cm raised curb
_MARK_LIFT = 0.0004        # 4 cm lift above asphalt to eliminate float32 z-fighting
_SKIRT_DROP = 0.035        # 3.5 m foundation skirt so roads never float above slopes


def _make_terrain_mesh_sampler(
    terrain: TerrainSampler,
    nx: int,
    nz: int,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
):
    """Exact triangle-interpolated height matching _build_terrain() quad split."""
    dx = (x1 - x0) / nx
    dz = (z1 - z0) / nz
    cache: dict[tuple[int, int], float] = {}

    def node_h(ix: int, iz: int) -> float:
        ix = max(0, min(nx, ix))
        iz = max(0, min(nz, iz))
        key = (ix, iz)
        v = cache.get(key)
        if v is None:
            v = terrain.sample_y(x0 + ix * dx, z0 + iz * dz)
            cache[key] = v
        return v

    def sample(x: float, z: float) -> float:
        fx = max(0.0, min(nx - 1e-6, (x - x0) / dx))
        fz = max(0.0, min(nz - 1e-6, (z - z0) / dz))
        ix = int(fx)
        iz = int(fz)
        tx = fx - ix
        tz = fz - iz
        # Quad vertices in _build_terrain: p0=(x0,z1), p1=(x1,z1), p2=(x1,z0), p3=(x0,z0)
        # Split diagonal from p0=(0,1) to p2=(1,0), i.e., tx + tz == 1
        h00 = node_h(ix, iz)
        h10 = node_h(ix + 1, iz)
        h01 = node_h(ix, iz + 1)
        h11 = node_h(ix + 1, iz + 1)
        if tx + tz >= 1.0:
            # Triangle (p0, p1, p2): h01 + (h11-h01)*tx + (h10-h11)*(1-tz)
            return h01 + (h11 - h01) * tx + (h10 - h11) * (1.0 - tz)
        # Triangle (p0, p2, p3): h00 + (h10-h00)*tx + (h01-h00)*tz
        return h00 + (h10 - h00) * tx + (h01 - h00) * tz

    return sample


def _add_slab(
    ob: ObjBuilder,
    mat: str,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
    y_bot: float,
    y_top: float,
    side_mat: str | None = None,
) -> None:
    cx = 0.5 * (x0 + x1)
    cz = 0.5 * (z0 + z1)
    hx = 0.5 * (x1 - x0)
    hz = 0.5 * (z1 - z0)
    if hx <= 1e-6 or hz <= 1e-6 or y_top <= y_bot:
        return
    ob.add_box(side_mat or mat, cx, y_bot, cz, hx, y_top - y_bot, hz, roof_mat=mat, uv_tile_u=0.05, uv_tile_v=0.05)


def _add_flat_quad_top(
    ob: ObjBuilder,
    mat: str,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
    y: float,
) -> None:
    ob.add_quad(
        mat,
        (x0, y, z1),
        (x1, y, z1),
        (x1, y, z0),
        (x0, y, z0),
        (0, 0), (1, 0), (1, 1), (0, 1),
        (0, 1, 0),
    )


def _add_sloped_deck(
    ob: ObjBuilder,
    mat: str,
    side_mat: str,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
    y0_fn,
    y1_fn,
    lift_y: float = 0.0,
) -> None:
    """Build a sloped road/sidewalk quad strip between x0..x1 with vertical side skirts."""
    y0l = y0_fn(x0, z1) + lift_y
    y0r = y1_fn(x1, z1) + lift_y
    y1r = y1_fn(x1, z0) + lift_y
    y1l = y0_fn(x0, z0) + lift_y
    ob.add_quad(
        mat,
        (x0, y0l, z1),
        (x1, y0r, z1),
        (x1, y1r, z0),
        (x0, y1l, z0),
        (0, 0), (1, 0), (1, 1), (0, 1),
        (0, 1, 0),
    )
    b0l = y0l - _SKIRT_DROP
    b0r = y0r - _SKIRT_DROP
    b1r = y1r - _SKIRT_DROP
    b1l = y1l - _SKIRT_DROP
    ob.add_quad(side_mat, (x0, b0l, z1), (x1, b0r, z1), (x1, y0r, z1), (x0, y0l, z1), normal=(0, 0, 1))
    ob.add_quad(side_mat, (x1, b1r, z0), (x0, b1l, z0), (x0, y1l, z0), (x1, y1r, z0), normal=(0, 0, -1))


def _add_sloped_deck_z(
    ob: ObjBuilder,
    mat: str,
    side_mat: str,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
    y_fn,
    lift_y: float = 0.0,
) -> None:
    """Build a sloped road quad strip running along Z with vertical side skirts."""
    y00 = y_fn(x0, z0) + lift_y
    y10 = y_fn(x1, z0) + lift_y
    y11 = y_fn(x1, z1) + lift_y
    y01 = y_fn(x0, z1) + lift_y
    ob.add_quad(
        mat,
        (x0, y01, z1),
        (x1, y11, z1),
        (x1, y10, z0),
        (x0, y00, z0),
        (0, 0), (1, 0), (1, 1), (0, 1),
        (0, 1, 0),
    )
    ob.add_quad(side_mat, (x0, y00 - _SKIRT_DROP, z0), (x0, y01 - _SKIRT_DROP, z1), (x0, y01, z1), (x0, y00, z0), normal=(-1, 0, 0))
    ob.add_quad(side_mat, (x1, y11 - _SKIRT_DROP, z1), (x1, y10 - _SKIRT_DROP, z0), (x1, y10, z0), (x1, y11, z1), normal=(1, 0, 0))


def _add_oct_prism(
    ob: ObjBuilder,
    mat: str,
    cx: float,
    cz: float,
    y0: float,
    y1: float,
    r0: float,
    r1: float,
    segs: int = 8,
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
    ob.add_quad(mat, (cx - r1, y1, cz + r1), (cx + r1, y1, cz + r1), (cx + r1, y1, cz - r1), (cx - r1, y1, cz - r1), normal=(0, 1, 0))


def _add_leaf_ball(
    ob: ObjBuilder,
    mat: str,
    cx: float,
    cy: float,
    cz: float,
    rx: float,
    ry: float,
    rz: float,
    segs: int = 8,
    rings: int = 5,
) -> None:
    for r in range(rings):
        p0 = (r / rings) * math.pi - math.pi * 0.5
        p1 = ((r + 1) / rings) * math.pi - math.pi * 0.5
        cp0, sp0 = math.cos(p0), math.sin(p0)
        cp1, sp1 = math.cos(p1), math.sin(p1)
        for s in range(segs):
            a0 = (s / segs) * 2.0 * math.pi
            a1 = ((s + 1) / segs) * 2.0 * math.pi
            v00 = (cx + rx * cp0 * math.cos(a0), cy + ry * sp0, cz + rz * cp0 * math.sin(a0))
            v10 = (cx + rx * cp0 * math.cos(a1), cy + ry * sp0, cz + rz * cp0 * math.sin(a1))
            v11 = (cx + rx * cp1 * math.cos(a1), cy + ry * sp1, cz + rz * cp1 * math.sin(a1))
            v01 = (cx + rx * cp1 * math.cos(a0), cy + ry * sp1, cz + rz * cp1 * math.sin(a0))
            ob.add_quad(mat, v00, v10, v11, v01)


def _add_street_tree(ob: ObjBuilder, x: float, z: float, y_base: float, scale: float = 1.0) -> None:
    trunk_h = 0.032 * scale
    _add_oct_prism(ob, "taipei_tree_bark", x, z, y_base, y_base + trunk_h, 0.0024 * scale, 0.0015 * scale, segs=6)
    cy = y_base + trunk_h + 0.018 * scale
    _add_leaf_ball(ob, "taipei_tree_leaf", x, cy, z, 0.028 * scale, 0.021 * scale, 0.028 * scale, segs=8, rings=5)
    _add_leaf_ball(ob, "taipei_tree_leaf", x + 0.012 * scale, cy - 0.004 * scale, z + 0.009 * scale, 0.019 * scale, 0.015 * scale, 0.019 * scale, segs=7, rings=4)
    _add_leaf_ball(ob, "taipei_tree_leaf", x - 0.011 * scale, cy + 0.005 * scale, z - 0.010 * scale, 0.018 * scale, 0.014 * scale, 0.018 * scale, segs=7, rings=4)


def _add_street_lamp(ob: ObjBuilder, x: float, z: float, y_base: float, arm_dz: float) -> None:
    pole_h = 0.072  # 7.2 m
    _add_oct_prism(ob, "taipei_pole_metal", x, z, y_base, y_base + pole_h, 0.0014, 0.0009, segs=6)
    z0 = min(z, z + arm_dz)
    z1 = max(z, z + arm_dz)
    _add_slab(ob, "taipei_pole_metal", x - 0.0008, x + 0.0008, z0, z1, y_base + pole_h - 0.0014, y_base + pole_h)
    lz = z + arm_dz
    _add_slab(ob, "taipei_lamp_glow", x - 0.0018, x + 0.0018, lz - 0.0030, lz + 0.0030, y_base + pole_h - 0.0024, y_base + pole_h - 0.0010)


def _add_cantilever_signal(
    ob: ObjBuilder,
    pole_x: float,
    pole_z: float,
    y_base: float,
    arm_end_z: float,
    face_west: bool,
    red_on: bool = True,
) -> None:
    """Taiwanese horizontal 3-aspect traffic signal on a steel cantilever mast arm."""
    pole_h = 0.064  # 6.4 m
    arm_y = y_base + 0.056  # 5.6 m clearance
    _add_oct_prism(ob, "taipei_pole_metal", pole_x, pole_z, y_base, y_base + pole_h, 0.0022, 0.0015, segs=8)
    # Concrete base plinth
    _add_slab(ob, "taipei_curb", pole_x - 0.0032, pole_x + 0.0032, pole_z - 0.0032, pole_z + 0.0032, y_base, y_base + 0.0045)
    # Cantilever mast arm running along Z across the carriageway
    az0 = min(pole_z, arm_end_z)
    az1 = max(pole_z, arm_end_z)
    _add_slab(ob, "taipei_pole_metal", pole_x - 0.0013, pole_x + 0.0013, az0, az1, arm_y - 0.0013, arm_y + 0.0013)
    # Diagonal brace strut near pole
    brace_sign = 1.0 if arm_end_z > pole_z else -1.0
    _add_slab(ob, "taipei_pole_metal", pole_x - 0.0009, pole_x + 0.0009, min(pole_z, pole_z + brace_sign * 0.018), max(pole_z, pole_z + brace_sign * 0.018), arm_y + 0.001, arm_y + 0.0022)

    # Horizontal 3-aspect signal housing near arm tip (1.6 m wide, 0.56 m tall, 0.34 m deep)
    hz = arm_end_z + (-0.010 if arm_end_z > pole_z else 0.010)
    hx = pole_x
    hy = arm_y - 0.0028
    half_z = 0.0082
    half_y = 0.0030
    half_x = 0.0018
    _add_slab(ob, "taipei_signal_body", hx - half_x, hx + half_x, hz - half_z, hz + half_z, hy - half_y, hy + half_y)
    # Thin high-contrast mounting rim
    _add_slab(ob, "taipei_signal_body", hx - half_x * 0.4, hx + half_x * 0.4, hz - half_z - 0.0012, hz + half_z + 0.0012, hy - half_y - 0.0010, hy + half_y + 0.0010)

    # 3 lenses facing West (-X) or East (+X); Taiwanese left lens is RED
    fx = hx - half_x - 0.0004 if face_west else hx + half_x + 0.0004
    visor_x0 = fx - 0.0022 if face_west else fx
    visor_x1 = fx if face_west else fx + 0.0022
    lens_offsets = (-0.0050, 0.0, 0.0050) if face_west else (0.0050, 0.0, -0.0050)
    for idx, dz_off in enumerate(lens_offsets):
        lz = hz + dz_off
        mat = "taipei_signal_red" if (idx == 0 and red_on) else "taipei_signal_off"
        lr = 0.0020
        if face_west:
            ob.add_quad(
                mat,
                (fx, hy - lr, lz - lr),
                (fx, hy - lr, lz + lr),
                (fx, hy + lr, lz + lr),
                (fx, hy + lr, lz - lr),
                normal=(-1, 0, 0),
            )
        else:
            ob.add_quad(
                mat,
                (fx, hy - lr, lz + lr),
                (fx, hy - lr, lz - lr),
                (fx, hy + lr, lz - lr),
                (fx, hy + lr, lz + lr),
                normal=(1, 0, 0),
            )
        # Overhanging sun hood/visor
        _add_slab(ob, "taipei_signal_body", visor_x0, visor_x1, lz - 0.0022, lz + 0.0022, hy + lr, hy + lr + 0.0005)


def _add_pedestrian_signal(
    ob: ObjBuilder,
    pole_x: float,
    pole_z: float,
    y_base: float,
    face_west: bool = True,
) -> None:
    """Taiwanese dual-panel pedestrian countdown/stop signal facing across the crosswalk."""
    pole_h = 0.036  # 3.6 m
    _add_oct_prism(ob, "taipei_pole_metal", pole_x, pole_z, y_base, y_base + pole_h, 0.0012, 0.0010, segs=6)
    hx = pole_x
    hz = pole_z
    # Housing box (height 0.78 m, width 0.38 m, depth 0.28 m)
    _add_slab(ob, "taipei_signal_body", hx - 0.0016, hx + 0.0016, hz - 0.0022, hz + 0.0022, y_base + 0.0285, y_base + 0.0365)
    fx = hx - 0.0020 if face_west else hx + 0.0020
    nx = -1.0 if face_west else 1.0
    # Upper panel: vivid glowing RED stop light
    if face_west:
        ob.add_quad("taipei_signal_red", (fx, y_base + 0.0328, hz - 0.0016), (fx, y_base + 0.0328, hz + 0.0016), (fx, y_base + 0.0358, hz + 0.0016), (fx, y_base + 0.0358, hz - 0.0016), normal=(nx, 0, 0))
        ob.add_quad("taipei_signal_off", (fx, y_base + 0.0292, hz - 0.0016), (fx, y_base + 0.0292, hz + 0.0016), (fx, y_base + 0.0320, hz + 0.0016), (fx, y_base + 0.0320, hz - 0.0016), normal=(nx, 0, 0))
    else:
        ob.add_quad("taipei_signal_red", (fx, y_base + 0.0328, hz + 0.0016), (fx, y_base + 0.0328, hz - 0.0016), (fx, y_base + 0.0358, hz - 0.0016), (fx, y_base + 0.0358, hz + 0.0016), normal=(nx, 0, 0))
        ob.add_quad("taipei_signal_off", (fx, y_base + 0.0292, hz + 0.0016), (fx, y_base + 0.0292, hz - 0.0016), (fx, y_base + 0.0320, hz - 0.0016), (fx, y_base + 0.0320, hz + 0.0016), normal=(nx, 0, 0))


def build_street_detail_obj(
    out_dir: pathlib.Path,
    terrain: TerrainSampler,
    nx: int,
    nz: int,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
) -> tuple[int, str]:
    """Build street_detail.obj and return (triangle_count, pedestrian_cam_arg)."""
    ob = ObjBuilder("taipei_city.mtl", xz_decimals=4, y_decimals=4)
    mesh_y = _make_terrain_mesh_sampler(terrain, nx, nz, x0, x1, z0, z1)

    pad_x0, pad_x1 = INTER_X - 0.36, INTER_X + 0.36  # 72 m along Xinyi Rd
    pad_z0, pad_z1 = INTER_Z - 0.285, INTER_Z + 0.285  # 57 m across Xinyi Rd + sidewalks

    # Find highest terrain vertex inside the intersection pad so nothing ever pokes through
    max_ty = -1e9
    for ix in range(9):
        sx = pad_x0 + (pad_x1 - pad_x0) * (ix / 8.0)
        for iz in range(9):
            sz = pad_z0 + (pad_z1 - pad_z0) * (iz / 8.0)
            max_ty = max(max_ty, mesh_y(sx, sz))
    y_road = max_ty + 0.0100
    y_sw = y_road + _CURB_H
    y_mark = y_road + _MARK_LIFT
    y_bot = y_road - _SKIRT_DROP

    road_z0 = INTER_Z - _ROAD_HALF_Z
    road_z1 = INTER_Z + _ROAD_HALF_Z
    cross_x0 = INTER_X - _CROSS_HALF_X
    cross_x1 = INTER_X + _CROSS_HALF_X

    # 1. Level asphalt intersection pad
    _add_slab(ob, "taipei_asphalt", pad_x0, pad_x1, pad_z0, pad_z1, y_bot, y_road, side_mat="taipei_curb")

    # 2. Xinyi Rd boulevard extensions (East toward Taipei 101 & West) hugging terrain smoothly
    def road_elev_east(x: float, z: float) -> float:
        # Gentle downhill boulevard grade over 2.40 units (240 m) so the avenue, lane markings,
        # median, lamp poles, and full tree trunks stay visible past the far crosswalk.
        blend = max(0.0, min(1.0, (x - pad_x1) / 2.40))
        smooth = blend * blend * (3.0 - 2.0 * blend)
        ter_h = mesh_y(x, z) + 0.0120
        return max(ter_h, y_road * (1.0 - smooth) + ter_h * smooth)

    def road_elev_west(x: float, z: float) -> float:
        blend = max(0.0, min(1.0, (pad_x0 - x) / 0.35))
        return y_road * (1.0 - blend) + (mesh_y(x, z) + 0.0120) * blend

    seg_len = 0.25
    cur_x = pad_x1
    while cur_x < 46.60:
        nxt_x = min(46.60, cur_x + seg_len)
        _add_sloped_deck(ob, "taipei_asphalt", "taipei_curb", cur_x, nxt_x, road_z0, road_z1, road_elev_east, road_elev_east)
        # Sidewalks flanking Xinyi Rd East
        _add_sloped_deck(ob, "taipei_sidewalk", "taipei_curb", cur_x, nxt_x, road_z1, road_z1 + _SW_DEPTH, road_elev_east, road_elev_east, lift_y=_CURB_H)
        _add_sloped_deck(ob, "taipei_sidewalk", "taipei_curb", cur_x, nxt_x, road_z0 - _SW_DEPTH, road_z0, road_elev_east, road_elev_east, lift_y=_CURB_H)
        # Double yellow centerline
        _add_sloped_deck(ob, "taipei_road_yellow", "taipei_road_yellow", cur_x, nxt_x, INTER_Z - 0.0022, INTER_Z - 0.0008, road_elev_east, road_elev_east, lift_y=_MARK_LIFT)
        _add_sloped_deck(ob, "taipei_road_yellow", "taipei_road_yellow", cur_x, nxt_x, INTER_Z + 0.0008, INTER_Z + 0.0022, road_elev_east, road_elev_east, lift_y=_MARK_LIFT)
        # Raised central median island starting after crosswalk
        if cur_x >= cross_x1 + 0.14:
            _add_sloped_deck(ob, "taipei_curb", "taipei_curb", cur_x, nxt_x, INTER_Z - 0.010, INTER_Z + 0.010, road_elev_east, road_elev_east, lift_y=0.0022)
        # Dashed white lane dividers (2 lanes each direction)
        for lane_z in (INTER_Z - 0.052, INTER_Z - 0.103, INTER_Z + 0.052, INTER_Z + 0.103):
            dx0 = cur_x + 0.03
            dx1 = min(nxt_x, cur_x + 0.13)
            if dx1 > dx0:
                _add_sloped_deck(ob, "taipei_road_white", "taipei_road_white", dx0, dx1, lane_z - 0.0008, lane_z + 0.0008, road_elev_east, road_elev_east, lift_y=_MARK_LIFT)
        cur_x = nxt_x

    # West extension
    cur_x = pad_x0 - seg_len
    while cur_x >= 42.20:
        nxt_x = cur_x + seg_len
        _add_sloped_deck(ob, "taipei_asphalt", "taipei_curb", cur_x, nxt_x, road_z0, road_z1, road_elev_west, road_elev_west)
        _add_sloped_deck(ob, "taipei_sidewalk", "taipei_curb", cur_x, nxt_x, road_z1, road_z1 + _SW_DEPTH, road_elev_west, road_elev_west, lift_y=_CURB_H)
        _add_sloped_deck(ob, "taipei_sidewalk", "taipei_curb", cur_x, nxt_x, road_z0 - _SW_DEPTH, road_z0, road_elev_west, road_elev_west, lift_y=_CURB_H)
        cur_x -= seg_len

    # Keelung Rd North & South extensions
    def cross_elev(x: float, z: float) -> float:
        d = max(0.0, pad_z0 - z, z - pad_z1)
        blend = max(0.0, min(1.0, d / 0.30))
        return y_road * (1.0 - blend) + (mesh_y(x, z) + 0.0120) * blend

    _add_sloped_deck_z(ob, "taipei_asphalt", "taipei_curb", cross_x0, cross_x1, 15.45, pad_z0, cross_elev)
    _add_sloped_deck_z(ob, "taipei_asphalt", "taipei_curb", cross_x0, cross_x1, pad_z1, 16.85, cross_elev)

    # 3. Four raised corner sidewalks + curbs around the intersection
    # SW corner (where the pedestrian waits for the red light!)
    _add_slab(ob, "taipei_sidewalk", pad_x0, cross_x0, road_z1, pad_z1, y_bot, y_sw, side_mat="taipei_curb")
    # SE corner (far corner across Keelung Rd holding main cantilever traffic light + pedestrian signal)
    _add_slab(ob, "taipei_sidewalk", cross_x1, pad_x1, road_z1, pad_z1, y_bot, y_sw, side_mat="taipei_curb")
    # NW corner
    _add_slab(ob, "taipei_sidewalk", pad_x0, cross_x0, pad_z0, road_z0, y_bot, y_sw, side_mat="taipei_curb")
    # NE corner
    _add_slab(ob, "taipei_sidewalk", cross_x1, pad_x1, pad_z0, road_z0, y_bot, y_sw, side_mat="taipei_curb")

    # Yellow tactile paving (導盲磚) along the SW waiting edge & curb ramp
    _add_flat_quad_top(ob, "taipei_road_yellow", cross_x0 - 0.010, cross_x0 - 0.004, road_z1 + 0.006, road_z1 + 0.072, y_sw + 0.0003)
    _add_flat_quad_top(ob, "taipei_road_yellow", cross_x0 - 0.095, cross_x0 - 0.010, road_z1 + 0.005, road_z1 + 0.011, y_sw + 0.0003)

    # Curbside steel safety bollards on SW corner
    for bz in (road_z1 + 0.014, road_z1 + 0.042, road_z1 + 0.070):
        _add_oct_prism(ob, "taipei_pole_metal", cross_x0 - 0.005, bz, y_sw, y_sw + 0.0085, 0.0008, 0.0007, segs=6)

    # 4. Crisp white zebra crosswalks (斑馬線)
    # West & East crosswalks across Xinyi Rd (runs N-S across z)
    for cx_base in (cross_x0 - 0.030, cross_x1 + 0.030):
        z_cur = road_z0 + 0.009
        while z_cur < road_z1 - 0.010:
            _add_flat_quad_top(ob, "taipei_road_white", cx_base - 0.020, cx_base + 0.020, z_cur, min(road_z1 - 0.006, z_cur + 0.008), y_mark)
            z_cur += 0.016

    # South & North crosswalks across Keelung Rd (runs E-W across x — directly in front of waiting pedestrian!)
    for cz_base in (road_z1 - 0.024, road_z0 + 0.024):
        x_cur = cross_x0 + 0.008
        while x_cur < cross_x1 - 0.008:
            _add_flat_quad_top(ob, "taipei_road_white", x_cur, min(cross_x1 - 0.006, x_cur + 0.008), cz_base - 0.018, cz_base + 0.018, y_mark)
            x_cur += 0.016

    # Wait-line & Taipei scooter waiting box (機車停等區) on eastbound Xinyi Rd approach
    _add_flat_quad_top(ob, "taipei_road_white", cross_x0 - 0.062, cross_x0 - 0.056, INTER_Z + 0.006, road_z1 - 0.004, y_mark)
    _add_flat_quad_top(ob, "taipei_road_white", cross_x0 - 0.118, cross_x0 - 0.114, INTER_Z + 0.006, road_z1 - 0.004, y_mark)
    _add_flat_quad_top(ob, "taipei_road_white", cross_x0 - 0.118, cross_x0 - 0.056, INTER_Z + 0.006, INTER_Z + 0.010, y_mark)
    _add_flat_quad_top(ob, "taipei_road_white", cross_x0 - 0.118, cross_x0 - 0.056, road_z1 - 0.008, road_z1 - 0.004, y_mark)

    # 5. Taiwanese cantilever traffic lights & glowing RED signals
    # Main far-side SE corner signal spanning north over eastbound Xinyi Rd (facing West at pedestrian!)
    _add_cantilever_signal(
        ob,
        pole_x=cross_x1 + 0.032,
        pole_z=road_z1 + 0.018,
        y_base=y_sw,
        arm_end_z=INTER_Z + 0.036,
        face_west=True,
        red_on=True,
    )
    # Far-side SE corner pedestrian signal directly across the crosswalk facing West!
    _add_pedestrian_signal(
        ob,
        pole_x=cross_x1 + 0.020,
        pole_z=road_z1 + 0.010,
        y_base=y_sw,
        face_west=True,
    )
    # NW corner cantilever signal spanning south over westbound Xinyi Rd
    _add_cantilever_signal(
        ob,
        pole_x=cross_x0 - 0.032,
        pole_z=road_z0 - 0.022,
        y_base=y_sw,
        arm_end_z=INTER_Z - 0.045,
        face_west=False,
        red_on=True,
    )
    # NE corner pedestrian signal facing West
    _add_pedestrian_signal(
        ob,
        pole_x=cross_x1 + 0.020,
        pole_z=road_z0 - 0.010,
        y_base=y_sw,
        face_west=True,
    )

    # 6. Curved Taipei street lamps along both sidewalks of Xinyi Rd
    for lx in (43.46, 43.86, 44.28, 44.72, 45.16, 45.60, 46.06):
        ys = road_elev_east(lx, road_z1 + 0.018) + _CURB_H
        yn = road_elev_east(lx, road_z0 - 0.018) + _CURB_H
        _add_street_lamp(ob, lx, road_z1 + 0.018, ys, arm_dz=-0.020)
        _add_street_lamp(ob, lx, road_z0 - 0.018, yn, arm_dz=0.020)

    # 7. Boulevard street trees along sidewalks (set back from direct sightline to Taipei 101)
    south_tree_xs = (43.54, 43.94, 44.36, 44.80, 45.26, 45.74, 46.20)
    for idx, tx in enumerate(south_tree_xs):
        yt = road_elev_east(tx, road_z1 + 0.056) + _CURB_H
        _add_street_tree(ob, tx, road_z1 + 0.056, yt, scale=0.95 + 0.14 * (idx % 3))

    north_tree_xs = (43.48, 43.88, 44.30, 44.74, 45.20, 45.68, 46.16)
    for idx, tx in enumerate(north_tree_xs):
        yt = road_elev_east(tx, road_z0 - 0.056) + _CURB_H
        _add_street_tree(ob, tx, road_z0 - 0.056, yt, scale=0.92 + 0.15 * ((idx + 1) % 3))

    # Central median trees spaced down the boulevard (starting well past the intersection)
    for mx in (43.82, 44.34, 44.88, 45.44, 46.02):
        ym = road_elev_east(mx, INTER_Z) + 0.0022
        _add_street_tree(ob, mx, INTER_Z, ym, scale=0.82)

    tris = ob.write(
        out_dir / "street_detail.obj",
        "Taipei Xinyi & Keelung pedestrian intersection streetscape (1cm precision)",
    )

    # Compute exact pedestrian eye-level camera (1.70 m above SW sidewalk looking East-Northeast toward Taipei 101)
    eye_x = cross_x0 - 0.078          # 7.8 m back from crosswalk curb on SW sidewalk
    eye_y = y_sw + 0.0170             # exact 1.70 m pedestrian eye height
    eye_z = road_z1 + 0.042           # standing cleanly on the SW sidewalk
    x101, z101 = wgs84_to_world_xz(25.033964, 121.564468)
    dx101 = x101 - eye_x
    dz101 = z101 - eye_z
    # Aim toward Taipei 101 azimuth, slightly right toward Xinyi Rd axis so crosswalk + red signal + tower all frame cleanly
    az = math.atan2(dz101, dx101) * 0.72
    look_pitch_up = math.radians(11.8)  # +11.8 deg upward => shows sidewalk curb + crosswalk + full 101 spire
    fx = math.cos(look_pitch_up) * math.cos(az)
    fy = math.sin(look_pitch_up)
    fz = math.cos(look_pitch_up) * math.sin(az)

    dist = 1.0
    tx = eye_x + fx * dist
    ty = eye_y + fy * dist
    tz = eye_z + fz * dist
    cam_pitch = -math.asin(max(-1.0, min(1.0, fy)))
    cam_yaw = math.atan2(-fx, -fz)
    fov_deg = 65.0
    cam_str = f"{tx:.4f},{ty:.4f},{tz:.4f},{cam_yaw:.4f},{cam_pitch:.4f},{dist:.2f},{fov_deg:.1f}"
    return tris, cam_str
