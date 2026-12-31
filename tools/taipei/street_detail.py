"""Site-specific Xinyi & Keelung roadway + modular .scene prop instancing emitter.

Continuous road/curb/sidewalk/marking slabs go into `street_detail.obj`, while all
repeatable traffic lights, street lamps, crosswalk stripes, tactile tiles, bollards,
bus shelter, utility box, hydrant, trash bin, scooters, trees, and rooftop water
tanks are instanced ONCE from `assets/props/*.obj` via `street_instances.scene`.
"""

from __future__ import annotations

import json
import math
import os
import pathlib

from .coords import meters_to_world, wgs84_to_world_xz
from .geometry import ObjBuilder
from .loaders import TerrainSampler, load_osm_buildings

DEFAULT_STREET_CONFIG = pathlib.Path(__file__).resolve().parent / "street_config.json"


def load_street_config(config_path: pathlib.Path | None = None) -> dict:
    p = config_path or DEFAULT_STREET_CONFIG
    return json.loads(p.read_text(encoding="utf-8"))


# Intersection center defaults (real OSM Xinyi Rd Sec. 4 & Keelung Rd Sec. 1/2)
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
        h00 = node_h(ix, iz)
        h10 = node_h(ix + 1, iz)
        h01 = node_h(ix, iz + 1)
        h11 = node_h(ix + 1, iz + 1)
        if tx + tz >= 1.0:
            return h01 + (h11 - h01) * tx + (h10 - h11) * (1.0 - tz)
        return h00 + (h10 - h00) * tx + (h01 - h00) * tz

    return sample


# World-space UV tile scales (1.0 unit = 100 m)
_UV_ASPHALT = 22.2   # 4.5 m tile
_UV_PAVER = 41.7     # 2.4 m tile (8x8 blocks => 30 cm concrete sidewalk pavers!)
_UV_CURB = 31.2      # 3.2 m tile (80 cm granite curb stones)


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
    top_uv_scale: float = _UV_ASPHALT,
) -> None:
    if x1 <= x0 or z1 <= z0 or y_top <= y_bot:
        return
    sm = side_mat or mat
    s = top_uv_scale
    ob.add_quad(
        mat,
        (x0, y_top, z1), (x1, y_top, z1), (x1, y_top, z0), (x0, y_top, z0),
        (x0 * s, z1 * s), (x1 * s, z1 * s), (x1 * s, z0 * s), (x0 * s, z0 * s),
        (0, 1, 0),
    )
    cs = _UV_CURB
    ob.add_quad(sm, (x0, y_bot, z1), (x1, y_bot, z1), (x1, y_top, z1), (x0, y_top, z1), (x0 * cs, 0), (x1 * cs, 0), (x1 * cs, 1), (x0 * cs, 1), (0, 0, 1))
    ob.add_quad(sm, (x1, y_bot, z0), (x0, y_bot, z0), (x0, y_top, z0), (x1, y_top, z0), (x1 * cs, 0), (x0 * cs, 0), (x0 * cs, 1), (x1 * cs, 1), (0, 0, -1))
    ob.add_quad(sm, (x1, y_bot, z1), (x1, y_bot, z0), (x1, y_top, z0), (x1, y_top, z1), (z1 * cs, 0), (z0 * cs, 0), (z0 * cs, 1), (z1 * cs, 1), (1, 0, 0))
    ob.add_quad(sm, (x0, y_bot, z0), (x0, y_bot, z1), (x0, y_top, z1), (x0, y_top, z0), (z0 * cs, 0), (z1 * cs, 0), (z1 * cs, 1), (z0 * cs, 1), (-1, 0, 0))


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
    uv_scale: float = _UV_ASPHALT,
) -> None:
    y0l = y0_fn(x0, z1) + lift_y
    y0r = y1_fn(x1, z1) + lift_y
    y1r = y1_fn(x1, z0) + lift_y
    y1l = y0_fn(x0, z0) + lift_y
    s = uv_scale
    ob.add_quad(mat, (x0, y0l, z1), (x1, y0r, z1), (x1, y1r, z0), (x0, y1l, z0), (x0 * s, z1 * s), (x1 * s, z1 * s), (x1 * s, z0 * s), (x0 * s, z0 * s), (0, 1, 0))
    cs = _UV_CURB
    ob.add_quad(side_mat, (x0, y0l - _SKIRT_DROP, z1), (x1, y0r - _SKIRT_DROP, z1), (x1, y0r, z1), (x0, y0l, z1), (x0 * cs, 0), (x1 * cs, 0), (x1 * cs, 1), (x0 * cs, 1), (0, 0, 1))
    ob.add_quad(side_mat, (x1, y1r - _SKIRT_DROP, z0), (x0, y1l - _SKIRT_DROP, z0), (x0, y1l, z0), (x1, y1r, z0), (x1 * cs, 0), (x0 * cs, 0), (x0 * cs, 1), (x1 * cs, 1), (0, 0, -1))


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
    uv_scale: float = _UV_ASPHALT,
) -> None:
    y00 = y_fn(x0, z0) + lift_y
    y10 = y_fn(x1, z0) + lift_y
    y11 = y_fn(x1, z1) + lift_y
    y01 = y_fn(x0, z1) + lift_y
    s = uv_scale
    ob.add_quad(mat, (x0, y01, z1), (x1, y11, z1), (x1, y10, z0), (x0, y00, z0), (x0 * s, z1 * s), (x1 * s, z1 * s), (x1 * s, z0 * s), (x0 * s, z0 * s), (0, 1, 0))
    cs = _UV_CURB
    ob.add_quad(side_mat, (x0, y00 - _SKIRT_DROP, z0), (x0, y01 - _SKIRT_DROP, z1), (x0, y01, z1), (x0, y00, z0), (z0 * cs, 0), (z1 * cs, 0), (z1 * cs, 1), (z0 * cs, 1), (-1, 0, 0))
    ob.add_quad(side_mat, (x1, y11 - _SKIRT_DROP, z1), (x1, y10 - _SKIRT_DROP, z0), (x1, y10, z0), (x1, y11, z1), (z1 * cs, 0), (z0 * cs, 0), (z0 * cs, 1), (z1 * cs, 1), (1, 0, 0))


def build_street_detail_obj(
    out_dir: pathlib.Path,
    props_dir: pathlib.Path,
    terrain: TerrainSampler,
    nx: int,
    nz: int,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
    config_path: pathlib.Path | None = None,
) -> tuple[int, int, str]:
    """Build street_detail.obj + street_instances.scene from JSON config.

    Returns (roadway_tri_count, instance_count, pedestrian_cam_arg).
    """
    cfg = load_street_config(config_path)
    ic = cfg["intersection"]
    inter_x = float(ic["x"])
    inter_z = float(ic["z"])
    road_half_z = float(ic["road_half_z"])
    cross_half_x = float(ic["cross_half_x"])
    sw_depth = float(ic["sw_depth"])
    curb_h = float(ic["curb_h"])
    mark_lift = float(ic["mark_lift"])
    skirt_drop = float(ic["skirt_drop"])
    pad_half_x = float(ic["pad_half_x"])
    pad_half_z = float(ic["pad_half_z"])
    east_blend_dist = float(ic["east_blend_dist"])
    east_end_x = float(ic["east_end_x"])
    west_end_x = float(ic["west_end_x"])

    ob = ObjBuilder("taipei_city.mtl", xz_decimals=4, y_decimals=4)
    mesh_y = _make_terrain_mesh_sampler(terrain, nx, nz, x0, x1, z0, z1)

    pad_x0, pad_x1 = inter_x - pad_half_x, inter_x + pad_half_x
    pad_z0, pad_z1 = inter_z - pad_half_z, inter_z + pad_half_z

    max_ty = -1e9
    for ix in range(9):
        sx = pad_x0 + (pad_x1 - pad_x0) * (ix / 8.0)
        for iz in range(9):
            sz = pad_z0 + (pad_z1 - pad_z0) * (iz / 8.0)
            max_ty = max(max_ty, mesh_y(sx, sz))
    y_road = max_ty + 0.0100
    y_sw = y_road + curb_h
    y_mark = y_road + mark_lift
    y_bot = y_road - skirt_drop

    road_z0 = inter_z - road_half_z
    road_z1 = inter_z + road_half_z
    cross_x0 = inter_x - cross_half_x
    cross_x1 = inter_x + cross_half_x

    # 1. Level asphalt intersection pad
    _add_slab(ob, "taipei_asphalt", pad_x0, pad_x1, pad_z0, pad_z1, y_bot, y_road, side_mat="taipei_curb")

    # 2. Xinyi Rd boulevard extensions hugging terrain smoothly (no horizon crest dropoff)
    def road_elev_east(x: float, z: float) -> float:
        blend = max(0.0, min(1.0, (x - pad_x1) / east_blend_dist))
        smooth = blend * blend * (3.0 - 2.0 * blend)
        ter_h = mesh_y(x, z) + 0.0120
        return max(ter_h, y_road * (1.0 - smooth) + ter_h * smooth)

    def road_elev_west(x: float, z: float) -> float:
        blend = max(0.0, min(1.0, (pad_x0 - x) / 0.35))
        return y_road * (1.0 - blend) + (mesh_y(x, z) + 0.0120) * blend

    seg_len = 0.25
    cur_x = pad_x1
    while cur_x < east_end_x:
        nxt_x = min(east_end_x, cur_x + seg_len)
        _add_sloped_deck(ob, "taipei_asphalt", "taipei_curb", cur_x, nxt_x, road_z0, road_z1, road_elev_east, road_elev_east, uv_scale=_UV_ASPHALT)
        _add_sloped_deck(ob, "taipei_sidewalk", "taipei_curb", cur_x, nxt_x, road_z1, road_z1 + sw_depth, road_elev_east, road_elev_east, lift_y=curb_h, uv_scale=_UV_PAVER)
        _add_sloped_deck(ob, "taipei_sidewalk", "taipei_curb", cur_x, nxt_x, road_z0 - sw_depth, road_z0, road_elev_east, road_elev_east, lift_y=curb_h, uv_scale=_UV_PAVER)
        _add_sloped_deck(ob, "taipei_road_yellow", "taipei_road_yellow", cur_x, nxt_x, inter_z - 0.0022, inter_z - 0.0008, road_elev_east, road_elev_east, lift_y=mark_lift)
        _add_sloped_deck(ob, "taipei_road_yellow", "taipei_road_yellow", cur_x, nxt_x, inter_z + 0.0008, inter_z + 0.0022, road_elev_east, road_elev_east, lift_y=mark_lift)
        if cur_x >= cross_x1 + 0.14:
            _add_sloped_deck(ob, "taipei_curb", "taipei_curb", cur_x, nxt_x, inter_z - 0.011, inter_z + 0.011, road_elev_east, road_elev_east, lift_y=0.0022)
        for lane_z in (inter_z - 0.052, inter_z - 0.103, inter_z + 0.052, inter_z + 0.103):
            dx0 = cur_x + 0.03
            dx1 = min(nxt_x, cur_x + 0.13)
            if dx1 > dx0:
                _add_sloped_deck(ob, "taipei_road_white", "taipei_road_white", dx0, dx1, lane_z - 0.0008, lane_z + 0.0008, road_elev_east, road_elev_east, lift_y=mark_lift)
        cur_x = nxt_x

    cur_x = pad_x0 - seg_len
    while cur_x >= west_end_x:
        nxt_x = cur_x + seg_len
        _add_sloped_deck(ob, "taipei_asphalt", "taipei_curb", cur_x, nxt_x, road_z0, road_z1, road_elev_west, road_elev_west, uv_scale=_UV_ASPHALT)
        _add_sloped_deck(ob, "taipei_sidewalk", "taipei_curb", cur_x, nxt_x, road_z1, road_z1 + sw_depth, road_elev_west, road_elev_west, lift_y=curb_h, uv_scale=_UV_PAVER)
        _add_sloped_deck(ob, "taipei_sidewalk", "taipei_curb", cur_x, nxt_x, road_z0 - sw_depth, road_z0, road_elev_west, road_elev_west, lift_y=curb_h, uv_scale=_UV_PAVER)
        cur_x -= seg_len

    def cross_elev(x: float, z: float) -> float:
        d = max(0.0, pad_z0 - z, z - pad_z1)
        blend = max(0.0, min(1.0, d / 0.30))
        return y_road * (1.0 - blend) + (mesh_y(x, z) + 0.0120) * blend

    _add_sloped_deck_z(ob, "taipei_asphalt", "taipei_curb", cross_x0, cross_x1, 14.80, pad_z0, cross_elev)
    _add_sloped_deck_z(ob, "taipei_asphalt", "taipei_curb", cross_x0, cross_x1, pad_z1, 17.40, cross_elev)

    # 3. Four raised corner sidewalk slabs (tiled concrete pavers)
    _add_slab(ob, "taipei_sidewalk", pad_x0, cross_x0, road_z1, pad_z1, y_bot, y_sw, side_mat="taipei_curb", top_uv_scale=_UV_PAVER)
    _add_slab(ob, "taipei_sidewalk", cross_x1, pad_x1, road_z1, pad_z1, y_bot, y_sw, side_mat="taipei_curb", top_uv_scale=_UV_PAVER)
    _add_slab(ob, "taipei_sidewalk", pad_x0, cross_x0, pad_z0, road_z0, y_bot, y_sw, side_mat="taipei_curb", top_uv_scale=_UV_PAVER)
    _add_slab(ob, "taipei_sidewalk", cross_x1, pad_x1, pad_z0, road_z0, y_bot, y_sw, side_mat="taipei_curb", top_uv_scale=_UV_PAVER)

    # 3b. Taiwanese emerald-green crosswalk backing strips (綠底行穿線) & red no-parking curb stripes (紅線)
    y_green = y_road + mark_lift * 0.45
    _add_flat_quad_top(ob, "taipei_road_green", cross_x0 + 0.004, cross_x1 - 0.004, road_z1 - 0.044, road_z1 - 0.004, y_green)
    _add_flat_quad_top(ob, "taipei_road_green", cross_x0 + 0.004, cross_x1 - 0.004, road_z0 + 0.004, road_z0 + 0.044, y_green)
    _add_flat_quad_top(ob, "taipei_road_green", cross_x0 - 0.050, cross_x0 - 0.010, road_z0 + 0.004, road_z1 - 0.004, y_green)
    _add_flat_quad_top(ob, "taipei_road_green", cross_x1 + 0.010, cross_x1 + 0.050, road_z0 + 0.004, road_z1 - 0.004, y_green)
    # Red no-parking curb lines (紅線) along SW & SE intersection corners
    _add_flat_quad_top(ob, "taipei_curb_red", pad_x0, cross_x0 - 0.001, road_z1 - 0.0022, road_z1 - 0.0002, y_mark)
    _add_flat_quad_top(ob, "taipei_curb_red", cross_x1 + 0.001, pad_x1, road_z1 - 0.0022, road_z1 - 0.0002, y_mark)
    _add_flat_quad_top(ob, "taipei_curb_red", cross_x0 + 0.0002, cross_x0 + 0.0022, road_z1, pad_z1, y_mark)
    _add_flat_quad_top(ob, "taipei_curb_red", cross_x1 - 0.0022, cross_x1 - 0.0002, road_z1, pad_z1, y_mark)

    # 4. Eastbound stop line & scooter waiting box outline (機車停等區)
    _add_flat_quad_top(ob, "taipei_road_white", cross_x0 - 0.062, cross_x0 - 0.056, inter_z + 0.006, road_z1 - 0.004, y_mark)
    _add_flat_quad_top(ob, "taipei_road_white", cross_x0 - 0.118, cross_x0 - 0.114, inter_z + 0.006, road_z1 - 0.004, y_mark)
    _add_flat_quad_top(ob, "taipei_road_white", cross_x0 - 0.118, cross_x0 - 0.056, inter_z + 0.006, inter_z + 0.010, y_mark)
    _add_flat_quad_top(ob, "taipei_road_white", cross_x0 - 0.118, cross_x0 - 0.056, road_z1 - 0.008, road_z1 - 0.004, y_mark)

    # Subtle 3D concrete floodwall levee berm along south embankment near Dazhi Bridge
    _add_slab(ob, "taipei_curb", 26.2, 36.2, -28.02, -27.94, 0.0, 0.195, side_mat="taipei_curb", top_uv_scale=_UV_CURB)

    tris = ob.write(
        out_dir / "street_detail.obj",
        "Taipei Xinyi & Keelung site-specific roadway/sidewalk slabs (props instanced via street_instances.scene)",
    )

    # ------------------------------------------------------------------
    # Emit modular reusable prop instances -> street_instances.scene
    # ------------------------------------------------------------------
    props_rel = os.path.relpath(props_dir, out_dir).replace("\\", "/")
    lines: list[str] = [
        "# Modular instanced street props & composable sub-units for Xinyi & Keelung intersection.",
        "# Every assets/props/*.obj file is saved ONCE on disk and parsed once by ObjAssetCache.",
        "",
    ]
    inst_count = 0

    def place(
        obj_name: str,
        x: float,
        y: float,
        z: float,
        rot_y: float = 0.0,
        scale: tuple[float, float, float] | float = 1.0,
        extra: str = "",
    ) -> None:
        nonlocal inst_count
        if isinstance(scale, (int, float)):
            sx = sy = sz = float(scale)
        else:
            sx, sy, sz = scale
        parts = [f"mesh {props_rel}/{obj_name} pos {x:.4f} {y:.4f} {z:.4f}"]
        if abs(rot_y) > 1e-4:
            parts.append(f"rot 0 {rot_y:.1f} 0")
        if abs(sx - 1.0) > 1e-4 or abs(sy - 1.0) > 1e-4 or abs(sz - 1.0) > 1e-4:
            parts.append(f"scale {sx:.3f} {sy:.3f} {sz:.3f}")
        if extra:
            parts.append(extra)
        lines.append(" ".join(parts))
        inst_count += 1

    # --- A. Tactile paving modules (導盲磚) on SW & SE corners ---
    lines.append("# Tactile paving units (SW waiting edge & SE corner)")
    for tz in (road_z1 + 0.018, road_z1 + 0.038, road_z1 + 0.058):
        place("tactile_tile_unit.obj", cross_x0 - 0.007, y_sw, tz, rot_y=0.0)
    for tx in (cross_x0 - 0.020, cross_x0 - 0.040, cross_x0 - 0.060, cross_x0 - 0.080):
        place("tactile_tile_unit.obj", tx, y_sw, road_z1 + 0.007, rot_y=90.0)
    for tz in (road_z1 + 0.018, road_z1 + 0.038):
        place("tactile_tile_unit.obj", cross_x1 + 0.007, y_sw, tz, rot_y=0.0)
    lines.append("")

    # --- B. Brushed stainless safety bollards with reflective bands ---
    lines.append("# Corner stainless steel bollards")
    for bz in (road_z1 + 0.014, road_z1 + 0.038, road_z1 + 0.062, road_z1 + 0.086):
        place("bollard_post.obj", cross_x0 - 0.006, y_sw, bz)
    for bx in (cross_x0 - 0.022, cross_x0 - 0.048, cross_x0 - 0.074):
        place("bollard_post.obj", bx, y_sw, road_z1 + 0.006)
    for bz in (road_z1 + 0.014, road_z1 + 0.040, road_z1 + 0.066):
        place("bollard_post.obj", cross_x1 + 0.006, y_sw, bz)
    lines.append("")

    # --- C. Beveled white zebra crosswalk stripes (斑馬線) ---
    lines.append("# Zebra crosswalk stripes (all 4 crosswalks)")
    for cx_base in (cross_x0 - 0.030, cross_x1 + 0.030):
        z_cur = road_z0 + 0.012
        while z_cur < road_z1 - 0.008:
            place("zebra_stripe_unit.obj", cx_base, y_road, z_cur, rot_y=0.0)
            z_cur += 0.0155
    for cz_base in (road_z1 - 0.024, road_z0 + 0.024):
        x_cur = cross_x0 + 0.012
        while x_cur < cross_x1 - 0.008:
            place("zebra_stripe_unit.obj", x_cur, y_road, cz_base, rot_y=90.0)
            x_cur += 0.0155
    lines.append("")

    # --- D. Composed Taiwanese cantilever traffic signals (mast + plinth + housing + 3x single lens + street sign) ---
    def place_traffic_assembly(pole_x: float, pole_z: float, rot_y: float, arm_offset_z: float, sign_offset_z: float) -> None:
        place("pole_base_plinth.obj", pole_x, y_sw, pole_z, rot_y=rot_y)
        place("traffic_mast_cantilever.obj", pole_x, y_sw, pole_z, rot_y=rot_y)
        s = 1.0 if abs(rot_y) < 1e-3 else -1.0  # rot_y=0 => arm goes -Z; rot_y=180 => arm goes +Z
        hx = pole_x
        hy = y_sw + 0.0528
        hz = pole_z - s * arm_offset_z
        place("traffic_signal_housing_3.obj", hx, hy, hz, rot_y=rot_y)
        # 3 reusable signal_lens.obj discs (left lens overridden to vivid emissive RED!)
        face_off = -s * 0.0021
        for idx, l_dz in enumerate((-0.0048, 0.0, 0.0048)):
            lz = hz + s * l_dz
            extra = "mat emissive albedo 1.0 0.04 0.02 emission 12.0" if idx == 0 else ""
            place("signal_lens.obj", hx + face_off, hy, lz, rot_y=rot_y, extra=extra)
        # Emerald-green street-name sign blade mounted closer to the pole on the same arm
        place("street_sign_blade.obj", hx, y_sw + 0.0532, pole_z - s * sign_offset_z, rot_y=rot_y)

    lines.append("# SE corner main cantilever traffic signal (facing West toward waiting pedestrian)")
    place_traffic_assembly(cross_x1 + 0.032, road_z1 + 0.018, rot_y=0.0, arm_offset_z=0.064, sign_offset_z=0.030)
    lines.append("# NW corner opposite cantilever traffic signal (facing East)")
    place_traffic_assembly(cross_x0 - 0.032, road_z0 - 0.022, rot_y=180.0, arm_offset_z=0.064, sign_offset_z=0.030)
    lines.append("")

    # --- E. Pedestrian countdown/stop signal posts ---
    lines.append("# Pedestrian red signal posts")
    place("pedestrian_signal_post.obj", cross_x1 + 0.018, y_sw, road_z1 + 0.010, rot_y=0.0)
    place("pedestrian_signal_post.obj", cross_x1 + 0.018, y_sw, road_z0 - 0.010, rot_y=0.0)
    lines.append("")

    # --- F. Composed arterial street lamps (single-arm sidewalk & double-arm central median sharing pole + plinth + arm!) ---
    lines.append("# Sidewalk single-arm street lamps (shared plinth + pole + curved arm)")
    for lx in cfg["boulevard_lamps_x"]:
        ys = road_elev_east(lx, road_z1 + 0.018) + curb_h
        yn = road_elev_east(lx, road_z0 - 0.018) + curb_h
        place("pole_base_plinth.obj", lx, ys, road_z1 + 0.018, scale=0.82)
        place("street_lamp_pole.obj", lx, ys, road_z1 + 0.018)
        place("street_lamp_arm.obj", lx, ys + 0.0695, road_z1 + 0.018, rot_y=0.0)

        place("pole_base_plinth.obj", lx, yn, road_z0 - 0.018, scale=0.82)
        place("street_lamp_pole.obj", lx, yn, road_z0 - 0.018)
        place("street_lamp_arm.obj", lx, yn + 0.0695, road_z0 - 0.018, rot_y=180.0)

    lines.append("# Central median double-arm street lamps (2x street_lamp_arm on ONE pole)")
    for mx in cfg["median_lamps_x"]:
        ym = road_elev_east(mx, inter_z) + 0.0022
        place("pole_base_plinth.obj", mx, ym, inter_z, scale=0.78)
        place("street_lamp_pole.obj", mx, ym, inter_z)
        place("street_lamp_arm.obj", mx, ym + 0.0695, inter_z, rot_y=0.0)
        place("street_lamp_arm.obj", mx, ym + 0.0695, inter_z, rot_y=180.0)
    lines.append("")

    # --- G. Realistic Taipei sidewalk props & commuter scooters ---
    lines.append("# Sidewalk props (hydrant, utility cabinet, recycling bins, bus shelter)")
    place("hydrant_taipei.obj", cross_x1 + 0.026, y_sw, road_z1 + 0.028, rot_y=-90.0)
    place("trash_bin_taipei.obj", cross_x1 + 0.044, y_sw, road_z1 + 0.026, rot_y=0.0)
    place("utility_box_taipei.obj", cross_x1 + 0.072, y_sw, road_z1 + 0.032, rot_y=0.0)
    place("hydrant_taipei.obj", cross_x0 - 0.018, y_sw, road_z1 + 0.018, rot_y=90.0)
    place("trash_bin_taipei.obj", cross_x0 - 0.044, y_sw, road_z1 + 0.024, rot_y=0.0)

    for bs in cfg["bus_shelters"]:
        bx = float(bs["x"])
        base_z = road_z1 if bs["side"] == "south" else road_z0
        bz = base_z + float(bs["z_offset"])
        place("bus_shelter_unit.obj", bx, road_elev_east(bx, bz) + curb_h, bz, rot_y=float(bs["rot_y"]))

    lines.append("# Taipei commuter scooters (waiting near intersection & parked on sidewalk bay)")
    for sc in cfg["scooters"]:
        if sc["kind"] == "road":
            place(
                "scooter_taipei.obj",
                cross_x0 + float(sc["dx_from_cross_x0"]),
                y_road,
                road_z1 + float(sc["dz_from_road_z1"]),
                rot_y=float(sc["rot_y"]),
            )
        else:
            place(
                "scooter_taipei.obj",
                float(sc["x"]),
                y_sw,
                road_z1 + float(sc["dz_from_road_z1"]),
                rot_y=float(sc["rot_y"]),
            )
    lines.append("")

    # --- H. Composed boulevard trees (1 trunk + 3 rotated/scaled canopy clusters per tree!) ---
    def place_tree(tx: float, ty: float, tz: float, scale: float, seed: int) -> None:
        yaw0 = (seed * 53) % 360
        place("tree_trunk_unit.obj", tx, ty, tz, rot_y=float(yaw0), scale=scale)
        offsets = (
            (0.0, 0.030 * scale, 0.0, 1.05 * scale, yaw0),
            (0.011 * scale, 0.034 * scale, 0.006 * scale, 0.80 * scale, (yaw0 + 115) % 360),
            (-0.010 * scale, 0.032 * scale, -0.007 * scale, 0.78 * scale, (yaw0 + 230) % 360),
        )
        for ox, oy, oz, cs, cyaw in offsets:
            place("tree_canopy_unit.obj", tx + ox, ty + oy, tz + oz, rot_y=float(cyaw), scale=cs)

    lines.append("# Composed boulevard street trees (trunk + 3x canopy clusters)")
    for idx, tx in enumerate(cfg["south_trees_x"]):
        yt = road_elev_east(tx, road_z1 + 0.056) + curb_h
        place_tree(tx, yt, road_z1 + 0.056, 0.96 + 0.12 * (idx % 3), idx + 1)

    for idx, tx in enumerate(cfg["north_trees_x"]):
        yt = road_elev_east(tx, road_z0 - 0.056) + curb_h
        place_tree(tx, yt, road_z0 - 0.056, 0.94 + 0.14 * ((idx + 1) % 3), idx + 20)

    for idx, mx in enumerate(cfg["median_trees_x"]):
        ym = road_elev_east(mx, inter_z) + 0.0022
        place_tree(mx, ym, inter_z, 0.80, idx + 40)

    lines.append("# Central median granite planter shrub hedges")
    for hx in cfg.get("median_hedges_x", []):
        yh = road_elev_east(hx, inter_z) + 0.0022
        place("planter_hedge_unit.obj", hx, yh, inter_z, rot_y=0.0)
    lines.append("")

    # --- H2. Iconic Taipei vehicles (yellow taxis, commuter sedan, city bus) ---
    def elev_by_mode(x: float, z: float, mode: str) -> float:
        if mode == "east":
            return road_elev_east(x, z)
        if mode == "sw":
            return y_sw
        return y_road

    lines.append("# Taipei street traffic (yellow taxis, silver sedan, low-floor city bus)")
    for v in cfg.get("vehicles", []):
        vx, vz = float(v["x"]), float(v["z"])
        place(v["obj"], vx, elev_by_mode(vx, vz, v.get("mode", "road")), vz, rot_y=float(v.get("rot_y", 0.0)))
    lines.append("")

    lines.append("# Overhead arterial directional road gantries & MRT entrance canopies")
    for og in cfg.get("overhead_gantries", []):
        gx, gz = float(og["x"]), float(og["z"])
        place("overhead_gantry_sign.obj", gx, elev_by_mode(gx, gz, og.get("mode", "east")), gz, rot_y=float(og.get("rot_y", 0.0)))
    for mr in cfg.get("mrt_entrances", []):
        mx = float(mr["x"])
        mz = (road_z1 if mr["side"] == "south" else road_z0) + float(mr["z_offset"])
        my = y_sw if mx <= pad_x1 else (road_elev_east(mx, mz) + curb_h)
        place("mrt_entrance_canopy.obj", mx, my, mz, rot_y=float(mr.get("rot_y", 0.0)))
    lines.append("")

    # --- H3. YouBike 2.0 stations, qilou arcades, vertical backlit signs & road details ---
    lines.append("# Taipei YouBike 2.0 bike-share docks")
    for yb in cfg.get("youbike_stations", []):
        yx = float(yb["x"])
        yz = (road_z1 if yb["side"] == "south" else road_z0) + float(yb["z_offset"])
        yy = y_sw if yx <= pad_x1 else (road_elev_east(yx, yz) + curb_h)
        place("youbike_rack_unit.obj", yx, yy, yz, rot_y=float(yb.get("rot_y", 0.0)))

    lines.append("# Taipei qilou (騎樓) ground-floor arcades")
    for qa in cfg.get("qilou_arcades", []):
        qx = float(qa["x"])
        qz = (road_z1 if qa["side"] == "south" else road_z0) + float(qa["z_offset"])
        qy = y_sw if qa.get("mode") == "sw" else (road_elev_east(qx, qz) + curb_h)
        place("shopfront_arcade_unit.obj", qx, qy, qz, rot_y=float(qa.get("rot_y", 0.0)))

    lines.append("# Taiwanese vertical projecting backlit signs (直式招牌) + steel frames")
    for sg in cfg.get("vertical_signs", []):
        sx = float(sg["x"])
        sz = (road_z1 if sg["side"] == "south" else road_z0) + float(sg["z_offset"])
        base_y = y_sw if sx <= pad_x1 else (road_elev_east(sx, sz) + curb_h)
        sy = base_y + float(sg["y_off"])
        ry = float(sg.get("rot_y", 0.0))
        alb = sg.get("albedo", [0.95, 0.20, 0.16])
        em = float(sg.get("emission", 1.65))
        extra = f"mat emissive albedo {alb[0]:.2f} {alb[1]:.2f} {alb[2]:.2f} emission {em:.2f}"
        place("vertical_sign_frame.obj", sx, sy, sz, rot_y=ry)
        place("vertical_sign_unit.obj", sx, sy, sz, rot_y=ry, extra=extra)

    lines.append("# Lane direction arrows, roadside storm-drain grates, and manhole covers")
    for la in cfg.get("lane_arrows", []):
        ax, az = float(la["x"]), float(la["z"])
        place("lane_arrow_unit.obj", ax, elev_by_mode(ax, az, la.get("mode", "road")), az, rot_y=float(la.get("rot_y", 0.0)))
    for dg in cfg.get("drain_grates", []):
        place("drain_grate_unit.obj", float(dg["x"]), y_road, float(dg["z"]), rot_y=float(dg.get("rot_y", 0.0)))
    for mh in cfg.get("manhole_covers", []):
        place("manhole_cover_unit.obj", float(mh["x"]), y_road, float(mh["z"]))
    lines.append("")

    # --- I. Rooftop stainless water tanks (白鐵水塔) on real nearby low-rise rooftops ---
    lines.append("# Iconic Taipei stainless rooftop water tanks (白鐵水塔)")
    wb = cfg["water_tank_bounds"]
    osm_dir = props_dir.parent.parent / "data" / "taipei" / "osm"
    tank_roofs: list[tuple[float, float, float]] = []
    for slug in ("xinyi", "daan"):
        p_sum = osm_dir / f"{slug}_summary.json"
        if not p_sum.exists():
            continue
        for b in load_osm_buildings(p_sum, 18.0):
            bx, bz = b.center_xz
            if not (wb["x_min"] <= bx <= wb["x_max"] and wb["z_min"] <= bz <= wb["z_max"] and wb["h_min_m"] <= b.height_m <= wb["h_max_m"]):
                continue
            if any(math.hypot(bx - tx, bz - tz) < wb["min_spacing"] for tx, tz, _ in tank_roofs):
                continue
            tank_roofs.append((bx, bz, terrain.sample_y(bx, bz) + meters_to_world(b.height_m)))
            if len(tank_roofs) >= wb["max_roofs"]:
                break
        if len(tank_roofs) >= wb["max_roofs"]:
            break
    for idx, (rx, rz, ry) in enumerate(tank_roofs):
        place("rooftop_water_tank.obj", rx - 0.012, ry, rz - 0.008, rot_y=float((idx * 45) % 360))
        place("rooftop_water_tank.obj", rx + 0.012, ry, rz + 0.008, rot_y=float((idx * 45 + 120) % 360), scale=0.88)
    lines.append("")

    # --- I2. Hero-zone 3D facade relief (balconies & split-AC units on street-facing walls) ---
    lines.append("# Hero-zone 3D building facade relief (balcony slabs + split-AC condensers)")
    hero_faces_added = 0
    for slug in ("xinyi", "daan"):
        p_sum = osm_dir / f"{slug}_summary.json"
        if not p_sum.exists():
            continue
        for b in load_osm_buildings(p_sum, 18.0):
            if hero_faces_added >= 10:
                break
            bx, bz = b.center_xz
            if not (42.85 <= bx <= 44.30 and 15.70 <= bz <= 16.65 and b.height_m >= 12.0):
                continue
            pts = b.poly_xz
            best_edge = None
            best_dist = 1e9
            for ei in range(len(pts)):
                ax, az = pts[ei]
                cx, cz = pts[(ei + 1) % len(pts)]
                ex, ez = cx - ax, cz - az
                elen = math.hypot(ex, ez)
                if elen < 0.045:
                    continue
                mx, mz = 0.5 * (ax + cx), 0.5 * (az + cz)
                # Keep edge closest to Xinyi Rd centerline (inter_z)
                d = abs(mz - inter_z)
                if 0.19 <= d <= 0.36 and d < best_dist:
                    best_dist = d
                    best_edge = (ax, az, cx, cz, mx, mz, ex, ez, elen)
            if not best_edge:
                continue
            ax, az, cx, cz, mx, mz, ex, ez, elen = best_edge
            # Outward normal pointing toward inter_z
            nx, nz = -ez / elen, ex / elen
            if nx * 0.0 + nz * (inter_z - mz) < 0.0:
                nx, nz = -nx, -nz
            # Prop front is local -Z; rotate so local -Z maps to (nx, nz): (-sin(ry), -cos(ry)) = (nx, nz)
            rot_y = math.degrees(math.atan2(-nx, -nz))
            by0 = terrain.sample_y(bx, bz)
            max_fl = min(6, max(2, int(b.height_m // 3.4) - 1))
            n_cols = min(3, max(1, int(elen / 0.055)))
            for fl in range(2, max_fl + 1):
                fy = by0 + meters_to_world(fl * 3.4)
                for ci in range(n_cols):
                    ft = (ci + 0.5) / n_cols
                    px = ax + ex * (0.18 + 0.64 * ft) + nx * 0.002
                    pz = az + ez * (0.18 + 0.64 * ft) + nz * 0.002
                    if (fl + ci) % 2 == 0:
                        place("balcony_bay_unit.obj", px, fy, pz, rot_y=rot_y)
                    place("ac_unit_taipei.obj", px + (ex / elen) * 0.012, fy + 0.004, pz + (ez / elen) * 0.012, rot_y=rot_y)
            hero_faces_added += 1
    lines.append("")

    # --- J. Dazhi Bridge Keelung River promenade (reuses exact same assets/props/ units!) ---
    lines.append("# Keelung River embankment promenade & park trees near Dazhi Bridge (cross-district reuse)")
    dp = cfg["dazhi_promenade"]
    for idx, px in enumerate(dp["xs"]):
        pz = float(dp["z"])
        py = max(terrain.sample_y(px, pz), float(dp["min_terrain_y"])) + float(dp["y_lift"])
        place("pole_base_plinth.obj", px, py, pz, scale=0.80)
        place("street_lamp_pole.obj", px, py, pz)
        place("street_lamp_arm.obj", px, py + 0.0695, pz, rot_y=0.0)
        place("bollard_post.obj", px + 0.04, py, pz - 0.03)
        place("bollard_post.obj", px - 0.04, py, pz - 0.03)
    # Lush riverside park tree clusters along visible south & north Keelung River banks (east/west of Dazhi Bridge)
    for idx, tx in enumerate((26.8, 27.6, 28.5, 29.8, 30.7, 31.6, 32.6, 33.4, 34.4, 35.3)):
        ty = max(terrain.sample_y(tx, -27.55), 0.14) + 0.012
        place_tree(tx, ty, -27.55, 1.15 + 0.18 * (idx % 3), idx + 80)
        if idx % 2 == 0:
            place_tree(tx + 0.35, ty, -27.05, 1.05, idx + 110)
    # Foreground riverside park rows framing Dazhi Bridge from Dajia Riverside viewpoint
    for idx, (tx, tz) in enumerate((
        (30.4, -31.8), (31.3, -31.5), (32.2, -31.4), (33.0, -31.7),
        (29.8, -32.2), (30.8, -32.4), (32.6, -32.3),
        (30.6, -28.4), (31.8, -28.3), (32.9, -28.5),
    )):
        ty = max(terrain.sample_y(tx, tz), 0.14) + 0.010
        place_tree(tx, ty, tz, 1.55 + 0.25 * (idx % 3), idx + 160)
    for idx, tx in enumerate((26.5, 27.8, 29.1, 31.2, 32.5, 33.8, 35.0)):
        ty = max(terrain.sample_y(tx, -33.60), 0.14) + 0.012
        place_tree(tx, ty, -33.60, 1.18 + 0.15 * (idx % 2), idx + 140)
    lines.append("")

    (out_dir / "street_instances.scene").write_text("\n".join(lines) + "\n", encoding="utf-8")

    # Compute exact pedestrian eye-level camera (1.70 m above SW sidewalk looking East-Northeast toward Taipei 101)
    pc = cfg["pedestrian_camera"]
    eye_x = cross_x0 - float(pc["eye_back_x"])
    eye_y = y_sw + float(pc["eye_height"])
    eye_z = road_z1 + float(pc["eye_sidewalk_z"])
    x101, z101 = wgs84_to_world_xz(25.033964, 121.564468)
    dx101 = x101 - eye_x
    dz101 = z101 - eye_z
    az = math.atan2(dz101, dx101) * float(pc["az_blend"])
    look_pitch_up = math.radians(float(pc["look_pitch_deg"]))
    fx = math.cos(look_pitch_up) * math.cos(az)
    fy = math.sin(look_pitch_up)
    fz = math.cos(look_pitch_up) * math.sin(az)

    dist = 1.0
    tx = eye_x + fx * dist
    ty = eye_y + fy * dist
    tz = eye_z + fz * dist
    cam_pitch = -math.asin(max(-1.0, min(1.0, fy)))
    cam_yaw = math.atan2(-fx, -fz)
    fov_deg = float(pc["fov_deg"])
    cam_str = f"{tx:.4f},{ty:.4f},{tz:.4f},{cam_yaw:.4f},{cam_pitch:.4f},{dist:.2f},{fov_deg:.1f}"
    return tris, inst_count, cam_str
