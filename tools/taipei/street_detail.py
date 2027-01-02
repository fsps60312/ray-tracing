"""100% generic city-wide Taiwanese street prop & facade populator (2-level TLAS/BLAS instancing).

Populates EVERY upgraded intersection and EVERY arterial road across all 12 districts
with the exact same reusable assets/props/*.obj units & composite assemblies via
`instance` directives — ZERO focus_intersections and ZERO hardcoded prop coordinates!
"""

from __future__ import annotations

import json
import math
import os
import pathlib

from .concave_planes import (
    BuildingConcavePlan,
    ConcaveAttachmentPlane,
    DockKey,
    building_dock_key,
    canonicalize_building_poly_xz,
)
from .coords import meters_to_world, wgs84_to_world_xz
from .elevated_structures import has_3d_sidewalk
from .geometry import ObjBuilder, point_in_poly_2d, signed_area_2d
from .loaders import BuildingFootprint, MAJOR_RIVER_CHANNELS, RoadWay, TerrainSampler, TransitNode, UnderpassPortal
from .road_network import (
    APRON_LIFT,
    CLS_LIFT,
    CURB_H,
    Intersection,
    IntersectionApron,
    ROAD_LIFT,
    UV_CURB,
    find_nearest_intersection,
)

DEFAULT_STREET_CONFIG = pathlib.Path(__file__).resolve().parent / "street_config.json"


def load_street_config(config_path: pathlib.Path | None = None) -> dict:
    p = config_path or DEFAULT_STREET_CONFIG
    return json.loads(p.read_text(encoding="utf-8"))


# Right-handed rotation helpers matching src/io/obj_loader.cpp (R = Ry):
#   local +X -> ( cos(ry), -sin(ry))
#   local -X -> (-cos(ry),  sin(ry))
#   local -Z -> (-sin(ry), -cos(ry))
#   local +Z -> ( sin(ry),  cos(ry))
def _rot_pos_x(dx: float, dz: float) -> float:
    return math.degrees(math.atan2(-dz, dx))


def _rot_neg_z(dx: float, dz: float) -> float:
    return math.degrees(math.atan2(-dx, -dz))


def _make_terrain_mesh_sampler(
    terrain: TerrainSampler,
    nx: int,
    nz: int,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
):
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


def _point_in_poly_2d(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    return point_in_poly_2d(px, pz, poly)


def _build_slab_box(ob: ObjBuilder, mat: str, x0: float, x1: float, z0: float, z1: float, y_bot: float, y_top: float) -> None:
    if x1 <= x0 or z1 <= z0 or y_top <= y_bot:
        return
    s = UV_CURB
    ob.add_quad(mat, (x0, y_top, z1), (x1, y_top, z1), (x1, y_top, z0), (x0, y_top, z0), (x0 * s, z1 * s), (x1 * s, z1 * s), (x1 * s, z0 * s), (x0 * s, z0 * s), (0, 1, 0))
    ob.add_quad(mat, (x0, y_bot, z1), (x1, y_bot, z1), (x1, y_top, z1), (x0, y_top, z1), (x0 * s, 0), (x1 * s, 0), (x1 * s, 1), (x0 * s, 1), (0, 0, 1))
    ob.add_quad(mat, (x1, y_bot, z0), (x0, y_bot, z0), (x0, y_top, z0), (x1, y_top, z0), (x1 * s, 0), (x0 * s, 0), (x0 * s, 1), (x1 * s, 1), (0, 0, -1))
    ob.add_quad(mat, (x1, y_bot, z1), (x1, y_bot, z0), (x1, y_top, z0), (x1, y_top, z1), (z1 * s, 0), (z0 * s, 0), (z0 * s, 1), (z1 * s, 1), (1, 0, 0))
    ob.add_quad(mat, (x0, y_bot, z0), (x0, y_bot, z1), (x0, y_top, z1), (x0, y_top, z0), (z0 * s, 0), (z1 * s, 0), (z1 * s, 1), (z0 * s, 1), (-1, 0, 0))


def _compute_camera_eyes(views_json: pathlib.Path) -> list[tuple[float, float]]:
    if not views_json.exists():
        return []
    try:
        data = json.loads(views_json.read_text(encoding="utf-8"))
    except Exception:
        return []
    eyes: list[tuple[float, float]] = []
    for v in data.get("views", []):
        cam = v.get("camera", {})
        mode = cam.get("mode", "orbit")
        if mode == "look_at" and "eye" in cam:
            eyes.append((float(cam["eye"][0]), float(cam["eye"][2])))
        elif mode == "orbit" and "target" in cam:
            tx, _, tz = (float(c) for c in cam["target"])
            yaw = float(cam["yaw"])
            pitch = float(cam["pitch"])
            dist = float(cam["distance"])
            cp = math.cos(pitch)
            eyes.append((tx + math.sin(yaw) * cp * dist, tz + math.cos(yaw) * cp * dist))
    return eyes


_RIVER_CACHE: list[tuple[float, float, float, float, float, list[tuple[float, float, float, float, float]]]] = []
for _pts, _hw in MAJOR_RIVER_CHANNELS:
    _xs = [p[0] for p in _pts]
    _zs = [p[1] for p in _pts]
    _segs: list[tuple[float, float, float, float, float]] = []
    for _i in range(len(_pts) - 1):
        _ax, _az = _pts[_i]
        _bx, _bz = _pts[_i + 1]
        _dx, _dz = _bx - _ax, _bz - _az
        _l2 = _dx * _dx + _dz * _dz
        if _l2 >= 1e-8:
            _segs.append((_ax, _az, _dx, _dz, 1.0 / _l2))
    _RIVER_CACHE.append((min(_xs), max(_xs), min(_zs), max(_zs), _hw, _segs))


def _near_river(x: float, z: float, pad: float = 0.09) -> bool:
    for x0, x1, z0, z1, hw, segs in _RIVER_CACHE:
        lim = hw + pad
        if x < x0 - lim or x > x1 + lim or z < z0 - lim or z > z1 + lim:
            continue
        lim2 = lim * lim
        for ax, az, dx, dz, inv_l2 in segs:
            t = ((x - ax) * dx + (z - az) * dz) * inv_l2
            if t < 0.0:
                t = 0.0
            elif t > 1.0:
                t = 1.0
            ex = x - (ax + t * dx)
            ez = z - (az + t * dz)
            if ex * ex + ez * ez < lim2:
                return True
    return False


def _hash_u32(a: int, b: int, c: int = 0) -> int:
    x = ((a * 73856093) ^ (b * 19349663) ^ (c * 83492791)) & 0xFFFFFFFF
    x ^= x >> 16
    x = (x * 0x7FEB352D) & 0xFFFFFFFF
    x ^= x >> 15
    return x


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
    roads: list[RoadWay],
    aprons: list[IntersectionApron],
    all_buildings: list[BuildingFootprint],
    profile: str = "showcase",
    config_path: pathlib.Path | None = None,
    viaduct_piers: list[tuple[float, float, float, float]] | None = None,
    transit_data: tuple[list[TransitNode], list[TransitNode], list[TransitNode], list[TransitNode]] | None = None,
    park_polys: list[list[tuple[float, float]]] | None = None,
    water_polys: list[list[tuple[float, float]]] | None = None,
    cycleways: list[RoadWay] | None = None,
    skybridge_terminals: list[tuple[float, float, float, float, bool]] | None = None,
    underpass_portals: list[UnderpassPortal] | None = None,
    brands: list | None = None,
    civic_places: list | None = None,
    concave_by_key: dict[DockKey, BuildingConcavePlan] | None = None,
    concave_by_oid: dict[int, BuildingConcavePlan] | None = None,
    tunnel_cutouts: list | None = None,
) -> tuple[int, int, dict[str, str]]:
    """Populate EVERY upgraded intersection and arterial road city-wide using TLAS/BLAS `instance`s.

    Returns (floodwall_tri_count, instance_count, cam_hints_by_id).
    """
    cfg = load_street_config(config_path)
    rules = cfg["rules"]
    curb_h = 0.0  # Surface roads & sidewalks are drawn directly in the RTG1 terrain texture (zero floating lift)
    xw_w = meters_to_world(float(rules["crosswalk_width_m"]))
    road_prop_min_hw = int(rules["road_prop_min_hw"].get(profile, 4 if profile == "showcase" else 3))
    lamp_step = meters_to_world(float(rules["lamp_spacing_m"].get(profile, 72.0 if profile == "showcase" else 48.0)))
    hydrant_step = meters_to_world(float(rules.get("hydrant_spacing_m", {}).get(profile, 140.0 if profile == "showcase" else 90.0)))
    tree_step = meters_to_world(float(rules["tree_spacing_m"].get(profile, 68.0 if profile == "showcase" else 44.0)))
    hedge_step = meters_to_world(float(rules["median_hedge_spacing_m"].get(profile, 90.0 if profile == "showcase" else 56.0)))
    shelter_step = meters_to_world(float(rules["shelter_spacing_m"]))
    vehicle_step = meters_to_world(float(rules["vehicle_spacing_m"].get(profile, 180.0 if profile == "showcase" else 110.0)))
    utility_step = meters_to_world(float(rules["utility_spacing_m"]))
    bollard_step = meters_to_world(float(rules["bollard_spacing_m"]))
    cam_clear_r = meters_to_world(float(rules["camera_clearance_m"]))
    arcade_max = int(rules["arcade_max_per_intersection"].get(profile, 2 if profile == "showcase" else 4))
    water_tank_max = int(rules["water_tank_max_city"].get(profile, 450 if profile == "showcase" else 1600))
    sign_palette = rules["sign_palette"]
    civic_cfg = rules.get("civic_lower_bounds", {})
    comm_cfg = rules.get("commercial_zoning", {})

    views_json = props_dir.parent / "scenes" / "taipei_views.json"
    cam_eyes = _compute_camera_eyes(views_json)
    mesh_y = _make_terrain_mesh_sampler(terrain, nx, nz, x0, x1, z0, z1)

    # Pre-register unobstructed corner camera positions for hint seeds so props clear every showcase lens
    cam_hints: dict[str, str] = {}
    hint_juncs = [ap.junc for ap in aprons]
    for seed in cfg.get("camera_hint_seeds", []):
        sid = str(seed["id"])
        sxz = wgs84_to_world_xz(float(seed["lat"]), float(seed["lon"]))
        match_j = find_nearest_intersection(hint_juncs, sxz, max_dist=2.2, min_arms=3)
        if match_j is None:
            continue
        match_ap = next((a for a in aprons if a.junc is match_j), None)
        if match_ap is None:
            continue
        a0 = match_j.arms[0]
        ux0, uz0 = a0.dir_xz
        rx0, rz0 = -uz0, ux0
        hw0 = max(0.055, (a0.width_m * 0.5) / 100.0)
        eye_s = match_ap.apron_r + 0.022
        eye_t = hw0 + 0.014
        ex = match_ap.cx + ux0 * eye_s + rx0 * eye_t
        ez = match_ap.cz + uz0 * eye_s + rz0 * eye_t
        ey = mesh_y(ex, ez) + 0.0170
        tx, ty, tz = match_ap.cx - ux0 * 0.60, ey + 0.11, match_ap.cz - uz0 * 0.60
        dxc, dyc, dzc = tx - ex, ty - ey, tz - ez
        dl = max(1e-6, math.sqrt(dxc * dxc + dyc * dyc + dzc * dzc))
        pitch_c = -math.asin(max(-1.0, min(1.0, dyc / dl)))
        yaw_c = math.atan2(-dxc / dl, -dzc / dl)
        cam_hints[sid] = f"{tx:.4f},{ty:.4f},{tz:.4f},{yaw_c:.4f},{pitch_c:.4f},{dl:.2f},64.0"
        cam_eyes.append((ex, ez))

    # O(1) spatial hash of ALL 12 districts' buildings
    b_cell = 0.50
    bld_grid: dict[tuple[int, int], list[BuildingFootprint]] = {}
    for b in all_buildings:
        bx, bz = b.center_xz
        bld_grid.setdefault((int(math.floor(bx / b_cell)), int(math.floor(bz / b_cell))), []).append(b)

    def inside_building(x: float, z: float) -> bool:
        gx, gz = int(math.floor(x / b_cell)), int(math.floor(z / b_cell))
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for b in bld_grid.get((gx + dx, gz + dz), ()):
                    ddx = b.center_xz[0] - x
                    ddz = b.center_xz[1] - z
                    if ddx * ddx + ddz * ddz > 0.4225:
                        continue
                    if _point_in_poly_2d(x, z, b.poly_xz):
                        return True
        return False

    # Spatial hash of open tunnel portal / underpass trough cutouts so taxis/trees/poles never spawn inside troughs
    tcut_cell = 0.60
    tcut_grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]] = {}
    if tunnel_cutouts:
        for tc in tunnel_cutouts:
            r_c = math.hypot(tc.hl, tc.hw) + 0.04
            ent = (tc.cx, tc.cz, tc.ux, tc.uz, tc.hl, tc.hw)
            for gz in range(int(math.floor((tc.cz - r_c) / tcut_cell)), int(math.floor((tc.cz + r_c) / tcut_cell)) + 1):
                for gx in range(int(math.floor((tc.cx - r_c) / tcut_cell)), int(math.floor((tc.cx + r_c) / tcut_cell)) + 1):
                    tcut_grid.setdefault((gx, gz), []).append(ent)

    def in_tunnel_cutout(x: float, z: float, pad: float = 0.020) -> bool:
        if not tcut_grid:
            return False
        bucket = tcut_grid.get((int(math.floor(x / tcut_cell)), int(math.floor(z / tcut_cell))))
        if not bucket:
            return False
        for cx_t, cz_t, ux_t, uz_t, hl_t, hw_t in bucket:
            dx = x - cx_t
            dz = z - cz_t
            along = abs(dx * ux_t + dz * uz_t)
            lat = abs(-dx * uz_t + dz * ux_t)
            if along <= hl_t + pad and lat <= hw_t + pad:
                return True
        return False

    def cam_blocked(x: float, z: float, pad: float = 0.0) -> bool:
        if in_tunnel_cutout(x, z, max(0.018, pad * 0.6)):
            return True
        lim = cam_clear_r + pad
        return any(math.hypot(x - ex, z - ez) < lim for ex, ez in cam_eyes)

    # Declarative Drive Mode launch corridors kept clear of static lane vehicles
    drive_corridors: list[tuple[float, float, float, float, float, float, float]] = []
    for dc in cfg.get("drive_spawn_clearances", []):
        dx_d, dz_d = float(dc["dir"][0]), float(dc["dir"][1])
        dl_d = math.hypot(dx_d, dz_d)
        if dl_d < 1e-6:
            continue
        ux_d, uz_d = dx_d / dl_d, dz_d / dl_d
        drive_corridors.append((
            float(dc["x"]),
            float(dc["z"]),
            ux_d,
            uz_d,
            meters_to_world(float(dc["back_m"])),
            meters_to_world(float(dc["length_m"])),
            meters_to_world(float(dc["half_width_m"])),
        ))

    def in_drive_corridor(x: float, z: float, pad: float = 0.0) -> bool:
        for ox, oz, ux_d, uz_d, back_w, len_w, hw_w in drive_corridors:
            rel_x, rel_z = x - ox, z - oz
            along = rel_x * ux_d + rel_z * uz_d
            lat = abs(-rel_x * uz_d + rel_z * ux_d)
            if -back_w - pad <= along <= len_w + pad and lat <= hw_w + pad:
                return True
        return False

    # O(1) spatial hash of upgraded intersection aprons (prevent road-segment props overlapping junctions)
    ap_cell = 0.60
    apron_grid: dict[tuple[int, int], list[IntersectionApron]] = {}
    for ap in aprons:
        pad_r = ap.apron_r + xw_w + 0.06
        for gz in range(int(math.floor((ap.cz - pad_r) / ap_cell)), int(math.floor((ap.cz + pad_r) / ap_cell)) + 1):
            for gx in range(int(math.floor((ap.cx - pad_r) / ap_cell)), int(math.floor((ap.cx + pad_r) / ap_cell)) + 1):
                apron_grid.setdefault((gx, gz), []).append(ap)

    def in_any_apron(x: float, z: float, extra: float = 0.0) -> bool:
        bucket = apron_grid.get((int(math.floor(x / ap_cell)), int(math.floor(z / ap_cell))))
        if not bucket:
            return False
        base_pad = xw_w + 0.05 + extra
        for ap in bucket:
            lim = ap.apron_r + base_pad
            ddx = x - ap.cx
            ddz = z - ap.cz
            if ddx * ddx + ddz * ddz < lim * lim:
                return True
        return False

    # O(1) prop dedup grid (prevent crowding at close dual-carriageway crossings)
    occ_grid: set[tuple[int, int]] = set()
    def claim_spot(x: float, z: float, res: float = 0.045) -> bool:
        key = (int(math.floor(x / res)), int(math.floor(z / res)))
        if key in occ_grid:
            return False
        occ_grid.add(key)
        return True

    # Metric solid-footprint collision grid (prevents trees inside arcades, buses clipping utility boxes, etc.)
    solid_cell = 0.12
    solid_grid: dict[tuple[int, int], list[tuple[float, float, float]]] = {}
    def hits_solid(x: float, z: float, r: float) -> bool:
        gx, gz = int(math.floor(x / solid_cell)), int(math.floor(z / solid_cell))
        for dz_i in (-1, 0, 1):
            for dx_i in (-1, 0, 1):
                bucket = solid_grid.get((gx + dx_i, gz + dz_i))
                if not bucket:
                    continue
                for ox, oz, or_ in bucket:
                    rr = r + or_
                    ddx, ddz = x - ox, z - oz
                    if ddx * ddx + ddz * ddz < rr * rr:
                        return True
        return False

    def add_solid(x: float, z: float, r: float) -> None:
        solid_grid.setdefault((int(math.floor(x / solid_cell)), int(math.floor(z / solid_cell))), []).append((x, z, r))

    # Art. 111 no-parking zones: 10 m around real OSM bus stops, 5 m around fire hydrants
    no_park_cell = 0.20
    no_park_zones: dict[tuple[int, int], list[tuple[float, float, float]]] = {}

    def add_no_park(x: float, z: float, r: float) -> None:
        for gz_np in range(int(math.floor((z - r) / no_park_cell)), int(math.floor((z + r) / no_park_cell)) + 1):
            for gx_np in range(int(math.floor((x - r) / no_park_cell)), int(math.floor((x + r) / no_park_cell)) + 1):
                no_park_zones.setdefault((gx_np, gz_np), []).append((x, z, r))

    def in_no_park_zone(x: float, z: float, extra: float = 0.0) -> bool:
        bucket = no_park_zones.get((int(math.floor(x / no_park_cell)), int(math.floor(z / no_park_cell))))
        if not bucket:
            return False
        for ox, oz, or_ in bucket:
            rr = or_ + extra
            ddx, ddz = x - ox, z - oz
            if ddx * ddx + ddz * ddz < rr * rr:
                return True
        return False

    if transit_data is not None:
        for _bs_np in transit_data[2]:
            add_no_park(_bs_np.pos_xz[0], _bs_np.pos_xz[1], 0.100)

    # Universal road-carriageway clearance grid (prevents trees/lamps/props landing inside ANY road asphalt)
    carr_cell = 0.25
    carr_grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]] = {}
    for rw in roads:
        if rw.is_tunnel or rw.layer > 0 or (rw.flags & 1) != 0:
            continue
        hw_w = max(2.2, rw.width_m * 0.5) * 0.01
        pad_c = hw_w + 0.025
        pts_c = rw.pts_xz
        for i in range(len(pts_c) - 1):
            ax, az = pts_c[i]
            bx, bz = pts_c[i + 1]
            ex, ez = bx - ax, bz - az
            l2 = ex * ex + ez * ez
            if l2 < 1e-10:
                continue
            inv_l2 = 1.0 / l2
            gx0 = int(math.floor((min(ax, bx) - pad_c) / carr_cell))
            gx1 = int(math.floor((max(ax, bx) + pad_c) / carr_cell))
            gz0 = int(math.floor((min(az, bz) - pad_c) / carr_cell))
            gz1 = int(math.floor((max(az, bz) + pad_c) / carr_cell))
            entry = (ax, az, ex, ez, inv_l2, hw_w)
            for gz in range(gz0, gz1 + 1):
                for gx in range(gx0, gx1 + 1):
                    carr_grid.setdefault((gx, gz), []).append(entry)

    def in_any_carriageway(px: float, pz: float, margin_w: float = 0.004) -> bool:
        bucket = carr_grid.get((int(math.floor(px / carr_cell)), int(math.floor(pz / carr_cell))))
        if not bucket:
            return False
        for ax, az, ex, ez, inv_l2, hw_w in bucket:
            t = ((px - ax) * ex + (pz - az) * ez) * inv_l2
            if t < 0.0:
                t = 0.0
            elif t > 1.0:
                t = 1.0
            dx = px - (ax + t * ex)
            dz = pz - (az + t * ez)
            lim = hw_w + margin_w
            if dx * dx + dz * dz < lim * lim:
                return True
        return False

    props_rel = os.path.relpath(props_dir, out_dir).replace("\\", "/")
    lines: list[str] = [
        "# 100% generic city-wide Taipei streetscape instances (2-level TLAS/BLAS).",
        "# ZERO hardcoded intersection coordinates — every upgraded OSM intersection & arterial road uses identical rules.",
        "",
    ]
    inst_count = 0
    road_signs_placed = 0

    def place(
        obj_name: str,
        x: float,
        y: float,
        z: float,
        rot_y: float = 0.0,
        scale: float = 1.0,
        extra: str = "",
    ) -> None:
        nonlocal inst_count
        parts = [f"instance {props_rel}/{obj_name} pos {x:.4f} {y:.4f} {z:.4f}"]
        if abs(rot_y) > 1e-3:
            parts.append(f"rot 0 {rot_y:.1f} 0")
        if abs(scale - 1.0) > 1e-3:
            parts.append(f"scale {scale:.3f}")
        if extra:
            parts.append(extra)
        lines.append(" ".join(parts))
        inst_count += 1

    # Phase 4 shared 3-plane concave attachment helpers (used across Sections 1, 2d, and 2e).
    concave_mount_stats = {
        "arcade_inner_sf": 0,
        "arcade_outer_fascia": 0,
        "arcade_floor_props": 0,
        "replaced_prop_arcades": 0,
        "skipped_prop_balconies": 0,
    }
    _b_plan_cache: dict[int, BuildingConcavePlan | None] = {}
    _used_arcade_bays: set[tuple[int, int]] = set()

    def _get_b_plan(b_key_id: int, bldg: BuildingFootprint) -> BuildingConcavePlan | None:
        if concave_by_key is None and concave_by_oid is None:
            return None
        if b_key_id in _b_plan_cache:
            return _b_plan_cache[b_key_id]
        plan: BuildingConcavePlan | None = None
        if concave_by_key:
            cpts = canonicalize_building_poly_xz(bldg.poly_xz)
            if len(cpts) >= 3:
                plan = concave_by_key.get(building_dock_key(bldg, cpts))
        if plan is None and concave_by_oid and bldg.osm_id:
            plan = concave_by_oid.get(int(bldg.osm_id))
        _b_plan_cache[b_key_id] = plan
        return plan

    def _match_arcade_plane(
        plan: BuildingConcavePlan | None,
        emx: float,
        emz: float,
        nx_e: float,
        nz_e: float,
    ) -> tuple[ConcaveAttachmentPlane, float] | None:
        if plan is None or not plan.arcade_planes:
            return None
        for pl in plan.arcade_planes.values():
            if pl.out_n[0] * nx_e + pl.out_n[1] * nz_e < 0.85:
                continue
            dx = emx - pl.p0[0]
            dz = emz - pl.p0[1]
            perp = abs(dx * pl.out_n[0] + dz * pl.out_n[1])
            if perp > 0.015:
                continue
            along = (dx * pl.u_hat[0] + dz * pl.u_hat[1]) / max(pl.span_w, 1e-4)
            if -0.08 <= along <= 1.08:
                return pl, max(0.10, min(0.90, along))
        return None

    def _mount_arcade_bay(
        pl: ConcaveAttachmentPlane,
        t_along: float,
        fascia_prop: str | None,
        f_rot: float,
        h_seed: int,
        would_have_placed_prop_arcade: bool,
        allow_plants: bool = True,
    ) -> tuple[float, float, float] | None:
        """Mount storefront awning (Plane 1), hanging fascia (Plane 2), and under-soffit prop (Plane 3) onto a carved Arcade1F bay.
        Returns (sx_v, sz_v, y_floor) for the caller's vertical sign, or None if this inter-column bay is already occupied.
        """
        bay_idx = pl.nearest_bay_index(t_along)
        bay_key = (id(pl), bay_idx)
        if bay_key in _used_arcade_bays:
            return None
        _used_arcade_bays.add(bay_key)
        bay_t = pl.nearest_bay_center_t(t_along)
        y_floor = pl.y0_world
        # Plane 1 (-depth inner wall): flush 4 cm clearance so awning wall bar never floats
        ix, iz = pl.point_on_inner_wall(bay_t, extra_out=0.0004)
        place("shop_awning_unit.obj", ix, y_floor, iz, rot_y=f_rot)
        concave_mount_stats["arcade_inner_sf"] += 1
        # Plane 2 (0 outer beam line): hanging brand/commercial fascia
        if fascia_prop:
            ox, oz = pl.point_on_outer_line(bay_t, extra_out=0.0045)
            place(fascia_prop, ox, y_floor, oz, rot_y=f_rot)
            concave_mount_stats["arcade_outer_fascia"] += 1
        if would_have_placed_prop_arcade:
            concave_mount_stats["replaced_prop_arcades"] += 1
        # Plane 3 ([-depth, 0] covered floor): seat scooter or potted plant directly on flat carved arcade floor y0_world
        fx_p, fz_p = pl.point_on_covered_floor(bay_t, depth_frac=0.45)
        if not hits_solid(fx_p, fz_p, 0.012):
            if (h_seed & 1) == 0:
                place("scooter_taipei.obj", fx_p, y_floor, fz_p, rot_y=f_rot + 90.0)
                add_solid(fx_p, fz_p, 0.012)
                concave_mount_stats["arcade_floor_props"] += 1
            elif allow_plants:
                place("potted_plants_tw.obj", fx_p, y_floor, fz_p, rot_y=f_rot)
                add_solid(fx_p, fz_p, 0.012)
                concave_mount_stats["arcade_floor_props"] += 1
        sx_v, sz_v = pl.point_on_outer_line(bay_t, extra_out=0.008)
        return (sx_v, sz_v, y_floor)

    # 1. City-wide upgraded intersections (grounded directly on terrain.obj; surface roads live in RTG1 texture!)
    road_lift = 0.0
    cls_lift = {k: 0.0 for k in CLS_LIFT}

    def arm_road_y(x: float, z: float, ap: IntersectionApron, hw_class: int) -> float:
        (void_ap := ap); (void_c := hw_class)
        return mesh_y(x, z)

    def arm_sw_y(x: float, z: float, ap: IntersectionApron, hw_class: int) -> float:
        return arm_road_y(x, z, ap, hw_class)

    for ap_idx, ap in enumerate(aprons):
        cx, cz = ap.cx, ap.cz
        apron_r = ap.apron_r
        s_xw0 = apron_r + 0.004
        s_xw1 = s_xw0 + xw_w
        arcades_here = 0
        max_arm_cls = max((a.hw_class for a in ap.junc.arms), default=1)

        for a_idx, arm in enumerate(ap.junc.arms):
            ux, uz = arm.dir_xz
            rx, rz = -uz, ux
            hw = max(0.055, (arm.width_m * 0.5) / 100.0)
            rot_arm = _rot_pos_x(ux, uz)
            rot_in = _rot_pos_x(-ux, -uz)
            rot_sig = _rot_neg_z(-rx, -rz)

            # Corner bollards on BOTH sides of EVERY arm (tactile paving is now baked into RTG1 texture!)
            for side in (-1.0, 1.0):
                t_bol = side * (hw + 0.006)
                for bi in range(3):
                    sb = s_xw0 + 0.006 + bi * bollard_step * 1.15
                    bx = cx + ux * sb + rx * t_bol
                    bz = cz + uz * sb + rz * t_bol
                    if not inside_building(bx, bz) and not cam_blocked(bx, bz, 0.008):
                        place("bollard_post.obj", bx, arm_sw_y(bx, bz, ap, arm.hw_class), bz)

            # Composite cantilever traffic signal assembly (+ glowing red lens & double-sided LED street sign)
            s_pole = s_xw1 + 0.020
            t_pole = hw + 0.016
            px = cx + ux * s_pole + rx * t_pole
            pz = cz + uz * s_pole + rz * t_pole
            if not inside_building(px, pz) and not cam_blocked(px, pz, 0.014) and claim_spot(px, pz, 0.04):
                y_sig = arm_sw_y(px, pz, ap, arm.hw_class)
                place("traffic_signal_assembly.obj", px, y_sig, pz, rot_y=rot_sig)
                place("street_sign_face.obj", px, y_sig, pz, rot_y=rot_sig)
                # MOTC Art. 225: 1 stainless traffic-signal controller cabinet per signalized intersection
                cbx, cbz = px + ux * 0.022, pz + uz * 0.022
                place_ctrl = (
                    a_idx == 0 and max_arm_cls >= 3
                    and not inside_building(cbx, cbz) and not in_any_carriageway(cbx, cbz, 0.004)
                    and not cam_blocked(cbx, cbz, 0.012) and not hits_solid(cbx, cbz, 0.010)
                )
                add_solid(px, pz, 0.016)
                if place_ctrl:
                    place("signal_controller_box.obj", cbx, arm_sw_y(cbx, cbz, ap, arm.hw_class), cbz, rot_y=rot_sig)
                    add_solid(cbx, cbz, 0.010)

            # Opposite pedestrian countdown/stop signal post on -r corner
            ppx = cx + ux * (s_xw1 + 0.014) - rx * (hw + 0.012)
            ppz = cz + uz * (s_xw1 + 0.014) - rz * (hw + 0.012)
            if not inside_building(ppx, ppz) and not cam_blocked(ppx, ppz, 0.010):
                place("pedestrian_signal_post.obj", ppx, arm_sw_y(ppx, ppz, ap, arm.hw_class), ppz, rot_y=rot_sig)
                add_solid(ppx, ppz, 0.010)

            # MOTC road signs — front face (-Z) points OUTWARD (+ux, +uz) toward approaching drivers!
            h_arm = _hash_u32(ap_idx, a_idx, 11)
            arm_ow_dir = getattr(arm, "oneway_dir", 0)
            is_outgoing_ow = arm.oneway and arm_ow_dir > 0
            rot_face_oncoming = _rot_neg_z(ux, uz)
            rot_face_center = _rot_neg_z(-ux, -uz)
            if arm.hw_class >= 3 and not is_outgoing_ow:
                # Place approaching-driver guide/hook-turn sign on driver's right curb (-rx)
                gsx = cx + ux * (s_xw0 + 0.008) - rx * (hw + 0.015)
                gsz = cz + uz * (s_xw0 + 0.008) - rz * (hw + 0.015)
                if not inside_building(gsx, gsz) and not cam_blocked(gsx, gsz, 0.012) and not hits_solid(gsx, gsz, 0.010) and claim_spot(gsx, gsz, 0.035):
                    gs_obj = "sign_hook_turn_tw.obj" if (hw >= 0.06 and (h_arm % 2) == 0) else "sign_guide_crossing_tw.obj"
                    place(gs_obj, gsx, arm_sw_y(gsx, gsz, ap, arm.hw_class), gsz, rot_y=rot_face_oncoming)
                    add_solid(gsx, gsz, 0.010)
                    road_signs_placed += 1
            if arm.hw_class < max_arm_cls and not is_outgoing_ow:
                syx = cx + ux * (s_xw1 + 0.045) - rx * (hw + 0.014)
                syz = cz + uz * (s_xw1 + 0.045) - rz * (hw + 0.014)
                if not inside_building(syx, syz) and not cam_blocked(syx, syz, 0.012) and not hits_solid(syx, syz, 0.010) and claim_spot(syx, syz, 0.035):
                    place("sign_stop_tw.obj" if (h_arm & 1) == 0 else "sign_yield_tw.obj",
                          syx, arm_sw_y(syx, syz, ap, arm.hw_class), syz, rot_y=rot_face_oncoming)
                    add_solid(syx, syz, 0.010)
                    road_signs_placed += 1
            if arm.oneway:
                if is_outgoing_ow:
                    # Outgoing one-way: NO ENTRY faces wrong-way traffic trying to enter from outside (+ux, +uz)
                    # Clear of pedestrian_signal_post.obj at (s_xw1 + 0.014, -(hw + 0.012))
                    owx = cx + ux * (s_xw1 + 0.048) - rx * (hw + 0.014)
                    owz = cz + uz * (s_xw1 + 0.048) - rz * (hw + 0.014)
                    if not inside_building(owx, owz) and not cam_blocked(owx, owz, 0.012) and not hits_solid(owx, owz, 0.010) and claim_spot(owx, owz, 0.035):
                        place("sign_no_entry_tw.obj", owx, arm_sw_y(owx, owz, ap, arm.hw_class), owz, rot_y=rot_face_oncoming)
                        add_solid(owx, owz, 0.010)
                        road_signs_placed += 1
                else:
                    # Incoming one-way: ONE WAY faces approaching drivers (+ux, +uz) OR NO ENTRY faces intersection center (-ux, -uz)
                    # Clear of pedestrian_signal_post (0.014) / sign_stop/yield (0.045) on -rx, and traffic_signal_assembly (0.020) on +rx
                    use_ow = (h_arm & 2) == 0
                    s_side = -1.0 if use_ow else 1.0
                    s_ow_off = 0.070 if use_ow else 0.056
                    owx = cx + ux * (s_xw1 + s_ow_off) + rx * s_side * (hw + 0.014)
                    owz = cz + uz * (s_xw1 + s_ow_off) + rz * s_side * (hw + 0.014)
                    if not inside_building(owx, owz) and not cam_blocked(owx, owz, 0.012) and not hits_solid(owx, owz, 0.010) and claim_spot(owx, owz, 0.035):
                        place("sign_oneway_tw.obj" if use_ow else "sign_no_entry_tw.obj",
                              owx, arm_sw_y(owx, owz, ap, arm.hw_class), owz,
                              rot_y=rot_face_oncoming if use_ow else rot_face_center)
                        add_solid(owx, owz, 0.010)
                        road_signs_placed += 1
            if arm.hw_class >= 4 and not arm.oneway and hw >= 0.09:
                chx = cx + ux * (s_xw0 - 0.006)
                chz = cz + uz * (s_xw0 - 0.006)
                if (not in_drive_corridor(chx, chz, 0.025) and not cam_blocked(chx, chz, 0.014)
                        and not hits_solid(chx, chz, 0.010) and claim_spot(chx, chz, 0.035)):
                    place("sign_chevron_hazard_tw.obj", chx, arm_road_y(chx, chz, ap, arm.hw_class), chz, rot_y=rot_face_oncoming)
                    add_solid(chx, chz, 0.010)
                    road_signs_placed += 1
                # 3 elastic orange delineator posts (回復式導桿) trailing along channelizing V-nose
                for d_off in (0.040, 0.058, 0.076):
                    dlx = cx + ux * (s_xw1 + d_off)
                    dlz = cz + uz * (s_xw1 + d_off)
                    if not in_drive_corridor(dlx, dlz, 0.025) and not cam_blocked(dlx, dlz, 0.010) and not hits_solid(dlx, dlz, 0.006):
                        place("delineator_post_tw.obj", dlx, arm_road_y(dlx, dlz, ap, arm.hw_class), dlz)
            # Blind-corner circular orange-hooded convex safety mirror (凸面鏡) at narrow/unsignalized junctions
            if arm.hw_class <= 2 or max_arm_cls == 2:
                cmx = cx + ux * (s_xw0 + 0.014) + rx * (hw + 0.013)
                cmz = cz + uz * (s_xw0 + 0.014) + rz * (hw + 0.013)
                if (not inside_building(cmx, cmz) and not in_any_carriageway(cmx, cmz, 0.003)
                        and not cam_blocked(cmx, cmz, 0.012) and not hits_solid(cmx, cmz, 0.009)
                        and claim_spot(cmx, cmz, 0.035)):
                    place("convex_mirror_tw.obj", cmx, arm_sw_y(cmx, cmz, ap, arm.hw_class), cmz, rot_y=rot_face_oncoming + 35.0)
                    add_solid(cmx, cmz, 0.009)

            # Corner utility props (hydrant / trash bin / utility box / twin postbox) cycled deterministically
            if arm.hw_class >= 3 and (h_arm & 1) == 0:
                u_obj = ("hydrant_taipei.obj", "trash_bin_taipei.obj", "utility_box_taipei.obj", "postbox_taipei.obj")[h_arm % 4]
                side = 1.0 if (h_arm & 2) == 0 else -1.0
                sx = cx + ux * (s_xw1 + 0.055) + rx * side * (hw + 0.022)
                sz = cz + uz * (s_xw1 + 0.055) + rz * side * (hw + 0.022)
                if not inside_building(sx, sz) and not cam_blocked(sx, sz, 0.012) and not hits_solid(sx, sz, 0.014):
                    place(u_obj, sx, arm_sw_y(sx, sz, ap, arm.hw_class), sz, rot_y=rot_arm)
                    add_solid(sx, sz, 0.014)
                    if u_obj == "hydrant_taipei.obj":
                        add_no_park(sx, sz, 0.050)

            # Galvanized pedestrian sidewalk guardrail along major arterial crosswalk corners
            if arm.hw_class >= 4 and (h_arm % 3) != 2:
                for side in (-1.0, 1.0):
                    rx_g = cx + ux * (s_xw1 + 0.042) + rx * side * (hw + 0.008)
                    rz_g = cz + uz * (s_xw1 + 0.042) + rz * side * (hw + 0.008)
                    if not inside_building(rx_g, rz_g) and not cam_blocked(rx_g, rz_g, 0.012) and claim_spot(rx_g, rz_g, 0.04):
                        place("street_barrier_rail.obj", rx_g, arm_sw_y(rx_g, rz_g, ap, arm.hw_class), rz_g, rot_y=rot_arm)

            # Flat ground decals (lane arrows, drain grates, manhole covers) now live in RTG1 texture (zero z-fighting!).

            # Waiting taxis / sedans / SUVs / buses / scooters at stop lines (right-hand traffic; skip outgoing one-way!)
            if not is_outgoing_ow and (h_arm % 3) != 2:
                s_veh = s_xw1 + 0.088
                v_obj = ("sedan_taxi_taipei.obj", "sedan_car_taipei.obj", "suv_van_taipei.obj", "city_bus_taipei.obj")[(h_arm >> 4) % 4]
                if v_obj == "city_bus_taipei.obj":
                    if hw < 0.095:
                        v_obj = "suv_van_taipei.obj"
                    else:
                        s_veh += 0.032  # keep 11.2 m bus front bumper behind crosswalk stop bar
                if arm.oneway:
                    # Incoming one-way arm: valid lanes span full width; buses stay in outer right (-rx) lane
                    if hw >= 0.050:
                        t_veh = -hw * 0.55 if v_obj == "city_bus_taipei.obj" else hw * (-0.55, 0.0, 0.55)[(h_arm >> 6) % 3]
                    else:
                        t_veh = 0.0
                    t_sc = -hw * 0.55 if hw >= 0.050 else 0.0
                else:
                    # Two-way arm: approaching traffic uses driver's right (-rx); buses & scooters take outer lane
                    if hw >= 0.065:
                        t_veh = -hw * 0.72 if v_obj == "city_bus_taipei.obj" else -hw * (0.72 if ((h_arm >> 6) & 1) == 0 else 0.28)
                    else:
                        t_veh = -hw * 0.45
                    t_sc = -hw * 0.72 if hw >= 0.065 else -hw * 0.45
                vx = cx + ux * s_veh + rx * t_veh
                vz = cz + uz * s_veh + rz * t_veh
                bus_ok = True
                if v_obj == "city_bus_taipei.obj":
                    if (hits_solid(vx + ux * 0.042, vz + uz * 0.042, 0.022)
                            or hits_solid(vx - ux * 0.042, vz - uz * 0.042, 0.022)):
                        bus_ok = False
                if bus_ok and not in_drive_corridor(vx, vz, 0.030) and not cam_blocked(vx, vz, 0.035) and not hits_solid(vx, vz, 0.026) and claim_spot(vx, vz, 0.06):
                    place(v_obj, vx, arm_road_y(vx, vz, ap, arm.hw_class), vz, rot_y=rot_in)
                    add_solid(vx, vz, 0.026 if v_obj != "city_bus_taipei.obj" else 0.042)
                # Commuter scooter waiting ahead in scooter box
                scx = cx + ux * (s_xw1 + 0.038) + rx * t_sc
                scz = cz + uz * (s_xw1 + 0.038) + rz * t_sc
                if not in_drive_corridor(scx, scz, 0.020) and not cam_blocked(scx, scz, 0.025) and not hits_solid(scx, scz, 0.014):
                    place("scooter_taipei.obj", scx, arm_road_y(scx, scz, ap, arm.hw_class), scz, rot_y=rot_in)

            # Overhead directional gantry (and fallback MRT entrance only when real OSM transit_data is absent)
            if arm.hw_class >= 4 and hw >= 0.115 and (h_arm % 11) == 0 and not is_outgoing_ow:
                gx_s = cx + ux * (s_xw1 + 0.17)
                gz_s = cz + uz * (s_xw1 + 0.17)
                if not cam_blocked(gx_s, gz_s, 0.06):
                    place("overhead_gantry_sign.obj", gx_s, arm_sw_y(gx_s, gz_s, ap, arm.hw_class), gz_s, rot_y=rot_in)
            if transit_data is None and arm.hw_class >= 4 and (h_arm % 29) == 0:
                mx_e = cx + ux * (s_xw1 + 0.14) + rx * (hw + 0.036)
                mz_e = cz + uz * (s_xw1 + 0.14) + rz * (hw + 0.036)
                if not inside_building(mx_e, mz_e) and not cam_blocked(mx_e, mz_e, 0.05) and not hits_solid(mx_e, mz_e, 0.032) and claim_spot(mx_e, mz_e, 0.12):
                    place("mrt_entrance_canopy.obj", mx_e, arm_sw_y(mx_e, mz_e, ap, arm.hw_class), mz_e, rot_y=rot_arm)
                    add_solid(mx_e, mz_e, 0.035)

        # Automatic street-facing qilou arcade bays + framed backlit vertical signs around EVERY intersection
        if arcade_max > 0:
            gx, gz = int(math.floor(cx / b_cell)), int(math.floor(cz / b_cell))
            for dz in (-1, 0, 1):
                for dx in (-1, 0, 1):
                    if arcades_here >= arcade_max:
                        break
                    for b in bld_grid.get((gx + dx, gz + dz), ()):
                        if arcades_here >= arcade_max:
                            break
                        if b.height_m < 10.0 or len(b.poly_xz) < 3 or getattr(b, "civic_role", ""):
                            continue
                        bx, bz = b.center_xz
                        dc = math.hypot(bx - cx, bz - cz)
                        if dc < apron_r + 0.06 or dc > apron_r + 0.42:
                            continue
                        # Face edge toward intersection center
                        p0, p1 = b.poly_xz[0], b.poly_xz[1]
                        ex, ez = p1[0] - p0[0], p1[1] - p0[1]
                        elen = math.hypot(ex, ez)
                        if elen < 0.055:
                            continue
                        emx, emz = 0.5 * (p0[0] + p1[0]), 0.5 * (p0[1] + p1[1])
                        nx_e, nz_e = -ez / elen, ex / elen
                        if nx_e * (emx - bx) + nz_e * (emz - bz) < 0.0:
                            nx_e, nz_e = -nx_e, -nz_e
                        f_rot = _rot_neg_z(nx_e, nz_e)
                        fx_e, fz_e = ex / elen, ez / elen
                        ax_q, az_q = emx + nx_e * 0.018, emz + nz_e * 0.018
                        if (cam_blocked(ax_q, az_q, 0.045)
                                or hits_solid(ax_q, az_q, 0.038)
                                or hits_solid(ax_q + fx_e * 0.030, az_q + fz_e * 0.030, 0.022)
                                or hits_solid(ax_q - fx_e * 0.030, az_q - fz_e * 0.030, 0.022)
                                or not claim_spot(ax_q, az_q, 0.08)):
                            continue
                        by0 = mesh_y(bx, bz) + 0.010
                        b_plan = _get_b_plan(id(b), b)
                        arc_hit = _match_arcade_plane(b_plan, emx, emz, nx_e, nz_e)
                        if arc_hit is not None:
                            pl_s1, t_s1 = arc_hit
                            mounted = _mount_arcade_bay(
                                pl_s1, t_s1, "storefront_sign_horiz.obj", f_rot,
                                _hash_u32(ap_idx, arcades_here, 19), True,
                            )
                            if mounted is None:
                                continue
                            sx_v, sz_v, by0 = mounted
                        else:
                            place("shopfront_arcade_unit.obj", ax_q, by0, az_q, rot_y=f_rot)
                            add_solid(ax_q, az_q, 0.042)
                            add_solid(ax_q + fx_e * 0.032, az_q + fz_e * 0.032, 0.028)
                            add_solid(ax_q - fx_e * 0.032, az_q - fz_e * 0.032, 0.028)
                            sx_v, sz_v = emx + nx_e * 0.014, emz + nz_e * 0.014
                        sp = sign_palette[_hash_u32(ap_idx, arcades_here, 7) % len(sign_palette)]
                        alb = sp["albedo"]
                        em_v = float(sp["emission"])
                        sy = by0 + max(0.058, 0.068 + 0.010 * (arcades_here % 3))
                        place("vertical_sign_frame.obj", sx_v, sy, sz_v, rot_y=f_rot)
                        place("vertical_sign_unit.obj", sx_v, sy, sz_v, rot_y=f_rot,
                              extra=f"mat emissive albedo {alb[0]:.2f} {alb[1]:.2f} {alb[2]:.2f} emission {em_v:.2f}")
                        if b.height_m >= 14.0:
                            if b_plan is not None and b_plan.balcony_edges:
                                concave_mount_stats["skipped_prop_balconies"] += 1
                            else:
                                place("balcony_bay_unit.obj", emx + nx_e * 0.002, by0 + 0.068, emz + nz_e * 0.002, rot_y=f_rot)
                                place("ac_unit_taipei.obj", emx + nx_e * 0.002 + (ex / elen) * 0.012, by0 + 0.072, emz + nz_e * 0.002 + (ez / elen) * 0.012, rot_y=f_rot)
                        arcades_here += 1

    sign_step = meters_to_world(190.0 if profile == "full" else 280.0)
    # 2. City-wide arterial corridor prop population across ALL 12 districts (lamps, trees, medians, shelters, vehicles, road signs)
    for r_idx, rw in enumerate(roads):
        if rw.is_tunnel or rw.hw_class < road_prop_min_hw or rw.hw_class >= 6 or (rw.flags & 1) != 0 or rw.layer > 0:
            continue
        pts = rw.pts_xz
        if len(pts) < 2:
            continue
        hw = max(0.045, (rw.width_m * 0.5) / 100.0)
        has_med = (rw.flags & 4) != 0 and hw >= 0.085
        oneway = (rw.flags & 2) != 0
        sw_h = 0.0015 if has_3d_sidewalk(rw) else 0.0
        lift = road_lift + cls_lift.get(rw.hw_class, 0.0)

        acc_lamp = 0.0
        acc_hyd = hydrant_step * 0.50
        acc_tree = lamp_step * 0.45
        acc_hedge = 0.0
        acc_sh = shelter_step * 0.35
        acc_veh = vehicle_step * 0.50
        acc_ut = utility_step * 0.25
        acc_sign = sign_step * 0.40
        step_i = 0

        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            seg_len = math.hypot(dx, dz)
            if seg_len < 0.02:
                continue
            ux, uz = dx / seg_len, dz / seg_len
            rx, rz = -uz, ux
            rot_dir = _rot_pos_x(ux, uz)
            rot_rev = _rot_pos_x(-ux, -uz)

            # Advance lamps along both sidewalks (and median dual-arm lamps on wide boulevards)
            s = acc_lamp
            while s <= seg_len:
                px, pz = ax + ux * s, az + uz * s
                if not _near_river(px, pz) and not in_any_apron(px, pz):
                    for side in (-1.0, 1.0):
                        lx = px + rx * side * (hw + 0.017)
                        lz = pz + rz * side * (hw + 0.017)
                        if not inside_building(lx, lz) and not in_any_carriageway(lx, lz, 0.004) and not cam_blocked(lx, lz, 0.015) and claim_spot(lx, lz, 0.055):
                            ly_lamp = mesh_y(lx, lz) + lift + sw_h
                            rot_lamp = _rot_neg_z(-side * rx, -side * rz)
                            place("street_lamp_assembly.obj", lx, ly_lamp, lz, rot_y=rot_lamp)
                            add_solid(lx, lz, 0.016)
                            if rw.hw_class >= 2 and (step_i % 3 == 0) and side == (1.0 if ((step_i // 3) & 1) == 0 else -1.0):
                                place("street_lamp_sign_frame.obj", lx, ly_lamp, lz, rot_y=rot_lamp)
                                place("street_lamp_sign_face.obj", lx, ly_lamp, lz, rot_y=rot_lamp)
                    if has_med and (step_i % 2 == 0) and claim_spot(px, pz, 0.06):
                        place("street_lamp_median_assembly.obj", px, mesh_y(px, pz) + lift + 0.0035, pz, rot_y=_rot_neg_z(rx, rz))
                    step_i += 1
                s += lamp_step
            acc_lamp = s - seg_len

            # Advance multi-species Taipei street trees (banyan / camphor / royal palm) along sidewalks
            s = acc_tree
            while s <= seg_len:
                px, pz = ax + ux * s, az + uz * s
                if not _near_river(px, pz) and not in_any_apron(px, pz, 0.03):
                    for side in (-1.0, 1.0):
                        tx = px + rx * side * (hw + 0.026)
                        tz = pz + rz * side * (hw + 0.026)
                        if not inside_building(tx, tz) and not in_any_carriageway(tx, tz, 0.005) and not cam_blocked(tx, tz, 0.020) and not hits_solid(tx, tz, 0.024) and claim_spot(tx, tz, 0.065):
                            th = _hash_u32(r_idx, step_i, int(s * 100) + int(side > 0) * 7)
                            sc = 0.88 + 0.24 * ((th & 0xFF) / 255.0)
                            yaw = float((th >> 8) % 360)
                            t_roll = (th >> 16) % 10
                            if has_med and t_roll < 4:
                                t_obj = "tree_palm_taipei.obj"
                            elif t_roll < 7:
                                t_obj = "tree_banyan_assembly.obj"
                            elif t_roll < 9:
                                t_obj = "tree_camphor_tall.obj"
                            else:
                                t_obj = "tree_palm_taipei.obj"
                            place(t_obj, tx, mesh_y(tx, tz) + lift + sw_h, tz, rot_y=yaw, scale=sc)
                            add_solid(tx, tz, 0.026)
                s += tree_step
            acc_tree = s - seg_len

            # Median planter hedges + royal palms on wide divided boulevards
            if has_med:
                s = acc_hedge
                while s <= seg_len:
                    px, pz = ax + ux * s, az + uz * s
                    if not _near_river(px, pz) and not in_any_apron(px, pz, 0.03) and claim_spot(px, pz, 0.05):
                        mh = _hash_u32(r_idx, i, int(s * 31) + 5)
                        if (mh % 3) == 0:
                            place("tree_palm_taipei.obj", px, mesh_y(px, pz) + lift + 0.0035, pz, rot_y=float(mh % 360), scale=0.95 + 0.16 * ((mh >> 8) & 0xFF) / 255.0)
                        else:
                            place("planter_hedge_unit.obj", px, mesh_y(px, pz) + lift + 0.0035, pz, rot_y=rot_dir)
                    s += hedge_step
                acc_hedge = s - seg_len

            # YouBike 2.0 docks (plus fallback shelters only when real OSM transit_data is absent)
            s = acc_sh
            while s <= seg_len:
                px, pz = ax + ux * s, az + uz * s
                if not _near_river(px, pz) and not in_any_apron(px, pz, 0.06):
                    h = _hash_u32(r_idx, i, int(s * 10))
                    side = 1.0 if (h & 1) == 0 else -1.0
                    sx = px + rx * side * (hw + 0.024)
                    sz = pz + rz * side * (hw + 0.024)
                    if not inside_building(sx, sz) and not in_any_carriageway(sx, sz, 0.004) and not cam_blocked(sx, sz, 0.04) and not hits_solid(sx, sz, 0.032) and claim_spot(sx, sz, 0.12):
                        if transit_data is None:
                            u_obj = "youbike_rack_unit.obj" if (h % 4 == 0) else "bus_shelter_unit.obj"
                            place(u_obj, sx, mesh_y(sx, sz) + lift + sw_h, sz, rot_y=_rot_neg_z(-side * rx, -side * rz))
                            add_solid(sx, sz, 0.035)
                        elif (h % 4 == 0):
                            place("youbike_rack_unit.obj", sx, mesh_y(sx, sz) + lift + sw_h, sz, rot_y=_rot_neg_z(-side * rx, -side * rz))
                            add_solid(sx, sz, 0.024)
                s += shelter_step
            acc_sh = s - seg_len

            # Distributed vehicles (taxis, sedans, SUVs, buses, scooters) respecting Taiwan right-hand & one-way rules
            s = acc_veh
            while s <= seg_len:
                px, pz = ax + ux * s, az + uz * s
                if not _near_river(px, pz) and not in_any_apron(px, pz, 0.08):
                    h = _hash_u32(r_idx, i, int(s * 50) + 19)
                    v_obj = ("sedan_taxi_taipei.obj", "sedan_car_taipei.obj", "suv_van_taipei.obj", "scooter_taipei.obj", "city_bus_taipei.obj")[h % 5]
                    if v_obj == "city_bus_taipei.obj" and hw < 0.095:
                        v_obj = "suv_van_taipei.obj"
                    is_outer_only = v_obj in ("city_bus_taipei.obj", "scooter_taipei.obj")
                    if oneway:
                        # Oneway OSM polylines run forward (+ux, +uz) -> ALWAYS rot_dir!
                        v_rot = rot_dir
                        if hw >= 0.050:
                            t_off = hw * 0.60 if is_outer_only else hw * (-0.60, 0.0, 0.60)[(h >> 4) % 3]
                        elif hw >= 0.033:
                            t_off = hw * 0.42 if is_outer_only else hw * (-0.42, 0.42)[(h >> 4) & 1]
                        else:
                            t_off = 0.0
                    else:
                        # Two-way Taiwan right-hand traffic: side=+1 -> +rx (right of +u), side=-1 -> -rx (right of -u)
                        side = 1.0 if (h & 1) == 0 else -1.0
                        v_rot = rot_dir if side > 0 else rot_rev
                        if hw >= 0.065:
                            t_off = side * hw * (0.72 if is_outer_only else (0.72 if ((h >> 4) & 1) == 0 else 0.28))
                        else:
                            t_off = side * hw * 0.48
                    vx = px + rx * t_off
                    vz = pz + rz * t_off
                    bus_ok = True
                    if v_obj == "city_bus_taipei.obj":
                        if (hits_solid(vx + ux * 0.042, vz + uz * 0.042, 0.024)
                                or hits_solid(vx - ux * 0.042, vz - uz * 0.042, 0.024)
                                or in_any_apron(vx + ux * 0.042, vz + uz * 0.042, 0.04)
                                or in_any_apron(vx - ux * 0.042, vz - uz * 0.042, 0.04)):
                            bus_ok = False
                    if bus_ok and not in_drive_corridor(vx, vz, 0.030) and not cam_blocked(vx, vz, 0.035) and not hits_solid(vx, vz, 0.028) and claim_spot(vx, vz, 0.07):
                        place(v_obj, vx, mesh_y(vx, vz) + lift, vz, rot_y=v_rot)
                        add_solid(vx, vz, 0.028 if v_obj != "city_bus_taipei.obj" else 0.042)
                s += vehicle_step
            acc_veh = s - seg_len

            # Dedicated fire-hydrant spacing per hydrant_spacing_m (registers 5 m Art. 111 no-parking zone)
            s = acc_hyd
            while s <= seg_len:
                px, pz = ax + ux * s, az + uz * s
                if not _near_river(px, pz) and not in_any_apron(px, pz, 0.04):
                    hh = _hash_u32(r_idx, i, int(s * 17) + 37)
                    side = 1.0 if (hh & 1) == 0 else -1.0
                    hx_p = px + rx * side * (hw + 0.020)
                    hz_p = pz + rz * side * (hw + 0.020)
                    if (not inside_building(hx_p, hz_p) and not in_any_carriageway(hx_p, hz_p, 0.004)
                            and not cam_blocked(hx_p, hz_p, 0.015) and not hits_solid(hx_p, hz_p, 0.014)
                            and claim_spot(hx_p, hz_p, 0.06)):
                        place("hydrant_taipei.obj", hx_p, mesh_y(hx_p, hz_p) + lift + sw_h, hz_p, rot_y=rot_dir)
                        add_solid(hx_p, hz_p, 0.014)
                        add_no_park(hx_p, hz_p, 0.050)
                s += hydrant_step
            acc_hyd = s - seg_len

            # Periodic sidewalk bins / utility boxes / postboxes / parked scooter rows
            s = acc_ut
            while s <= seg_len:
                px, pz = ax + ux * s, az + uz * s
                if not _near_river(px, pz) and not in_any_apron(px, pz, 0.04):
                    h = _hash_u32(r_idx, i, int(s * 20) + 73)
                    side = 1.0 if (h & 1) == 0 else -1.0
                    u_obj = ("trash_bin_taipei.obj", "utility_box_taipei.obj", "postbox_taipei.obj", "scooter_row_taipei.obj")[h % 4]
                    if u_obj == "scooter_row_taipei.obj":
                        ux_p = px + rx * side * (hw + 0.016)
                        uz_p = pz + rz * side * (hw + 0.016)
                        if (not inside_building(ux_p, uz_p) and not in_any_carriageway(ux_p, uz_p, 0.008)
                                and not in_no_park_zone(ux_p, uz_p)
                                and not cam_blocked(ux_p, uz_p, 0.018) and not hits_solid(ux_p, uz_p, 0.025)
                                and claim_spot(ux_p, uz_p, 0.06)):
                            place(u_obj, ux_p, mesh_y(ux_p, uz_p) + lift + sw_h, uz_p, rot_y=_rot_neg_z(-side * rx, -side * rz))
                            add_solid(ux_p, uz_p, 0.025)
                    else:
                        ux_p = px + rx * side * (hw + 0.022)
                        uz_p = pz + rz * side * (hw + 0.022)
                        if (not inside_building(ux_p, uz_p) and not in_any_carriageway(ux_p, uz_p, 0.004)
                                and not cam_blocked(ux_p, uz_p, 0.015) and not hits_solid(ux_p, uz_p, 0.014)
                                and claim_spot(ux_p, uz_p, 0.06)):
                            place(u_obj, ux_p, mesh_y(ux_p, uz_p) + lift + sw_h, uz_p, rot_y=rot_dir)
                            add_solid(ux_p, uz_p, 0.014)
                s += utility_step
            acc_ut = s - seg_len

            # Periodic MOTC regulatory/warning road signs along cls>=2 sidewalks
            s = acc_sign
            while s <= seg_len:
                px, pz = ax + ux * s, az + uz * s
                if not _near_river(px, pz) and not in_any_apron(px, pz, 0.05):
                    hs = _hash_u32(r_idx, i, int(s * 13) + 197)
                    side = 1.0 if (hs & 1) == 0 else -1.0
                    sx_p = px + rx * side * (hw + 0.018)
                    sz_p = pz + rz * side * (hw + 0.018)
                    if (not inside_building(sx_p, sz_p) and not in_any_carriageway(sx_p, sz_p, 0.004)
                            and not in_drive_corridor(sx_p, sz_p, 0.018)
                            and not cam_blocked(sx_p, sz_p, 0.014) and not hits_solid(sx_p, sz_p, 0.010)
                            and claim_spot(sx_p, sz_p, 0.06)):
                        if oneway and (hs % 4) == 0:
                            rs_obj = "sign_oneway_tw.obj"
                        elif rw.hw_class >= 4 and (hs % 7) == 0:
                            rs_obj = "speed_camera_tw.obj"
                        elif rw.hw_class >= 3:
                            rs_obj = ("sign_speed_50_tw.obj", "sign_no_parking_tw.obj", "sign_warn_signal_tw.obj")[hs % 3]
                        else:
                            rs_obj = "sign_no_parking_tw.obj"
                        # Front face (-Z) ALWAYS faces approaching drivers in that lane!
                        face_dx, face_dz = (-ux, -uz) if (oneway or side > 0) else (ux, uz)
                        place(rs_obj, sx_p, mesh_y(sx_p, sz_p) + lift + sw_h, sz_p,
                              rot_y=_rot_neg_z(face_dx, face_dz))
                        add_solid(sx_p, sz_p, 0.010)
                        road_signs_placed += 1
                s += sign_step
            acc_sign = s - seg_len

    # 2b. Real OSM Taipei MRT entrances, dedicated bus-lane island stations, bus shelters & smart E-paper poles
    if transit_data is not None:
        _, mrt_entrances, bus_stops, bus_stations = transit_data
        rd_cell = 0.35
        rd_grid: dict[tuple[int, int], list[tuple[float, float, float, float, int, int, float, bool]]] = {}
        for rw in roads:
            if rw.is_tunnel or rw.layer > 0 or (rw.flags & 1) != 0 or rw.hw_class < 2:
                continue
            pts_r = rw.pts_xz
            sw3d = has_3d_sidewalk(rw)
            for i in range(len(pts_r) - 1):
                ax, az = pts_r[i]
                bx, bz = pts_r[i + 1]
                mnx, mxx = min(ax, bx) - 0.10, max(ax, bx) + 0.10
                mnz, mxz = min(az, bz) - 0.10, max(az, bz) + 0.10
                for gx in range(int(math.floor(mnx / rd_cell)), int(math.floor(mxx / rd_cell)) + 1):
                    for gz in range(int(math.floor(mnz / rd_cell)), int(math.floor(mxz / rd_cell)) + 1):
                        rd_grid.setdefault((gx, gz), []).append((ax, az, bx, bz, rw.hw_class, rw.flags, rw.width_m, sw3d))

        def nearest_road(px: float, pz: float, max_d: float = 0.30):
            gx, gz = int(math.floor(px / rd_cell)), int(math.floor(pz / rd_cell))
            best = None
            best_d = max_d
            for dx_i in (-1, 0, 1):
                for dz_i in (-1, 0, 1):
                    for ax, az, bx, bz, hwc, flg, wm, sw3d in rd_grid.get((gx + dx_i, gz + dz_i), ()):
                        dx, dz = bx - ax, bz - az
                        l2 = dx * dx + dz * dz
                        if l2 < 1e-8:
                            continue
                        t = max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / l2))
                        qx, qz = ax + dx * t, az + dz * t
                        d = math.hypot(px - qx, pz - qz)
                        if d < best_d:
                            best_d = d
                            slen = math.sqrt(l2)
                            ux, uz = dx / slen, dz / slen
                            best = (d, qx, qz, ux, uz, hwc, flg, wm, sw3d)
            return best

        # Varied underground MRT exits: curved glass vault, modern box pavilion, open granite stairwell & accessible glass elevator
        mrt_exit_counts = {"vault": 0, "box": 0, "open": 0, "elevator": 0}
        for ei_m, ent in enumerate(mrt_entrances):
            ex, ez = ent.pos_xz
            if inside_building(ex, ez) or in_any_carriageway(ex, ez, 0.005) or cam_blocked(ex, ez, 0.04) or _near_river(ex, ez):
                continue
            hit = nearest_road(ex, ez, max_d=0.45)
            rot = 0.0
            rot_face_rd = 0.0
            ux_e, uz_e = 1.0, 0.0
            y_e = mesh_y(ex, ez)
            wm_e = 16.0
            if hit is not None:
                _, qx_e, qz_e, ux_e, uz_e, _, _, wm_e, sw3d = hit
                rx_e, rz_e = -uz_e, ux_e
                side_e = 1.0 if ((ex - qx_e) * rx_e + (ez - qz_e) * rz_e) >= 0.0 else -1.0
                rot = _rot_pos_x(ux_e, uz_e)
                rot_face_rd = _rot_neg_z(-side_e * rx_e, -side_e * rz_e)
                if sw3d:
                    y_e += 0.0015
            if not claim_spot(ex, ez, 0.045):
                continue
            he = _hash_u32(ei_m, int(ex * 100), int(ez * 100))
            if getattr(ent, "is_elevator", False):
                place("mrt_exit_elevator.obj", ex, y_e, ez, rot_y=rot_face_rd)
                add_solid(ex, ez, 0.020)
                mrt_exit_counts["elevator"] += 1
            else:
                lcol_e = getattr(ent, "line_color", "")
                if wm_e < 14.0 or (he % 4) == 0:
                    ex_obj = "mrt_exit_open_stair.obj"
                    mrt_exit_counts["open"] += 1
                elif lcol_e in ("red", "green", "yellow") or (he % 3) == 1:
                    ex_obj = "mrt_exit_box_canopy.obj"
                    mrt_exit_counts["box"] += 1
                else:
                    ex_obj = "mrt_entrance_canopy.obj"
                    mrt_exit_counts["vault"] += 1
                place(ex_obj, ex, y_e, ez, rot_y=rot)
                add_solid(ex, ez, 0.035)
                # Adjacent accessible glass elevator kiosk at wheelchair=yes exits on wide corridors
                if getattr(ent, "wheelchair", "") == "yes" and wm_e >= 16.0:
                    elx, elz = ex + ux_e * 0.048, ez + uz_e * 0.048
                    if (not inside_building(elx, elz) and not in_any_carriageway(elx, elz, 0.005)
                            and not cam_blocked(elx, elz, 0.03) and not hits_solid(elx, elz, 0.018)
                            and claim_spot(elx, elz, 0.035)):
                        place("mrt_exit_elevator.obj", elx, y_e, elz, rot_y=rot_face_rd)
                        add_solid(elx, elz, 0.018)
                        mrt_exit_counts["elevator"] += 1

        # Grounded pedestrian overpass stair towers at free layer==1 skybridge terminal endpoints
        overpass_stairs_placed = 0
        if skybridge_terminals:
            for sbx, sbz, sux, suz, _cov in skybridge_terminals:
                tx_s, tz_s = sbx + sux * 0.032, sbz + suz * 0.032
                if (inside_building(tx_s, tz_s) or in_any_carriageway(tx_s, tz_s, 0.004)
                        or in_drive_corridor(tx_s, tz_s, 0.025) or cam_blocked(tx_s, tz_s, 0.04)
                        or _near_river(tx_s, tz_s) or hits_solid(tx_s, tz_s, 0.024)
                        or not claim_spot(tx_s, tz_s, 0.05)):
                    continue
                # Top deck (+X) connects to bridge end; stairs descend outward (-X -> +sux, +suz)
                place("overpass_stair_tower.obj", tx_s, mesh_y(tx_s, tz_s), tz_s, rot_y=_rot_pos_x(-sux, -suz))
                add_solid(tx_s, tz_s, 0.026)
                overpass_stairs_placed += 1

        # Real OSM pedestrian underpass portals (人行地下道)
        underpasses_placed = 0
        if underpass_portals:
            for up in underpass_portals:
                ux_p, uz_p = up.pos_xz
                dux, duz = up.dir_xz
                if (inside_building(ux_p, uz_p) or in_any_carriageway(ux_p, uz_p, 0.004)
                        or in_drive_corridor(ux_p, uz_p, 0.025) or cam_blocked(ux_p, uz_p, 0.04)
                        or _near_river(ux_p, uz_p) or hits_solid(ux_p, uz_p, 0.024)
                        or not claim_spot(ux_p, uz_p, 0.05)):
                    continue
                hit_u = nearest_road(ux_p, uz_p, max_d=0.35)
                y_u = mesh_y(ux_p, uz_p) + (0.0015 if (hit_u is not None and hit_u[8]) else 0.0)
                place("ped_underpass_entry.obj", ux_p, y_u, uz_p, rot_y=_rot_pos_x(-dux, -duz))
                add_solid(ux_p, uz_p, 0.028)
                underpasses_placed += 1
        print(
            f"[street_detail] transit: mrt_exits(vault={mrt_exit_counts['vault']},box={mrt_exit_counts['box']},"
            f"open={mrt_exit_counts['open']},elevator={mrt_exit_counts['elevator']}), "
            f"overpass_stairs={overpass_stairs_placed}, underpasses={underpasses_placed}"
        )

        # Bus stations (major terminals/hubs -> long-corridor bus island canopy)
        for bs in bus_stations:
            bx, bz = bs.pos_xz
            if inside_building(bx, bz) or cam_blocked(bx, bz, 0.06) or _near_river(bx, bz):
                continue
            hit = nearest_road(bx, bz, max_d=0.50)
            rot = _rot_pos_x(hit[3], hit[4]) if hit is not None else 0.0
            place("bus_island_station.obj", bx, mesh_y(bx, bz), bz, rot_y=rot)
            add_solid(bx, bz, 0.038)

        # Real OSM bus stops (median bus-lane islands vs curbside shelters vs smart E-paper poles)
        island_max = 120 if profile == "showcase" else 600
        stop_cap = 1100 if profile == "showcase" else len(bus_stops)
        islands_placed = 0
        for st_i, stop in enumerate(bus_stops):
            if st_i >= stop_cap:
                break
            sx, sz = stop.pos_xz
            if inside_building(sx, sz) or cam_blocked(sx, sz, 0.03) or _near_river(sx, sz):
                continue
            hit = nearest_road(sx, sz, max_d=0.25)
            if hit is None:
                continue
            d_rd, qx, qz, ux, uz, hwc, flg, wm, sw3d = hit
            rx, rz = -uz, ux
            side_dot = (sx - qx) * rx + (sz - qz) * rz
            side = 1.0 if side_dot >= 0.0 else -1.0
            rot_along = _rot_pos_x(ux, uz)
            rot_face_rd = _rot_neg_z(-side * rx, -side * rz)

            # Dedicated bus-lane median island station on dual-carriageway arterials
            if ((flg & 4) != 0 and hwc in (3, 4, 5) and d_rd <= 0.048 and not in_any_apron(qx, qz, 0.06)
                    and islands_placed < island_max and claim_spot(qx, qz, 0.22)):
                place("bus_island_station.obj", qx, mesh_y(qx, qz), qz, rot_y=rot_along)
                islands_placed += 1
                continue

            # Curbside bus shelter + smart E-paper pole (or smart pole alone on narrower streets)
            y_sw = mesh_y(sx, sz) + (0.0015 if sw3d else 0.0)
            if stop.has_shelter or hwc >= 3:
                if claim_spot(sx, sz, 0.14) and not hits_solid(sx, sz, 0.030):
                    place("bus_shelter_unit.obj", sx, y_sw, sz, rot_y=rot_face_rd)
                    place("bus_stop_pole.obj", sx + ux * 0.030, y_sw, sz + uz * 0.030, rot_y=rot_face_rd)
                    add_solid(sx, sz, 0.035)
            else:
                if claim_spot(sx, sz, 0.08):
                    place("bus_stop_pole.obj", sx, y_sw, sz, rot_y=rot_face_rd)
                    add_solid(sx, sz, 0.012)

    # 2c. Generic residential alley streetlamps & parked scooters (full profile, even city-wide stride)
    if profile == "full":
        alley_roads = [
            (r_i, rw)
            for r_i, rw in enumerate(roads)
            if not rw.is_tunnel and rw.hw_class == 1 and rw.layer == 0 and (rw.flags & 1) == 0 and len(rw.pts_xz) >= 2
        ]
        # Deterministic scatter so all 12 districts receive lamps & scooters before hitting the cap
        alley_roads.sort(key=lambda t: (t[0] * 7919) % 100003)
        alley_lamps = 0
        alley_scooters = 0
        max_alley_lamps = 12000
        max_alley_scooters = 9000
        for r_idx, rw in alley_roads:
            if alley_lamps >= max_alley_lamps and alley_scooters >= max_alley_scooters:
                break
            pts = rw.pts_xz
            hw = max(0.024, (rw.width_m * 0.5) / 100.0)
            acc_l = 0.08
            acc_sc = 0.06
            flip = r_idx & 1
            for i in range(len(pts) - 1):
                ax, az = pts[i]
                bx, bz = pts[i + 1]
                dx, dz = bx - ax, bz - az
                seg_len = math.hypot(dx, dz)
                if seg_len < 0.02:
                    continue
                ux, uz = dx / seg_len, dz / seg_len
                rx, rz = -uz, ux
                rot_dir = _rot_pos_x(ux, uz)
                rot_rev = _rot_pos_x(-ux, -uz)
                s = acc_l
                while s <= seg_len and alley_lamps < max_alley_lamps:
                    px, pz = ax + ux * s, az + uz * s
                    side = 1.0 if ((flip + int(s * 10)) & 1) == 0 else -1.0
                    lx, lz = px + rx * side * (hw * 0.80), pz + rz * side * (hw * 0.80)
                    if (not _near_river(lx, lz) and not in_any_apron(lx, lz)
                            and not inside_building(lx, lz) and not in_any_carriageway(lx, lz, 0.002)
                            and not cam_blocked(lx, lz, 0.015) and claim_spot(lx, lz, 0.06)):
                        place("street_lamp_assembly.obj", lx, mesh_y(lx, lz) + road_lift, lz,
                              rot_y=_rot_neg_z(-side * rx, -side * rz), scale=0.68)
                        add_solid(lx, lz, 0.014)
                        alley_lamps += 1
                    s += 0.42
                acc_l = s - seg_len

                s = acc_sc
                while s <= seg_len and alley_scooters < max_alley_scooters:
                    px, pz = ax + ux * s, az + uz * s
                    side = -1.0 if ((flip + int(s * 10)) & 1) == 0 else 1.0
                    want_row = ((r_idx + int(s * 10)) % 3 == 0)
                    placed_sc = False
                    if want_row:
                        rx_p, rz_p = px + rx * side * (hw + 0.012), pz + rz * side * (hw + 0.012)
                        if (not _near_river(rx_p, rz_p) and not in_any_apron(rx_p, rz_p)
                                and not inside_building(rx_p, rz_p) and not in_any_carriageway(rx_p, rz_p, 0.006)
                                and not in_no_park_zone(rx_p, rz_p)
                                and not cam_blocked(rx_p, rz_p, 0.018) and not hits_solid(rx_p, rz_p, 0.024)
                                and claim_spot(rx_p, rz_p, 0.055)):
                            place("scooter_row_taipei.obj", rx_p, mesh_y(rx_p, rz_p) + road_lift, rz_p,
                                  rot_y=_rot_neg_z(-side * rx, -side * rz))
                            add_solid(rx_p, rz_p, 0.024)
                            alley_scooters += 1
                            placed_sc = True
                    if not placed_sc and hw >= 0.030:
                        sx_p, sz_p = px + rx * side * (hw - 0.006), pz + rz * side * (hw - 0.006)
                        if (not _near_river(sx_p, sz_p) and not in_any_apron(sx_p, sz_p)
                                and not inside_building(sx_p, sz_p) and not in_no_park_zone(sx_p, sz_p)
                                and not cam_blocked(sx_p, sz_p, 0.015)
                                and not hits_solid(sx_p, sz_p, 0.014) and claim_spot(sx_p, sz_p, 0.045)):
                            ow_al = (rw.flags & 2) != 0
                            place("scooter_taipei.obj", sx_p, mesh_y(sx_p, sz_p) + road_lift, sz_p,
                                  rot_y=rot_dir if (ow_al or side > 0) else rot_rev)
                            add_solid(sx_p, sz_p, 0.012)
                            alley_scooters += 1
                    s += 0.32
                acc_sc = s - seg_len

    # 2d. Generic city-wide subtropical park canopy across ALL 1,584 real OSM park polygons
    park_trees = 0
    if park_polys:
        from .landmarks import is_excluded_from_park_trees
        rd_c = 0.25
        clr_grid: dict[tuple[int, int], list[tuple[float, float, float, float, float]]] = {}
        def _reg_seg(ax: float, az: float, bx: float, bz: float, pad_m: float) -> None:
            pad_w = pad_m * 0.01
            gx0 = int(math.floor((min(ax, bx) - pad_w) / rd_c))
            gx1 = int(math.floor((max(ax, bx) + pad_w) / rd_c))
            gz0 = int(math.floor((min(az, bz) - pad_w) / rd_c))
            gz1 = int(math.floor((max(az, bz) + pad_w) / rd_c))
            for gz in range(gz0, gz1 + 1):
                for gx in range(gx0, gx1 + 1):
                    clr_grid.setdefault((gx, gz), []).append((ax, az, bx, bz, pad_w))
        for rw in roads:
            if rw.is_tunnel or rw.layer > 0 or (rw.flags & 1) != 0:
                continue
            pad_m = max(4.5, rw.width_m * 0.5 + 3.0)
            for i in range(len(rw.pts_xz) - 1):
                _reg_seg(rw.pts_xz[i][0], rw.pts_xz[i][1], rw.pts_xz[i + 1][0], rw.pts_xz[i + 1][1], pad_m)
        if cycleways:
            for cw in cycleways:
                for i in range(len(cw.pts_xz) - 1):
                    _reg_seg(cw.pts_xz[i][0], cw.pts_xz[i][1], cw.pts_xz[i + 1][0], cw.pts_xz[i + 1][1], 5.5)

        def _near_any_road(px: float, pz: float) -> bool:
            gx, gz = int(math.floor(px / rd_c)), int(math.floor(pz / rd_c))
            for ax, az, bx, bz, pw in clr_grid.get((gx, gz), ()):
                ex, ez = bx - ax, bz - az
                l2 = ex * ex + ez * ez
                if l2 < 1e-8:
                    continue
                t = max(0.0, min(1.0, ((px - ax) * ex + (pz - az) * ez) / l2))
                if math.hypot(px - (ax + t * ex), pz - (az + t * ez)) < pw:
                    return True
            return False

        w_grid: dict[tuple[int, int], list[tuple[float, float, float, float, list[tuple[float, float]]]]] = {}
        if water_polys:
            for wp in water_polys:
                if len(wp) < 3:
                    continue
                xs = [q[0] for q in wp]
                zs = [q[1] for q in wp]
                wb0, wb1, wb2, wb3 = min(xs), min(zs), max(xs), max(zs)
                ent = (wb0, wb1, wb2, wb3, wp)
                for gz in range(int(math.floor(wb1)), int(math.floor(wb3)) + 1):
                    for gx in range(int(math.floor(wb0)), int(math.floor(wb2)) + 1):
                        w_grid.setdefault((gx, gz), []).append(ent)

        def _in_water(px: float, pz: float) -> bool:
            return any(
                wb0 <= px <= wb2 and wb1 <= pz <= wb3 and _point_in_poly_2d(px, pz, wp)
                for wb0, wb1, wb2, wb3, wp in w_grid.get((int(math.floor(px)), int(math.floor(pz))), ())
            )

        def _near_water(px: float, pz: float, pad: float = 0.025) -> bool:
            if _in_water(px, pz):
                return True
            return (
                _in_water(px + pad, pz)
                or _in_water(px - pad, pz)
                or _in_water(px, pz + pad)
                or _in_water(px, pz - pad)
            )

        park_order = [(i, abs(signed_area_2d(poly)), poly) for i, poly in enumerate(park_polys) if len(poly) >= 3]
        park_order.sort(key=lambda t: -t[1])
        max_park_trees = 3800 if profile == "showcase" else 24000
        round1_limit = 8 if profile == "showcase" else 22
        max_per_park = 95 if profile == "showcase" else 320
        park_trees = 0
        grid_step = 0.17

        # Prepare valid parks with sqrt-weighted caps and deterministically shuffled cell grids
        park_states: list[tuple[int, int, float, float, float, float, list[tuple[float, float]], list[tuple[int, int]]]] = []
        for p_idx, p_area, poly in park_order:
            xs = [q[0] for q in poly]
            zs = [q[1] for q in poly]
            px0, px1 = min(xs), max(xs)
            pz0, pz1 = min(zs), max(zs)
            if (px1 - px0) < 0.12 or (pz1 - pz0) < 0.12:
                continue
            ix0 = int(math.floor(px0 / grid_step))
            ix1 = int(math.floor(px1 / grid_step))
            iz0 = int(math.floor(pz0 / grid_step))
            iz1 = int(math.floor(pz1 / grid_step))
            per_park_cap = max(3, min(max_per_park, int(math.sqrt(p_area) * 42.0)))
            cells = [(ix, iz) for iz in range(iz0, iz1 + 1) for ix in range(ix0, ix1 + 1)]
            cells.sort(key=lambda c: _hash_u32(p_idx, c[0], c[1]))
            park_states.append((p_idx, per_park_cap, px0, px1, pz0, pz1, poly, cells))

        placed_per_park: dict[int, int] = {}
        cursor_per_park: dict[int, int] = {}
        park_pavilions: set[int] = set()
        park_benches = 0
        park_lamps = 0

        def _fill_park_round(limit_per_park: int | None) -> None:
            nonlocal park_trees, park_benches, park_lamps
            for p_idx, per_park_cap, px0, px1, pz0, pz1, poly, cells in park_states:
                if park_trees >= max_park_trees:
                    break
                target = per_park_cap if limit_per_park is None else min(per_park_cap, limit_per_park)
                per_park = placed_per_park.get(p_idx, 0)
                cur = cursor_per_park.get(p_idx, 0)
                while cur < len(cells) and per_park < target and park_trees < max_park_trees:
                    ix, iz = cells[cur]
                    cur += 1
                    h = _hash_u32(p_idx, ix, iz)
                    tx = (ix + 0.2 + 0.6 * ((h & 0xFF) / 255.0)) * grid_step
                    tz = (iz + 0.2 + 0.6 * (((h >> 8) & 0xFF) / 255.0)) * grid_step
                    if not (px0 <= tx <= px1 and pz0 <= tz <= pz1):
                        continue
                    if not _point_in_poly_2d(tx, tz, poly):
                        continue
                    # Gentle organic grove/lawn modulation for sunlit clearings amidst dense shady groves
                    if (math.sin(tx * 1.9 + tz * 1.1) + math.cos(tx * 1.3 - tz * 2.1)) < -0.82:
                        continue
                    if is_excluded_from_park_trees(tx, tz) or _near_water(tx, tz, 0.025) or _near_any_road(tx, tz):
                        continue
                    if inside_building(tx, tz) or cam_blocked(tx, tz, 0.06) or not claim_spot(tx, tz, 0.11):
                        continue
                    # Place 1 traditional Taiwanese park pavilion in larger parks
                    if p_idx not in park_pavilions and (px1 - px0) * (pz1 - pz0) > 0.12 and not _near_water(tx, tz, 0.05):
                        place("park_pavilion_unit.obj", tx, mesh_y(tx, tz), tz, rot_y=float((h >> 20) % 360))
                        park_pavilions.add(p_idx)
                        per_park += 1
                        continue
                    sc = 0.85 + 0.60 * (((h >> 16) & 0xFF) / 255.0)
                    yaw = float((h >> 20) % 360)
                    pt_mod = (h >> 12) % 10
                    pt_obj = "tree_banyan_assembly.obj" if pt_mod < 6 else ("tree_camphor_tall.obj" if pt_mod < 9 else "tree_palm_taipei.obj")
                    place(pt_obj, tx, mesh_y(tx, tz), tz, rot_y=yaw, scale=sc)
                    park_trees += 1
                    per_park += 1
                    if (h % 9) == 0 and park_benches < (600 if profile == "showcase" else 2200):
                        bx_p, bz_p = tx + 0.045, tz + 0.025
                        if not inside_building(bx_p, bz_p) and not _near_water(bx_p, bz_p, 0.02) and not _near_any_road(bx_p, bz_p):
                            place("park_bench_taipei.obj", bx_p, mesh_y(bx_p, bz_p), bz_p, rot_y=yaw)
                            park_benches += 1
                    elif (h % 11) == 0 and park_lamps < (500 if profile == "showcase" else 1800):
                        lx_p, lz_p = tx - 0.042, tz + 0.025
                        if not inside_building(lx_p, lz_p) and not _near_water(lx_p, lz_p, 0.02) and not _near_any_road(lx_p, lz_p):
                            place("park_lamp_globe.obj", lx_p, mesh_y(lx_p, lz_p), lz_p, rot_y=yaw)
                            park_lamps += 1
                placed_per_park[p_idx] = per_park
                cursor_per_park[p_idx] = cur

        # Round 1 guarantees EVERY urban/neighborhood park gets shade trees before mega-parks top up
        _fill_park_round(round1_limit)
        _fill_park_round(None)

    # Build shared O(1) street-corridor grid once for both Section 2f (civic) and Section 2e (commercial zoning)
    corr_cell = 0.30
    corridor_grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]] = {}
    if all_buildings:
        for rw in roads:
            if rw.is_tunnel or rw.layer > 0 or (rw.flags & 1) != 0 or rw.hw_class < 1 or rw.hw_class > 4:
                continue
            hw_r = max(0.030, (rw.width_m * 0.5) / 100.0)
            pad_cr = hw_r + 0.19
            pts_cr = rw.pts_xz
            for i in range(len(pts_cr) - 1):
                ax, az = pts_cr[i]
                bx, bz = pts_cr[i + 1]
                sdx, sdz = bx - ax, bz - az
                l2 = sdx * sdx + sdz * sdz
                if l2 < 1e-10:
                    continue
                inv_l2 = 1.0 / l2
                gx0 = int(math.floor((min(ax, bx) - pad_cr) / corr_cell))
                gx1 = int(math.floor((max(ax, bx) + pad_cr) / corr_cell))
                gz0 = int(math.floor((min(az, bz) - pad_cr) / corr_cell))
                gz1 = int(math.floor((max(az, bz) + pad_cr) / corr_cell))
                entry = (ax, az, sdx, sdz, inv_l2, hw_r)
                for gz in range(gz0, gz1 + 1):
                    for gx in range(gx0, gx1 + 1):
                        corridor_grid.setdefault((gx, gz), []).append(entry)

    def _find_street_frontage(b: BuildingFootprint):
        bx_c, bz_c = b.center_xz
        segs = corridor_grid.get((int(math.floor(bx_c / corr_cell)), int(math.floor(bz_c / corr_cell))))
        if not segs:
            return None
        poly = b.poly_xz
        n_p = len(poly)
        if n_p < 3:
            return None
        best_res = None
        best_dot = 0.30
        for ei in range(n_p):
            p0x, p0z = poly[ei]
            p1x, p1z = poly[(ei + 1) % n_p]
            ex, ez = p1x - p0x, p1z - p0z
            elen = math.hypot(ex, ez)
            if elen < 0.035 or elen > 0.80:
                continue
            fx_e, fz_e = ex / elen, ez / elen
            nx_e, nz_e = fz_e, -fx_e
            emx, emz = 0.5 * (p0x + p1x), 0.5 * (p0z + p1z)
            if (emx - bx_c) * nx_e + (emz - bz_c) * nz_e < 0.0:
                nx_e, nz_e = -nx_e, -nz_e
            for ax, az, sdx, sdz, inv_l2, hw_r in segs:
                t = ((emx - ax) * sdx + (emz - az) * sdz) * inv_l2
                if t < 0.0:
                    t = 0.0
                elif t > 1.0:
                    t = 1.0
                rx_q = (ax + t * sdx) - emx
                rz_q = (az + t * sdz) - emz
                d2 = rx_q * rx_q + rz_q * rz_q
                lim = hw_r + 0.22
                if d2 < lim * lim and d2 > 1e-8:
                    dot = (rx_q * nx_e + rz_q * nz_e) / math.sqrt(d2)
                    if dot > best_dot:
                        best_dot = dot
                        best_res = (emx, emz, nx_e, nz_e, fx_e, fz_e, elen, hw_r)
        return best_res

    def _add_pt(grid: dict[tuple[int, int], list[tuple[float, float]]], cell_sz: float, x: float, z: float) -> None:
        grid.setdefault((int(math.floor(x / cell_sz)), int(math.floor(z / cell_sz))), []).append((x, z))

    def _has_pt_within(grid: dict[tuple[int, int], list[tuple[float, float]]], cell_sz: float, x: float, z: float, r: float) -> bool:
        if not grid:
            return False
        r2 = r * r
        span = int(math.ceil(r / cell_sz))
        gx, gz = int(math.floor(x / cell_sz)), int(math.floor(z / cell_sz))
        for dz_i in range(-span, span + 1):
            for dx_i in range(-span, span + 1):
                bucket = grid.get((gx + dx_i, gz + dz_i))
                if not bucket:
                    continue
                for ox, oz in bucket:
                    ddx, ddz = x - ox, z - oz
                    if ddx * ddx + ddz * ddz < r2:
                        return True
        return False

    # 2f. Two-pass statutory civic facility placement & lower-bound backfill (before commercial zoning)
    civic_building_ids: set[int] = set()
    civic_pos_grid: dict[str, dict[tuple[int, int], list[tuple[float, float]]]] = {role: {} for role in civic_cfg}
    civic_stats: dict[str, list[int]] = {role: [0, 0, 0] for role in civic_cfg}  # [real, backfilled, props]
    civic_placed_grid: dict[str, dict[tuple[int, int], list[tuple[float, float]]]] = {role: {} for role in civic_cfg}

    def _place_civic_frontage(role: str, b: BuildingFootprint, dedup_w: float, is_backfill: bool) -> bool:
        nonlocal road_signs_placed
        fr = _find_street_frontage(b)
        if fr is None:
            return False
        emx, emz, nx_e, nz_e, fx_e, fz_e, _, _ = fr
        px_c, pz_c = emx + nx_e * 0.016, emz + nz_e * 0.016
        if _has_pt_within(civic_placed_grid[role], max(0.50, dedup_w), px_c, pz_c, dedup_w):
            return False
        if cam_blocked(px_c, pz_c, 0.04) or hits_solid(px_c, pz_c, 0.022):
            return False
        f_rot = _rot_neg_z(nx_e, nz_e)
        by0 = mesh_y(px_c, pz_c) + 0.001
        prop_name = str(civic_cfg[role]["prop"])
        place(prop_name, px_c, by0, pz_c, rot_y=f_rot)
        add_solid(px_c, pz_c, 0.028)
        _add_pt(civic_placed_grid[role], max(0.50, dedup_w), px_c, pz_c)
        civic_stats[role][2] += 1
        # Place MOTC '當心兒童/注意行人' warning sign beside every school gate
        if role == "school":
            wsx, wsz = emx + nx_e * 0.016 + fx_e * 0.045, emz + nz_e * 0.016 + fz_e * 0.045
            if (not inside_building(wsx, wsz) and not in_any_carriageway(wsx, wsz, 0.004)
                    and not in_drive_corridor(wsx, wsz, 0.018)
                    and not cam_blocked(wsx, wsz, 0.014) and not hits_solid(wsx, wsz, 0.010)):
                place("sign_warn_ped_tw.obj", wsx, mesh_y(wsx, wsz) + road_lift, wsz, rot_y=_rot_neg_z(nz_e, -nx_e))
                add_solid(wsx, wsz, 0.010)
                road_signs_placed += 1
        # Opportunistically park an ambulance parallel to the curb at hospitals & fire stations (right-hand flow)
        # Keep strictly clear of entrance solid radius (0.028 + 0.024 = 0.052): offset along facade by ±0.060
        if role in ("hospital", "fire_station"):
            placed_amb = False
            for f_sign in (1.0, -1.0):
                if placed_amb:
                    break
                for n_off in (0.034, 0.044):
                    amx = emx + nx_e * n_off + fx_e * (0.060 * f_sign)
                    amz = emz + nz_e * n_off + fz_e * (0.060 * f_sign)
                    if (not inside_building(amx, amz) and not in_any_carriageway(amx, amz, 0.003)
                            and not in_drive_corridor(amx, amz, 0.030) and not cam_blocked(amx, amz, 0.04)
                            and not hits_solid(amx, amz, 0.024) and claim_spot(amx, amz, 0.08)):
                        # In Taiwan right-hand traffic, when building faces outward (+nx, +nz), road lies at +n;
                        # curbside lane adjacent to building flows along (-nz, +nx).
                        amb_dx, amb_dz = -nz_e, nx_e
                        place("civic_ambulance_taipei.obj", amx, mesh_y(amx, amz) + road_lift, amz, rot_y=_rot_pos_x(amb_dx, amb_dz))
                        add_solid(amx, amz, 0.024)
                        placed_amb = True
                        break
        return True

    if all_buildings and civic_cfg:
        # Pass 1: real OSM civic ground truth
        for bi, b in enumerate(all_buildings):
            role = getattr(b, "civic_role", "")
            if role not in civic_cfg:
                continue
            civic_building_ids.add(bi)
            civic_stats[role][0] += 1
            _add_pt(civic_pos_grid[role], 1.0, b.center_xz[0], b.center_xz[1])
            dedup_w = meters_to_world(float(civic_cfg[role]["dedup_m"]))
            _place_civic_frontage(role, b, dedup_w, is_backfill=False)

        # Pass 2: statutory lower-bound backfill in dense cells lacking coverage
        for role, rcfg in civic_cfg.items():
            rad_w = meters_to_world(float(rcfg["service_radius_m"]))
            min_cb = int(rcfg["min_cell_buildings"])
            dedup_w = meters_to_world(float(rcfg["dedup_m"]))
            cov_cells: dict[tuple[int, int], list[int]] = {}
            for bi, b in enumerate(all_buildings):
                bx_c, bz_c = b.center_xz
                cov_cells.setdefault((int(math.floor(bx_c / rad_w)), int(math.floor(bz_c / rad_w))), []).append(bi)
            r_hash = _hash_u32(len(role), ord(role[0]), 59)
            for cell_k in sorted(cov_cells.keys()):
                bucket = cov_cells[cell_k]
                if len(bucket) < min_cb:
                    continue
                # Cell center coverage check
                ccx = (cell_k[0] + 0.5) * rad_w
                ccz = (cell_k[1] + 0.5) * rad_w
                if _has_pt_within(civic_pos_grid[role], 1.0, ccx, ccz, rad_w):
                    continue
                cands = [
                    bi for bi in bucket
                    if bi not in civic_building_ids and 8.0 <= all_buildings[bi].height_m <= 36.0 and len(all_buildings[bi].poly_xz) >= 3
                ]
                if not cands:
                    continue
                cands.sort(key=lambda idx: (round(abs(all_buildings[idx].height_m - 16.0), 1), _hash_u32(idx, r_hash, 13)))
                for bi in cands:
                    b = all_buildings[bi]
                    if _place_civic_frontage(role, b, dedup_w, is_backfill=True):
                        civic_building_ids.add(bi)
                        _add_pt(civic_pos_grid[role], 1.0, b.center_xz[0], b.center_xz[1])
                        civic_stats[role][1] += 1
                        break

    # 2e. City-wide street-corridor commercial storefronts, awnings, signs & balconies (O(1) empirical zoning scorer)
    corridor_facades = 0
    arch_counts: dict[str, int] = {a: 0 for a in comm_cfg}
    if all_buildings:
        transit_grid: dict[tuple[int, int], list[tuple[float, float]]] = {}
        if transit_data is not None:
            for grp in (transit_data[0], transit_data[1], transit_data[3]):
                for n in grp:
                    _add_pt(transit_grid, 1.5, n.pos_xz[0], n.pos_xz[1])
        park_grid: dict[tuple[int, int], list[tuple[float, float]]] = {}
        if park_polys:
            for pp in park_polys:
                if len(pp) >= 3:
                    _add_pt(park_grid, 1.5, sum(q[0] for q in pp) / len(pp), sum(q[1] for q in pp) / len(pp))
        cbd_cores = (
            wgs84_to_world_xz(25.0338, 121.5645),  # Xinyi
            wgs84_to_world_xz(25.0265, 121.5435),  # Da'an
            wgs84_to_world_xz(25.0521, 121.5330),  # Zhongshan
            wgs84_to_world_xz(25.0478, 121.5170),  # Taipei Main
        )
        arch_grid: dict[str, dict[tuple[int, int], list[tuple[float, float]]]] = {a: {} for a in comm_cfg}
        total_arch_placed = 0
        school_grid = civic_pos_grid.get("school", {})
        hosp_grid = civic_pos_grid.get("hospital", {})
        elder_grid = civic_pos_grid.get("elder_care", {})

        def _pick_commercial_archetype(b: BuildingFootprint, b_area_m2: float, emx: float, emz: float, road_w_m: float, bh: int) -> str | None:
            if not comm_cfg:
                return None
            is_corner = in_any_apron(emx, emz, 0.25)
            near_transit = _has_pt_within(transit_grid, 1.5, emx, emz, 2.5)
            near_park = _has_pt_within(park_grid, 1.5, emx, emz, 1.8)
            near_school_100 = _has_pt_within(school_grid, 1.0, emx, emz, 1.0)
            near_school_250 = near_school_100 or _has_pt_within(school_grid, 1.0, emx, emz, 2.5)
            near_hosp = _has_pt_within(hosp_grid, 1.0, emx, emz, 2.5)
            near_elder = _has_pt_within(elder_grid, 1.0, emx, emz, 2.5)
            near_sc_svc = _has_pt_within(arch_grid.get("scooter_svc", {}), 0.50, emx, emz, 0.60)
            cbd_d = min(math.hypot(emx - cx_k, emz - cz_k) for cx_k, cz_k in cbd_cores)
            is_cbd = cbd_d <= 14.0
            is_mid_ring = 10.0 <= cbd_d <= 36.0
            is_edge = cbd_d >= 28.0
            is_tall = b.height_m >= 24.0
            is_res_hub = b.kind == "residential" and b.height_m >= 12.0
            is_narrow = road_w_m < 9.0

            best_arch: str | None = None
            best_score = 0.0
            for ai, (aname, acfg) in enumerate(comm_cfg.items()):
                if road_w_m < float(acfg["min_road_w"]) or road_w_m > float(acfg["max_road_w"]):
                    continue
                if b.height_m < float(acfg["min_h"]) or b.height_m > float(acfg["max_h"]):
                    continue
                if b_area_m2 < float(acfg["min_area_m2"]):
                    continue
                avoids = acfg.get("avoid", ())
                if "school_100m" in avoids and near_school_100:
                    continue
                min_sp_w = meters_to_world(float(acfg["min_spacing_m"]))
                if _has_pt_within(arch_grid[aname], 0.50, emx, emz, min_sp_w):
                    continue
                aff = 1.0
                for tok in acfg.get("prefer", ()):
                    if (
                        (tok == "transit" and near_transit)
                        or (tok == "school" and near_school_250)
                        or (tok == "cbd" and is_cbd)
                        or (tok == "park" and near_park)
                        or (tok == "corner" and is_corner)
                        or (tok == "hospital" and near_hosp)
                        or (tok == "elder_care" and near_elder)
                        or (tok == "tall" and is_tall)
                        or (tok == "residential_hub" and is_res_hub)
                        or (tok == "mid_ring" and is_mid_ring)
                        or (tok == "edge" and is_edge)
                    ):
                        aff *= 1.35
                for tok in avoids:
                    if (
                        (tok == "edge" and is_edge)
                        or (tok == "cbd" and is_cbd)
                        or (tok == "narrow" and is_narrow)
                        or (tok == "scooter_svc" and near_sc_svc)
                    ):
                        aff *= 0.55
                target_s = float(acfg["share"])
                actual_s = (arch_counts[aname] / total_arch_placed) if total_arch_placed >= 10 else target_s
                q_mult = max(0.35, min(2.5, (target_s + 0.01) / (actual_s + 0.01)))
                jh = _hash_u32(bh, ai, 313)
                jitter = 0.88 + 0.24 * ((jh & 0xFF) / 255.0)
                sc = target_s * aff * q_mult * jitter
                if sc > best_score:
                    best_score = sc
                    best_arch = aname
            return best_arch

        # 2d. Real OSM churches, underground parkings, and chained-brand placement (before procedural Pass 2e zoning)
        brand_building_edges: set[tuple[int, int]] = set()
        if brands or civic_places:
            brand_b_cell = 0.45
            brand_bld_grid: dict[tuple[int, int], list[int]] = {}
            for bi, bb in enumerate(all_buildings):
                if bi in civic_building_ids or bb.height_m < 4.5 or len(bb.poly_xz) < 3:
                    continue
                bx_g, bz_g = bb.center_xz
                brand_bld_grid.setdefault((int(math.floor(bx_g / brand_b_cell)), int(math.floor(bz_g / brand_b_cell))), []).append(bi)

            def _nearest_road_rot(px: float, pz: float) -> tuple[float, float]:
                segs = corridor_grid.get((int(math.floor(px / corr_cell)), int(math.floor(pz / corr_cell))))
                best_d2 = float("inf")
                best_dir = (1.0, 0.0)
                if segs:
                    for ax, az, sdx, sdz, inv_l2, _hw_r in segs:
                        t = ((px - ax) * sdx + (pz - az) * sdz) * inv_l2
                        if t < 0.0:
                            t = 0.0
                        elif t > 1.0:
                            t = 1.0
                        cx_r, cz_r = ax + t * sdx, az + t * sdz
                        d2 = (px - cx_r) ** 2 + (pz - cz_r) ** 2
                        if d2 < best_d2:
                            best_d2 = d2
                            llen = math.hypot(sdx, sdz)
                            if llen > 1e-6:
                                best_dir = (sdx / llen, sdz / llen)
                return best_dir

            if civic_places:
                ch_placed = 0
                pk_placed = 0
                pk_skipped = 0
                max_pk = 180 if profile == "showcase" else 9999
                max_ch = 160 if profile == "showcase" else 9999
                for cp in civic_places:
                    px, pz = cp.pos_xz
                    if cp.kind == "underground_parking":
                        if pk_placed >= max_pk:
                            continue
                        chosen = None
                        for rad in (0.0, 0.05, 0.09, 0.14):
                            n_ang = 1 if rad == 0.0 else 8
                            for ai in range(n_ang):
                                ang = (ai / n_ang) * 2.0 * math.pi
                                fx = px + rad * math.cos(ang)
                                fz = pz + rad * math.sin(ang)
                                if cam_blocked(fx, fz, 0.042):
                                    continue
                                if inside_building(fx, fz):
                                    continue
                                if in_any_carriageway(fx, fz, 0.022):
                                    continue
                                if not hits_solid(fx, fz, 0.032):
                                    chosen = (fx, fz)
                                    break
                            if chosen is not None:
                                break
                        if chosen is None:
                            pk_skipped += 1
                            continue
                        fx, fz = chosen
                        rdx, rdz = _nearest_road_rot(fx, fz)
                        # Orient opening (-Z) toward the nearest road segment
                        segs = corridor_grid.get((int(math.floor(fx / corr_cell)), int(math.floor(fz / corr_cell))))
                        nx_r, nz_r = -rdz, rdx
                        if segs:
                            best_d2 = float("inf")
                            for ax, az, sdx, sdz, inv_l2, _hw_r in segs:
                                t = max(0.0, min(1.0, ((fx - ax) * sdx + (fz - az) * sdz) * inv_l2))
                                rx_q, rz_q = (ax + t * sdx) - fx, (az + t * sdz) - fz
                                d2 = rx_q * rx_q + rz_q * rz_q
                                if d2 < best_d2 and d2 > 1e-8:
                                    best_d2 = d2
                                    dl = math.sqrt(d2)
                                    nx_r, nz_r = rx_q / dl, rz_q / dl
                        place("underground_parking_entry.obj", fx, mesh_y(fx, fz), fz, rot_y=_rot_neg_z(nx_r, nz_r))
                        add_solid(fx, fz, 0.036)
                        pk_placed += 1
                    elif cp.kind == "church":
                        if ch_placed >= max_ch:
                            continue
                        gx, gz = int(math.floor(px / brand_b_cell)), int(math.floor(pz / brand_b_cell))
                        best_cand = None
                        best_score = float("inf")
                        for dx in (-1, 0, 1):
                            for dz in (-1, 0, 1):
                                for bi in brand_bld_grid.get((gx + dx, gz + dz), ()):
                                    bb = all_buildings[bi]
                                    bcx, bcz = bb.center_xz
                                    poly = bb.poly_xz
                                    n_p = len(poly)
                                    segs = corridor_grid.get((int(math.floor(bcx / corr_cell)), int(math.floor(bcz / corr_cell))))
                                    for ei in range(n_p):
                                        if (bi, ei) in brand_building_edges:
                                            continue
                                        p0x, p0z = poly[ei]
                                        p1x, p1z = poly[(ei + 1) % n_p]
                                        ex, ez = p1x - p0x, p1z - p0z
                                        elen = math.hypot(ex, ez)
                                        if elen < 0.045 or elen > 0.90:
                                            continue
                                        fx_e, fz_e = ex / elen, ez / elen
                                        nx_e, nz_e = fz_e, -fx_e
                                        emx, emz = 0.5 * (p0x + p1x), 0.5 * (p0z + p1z)
                                        if (emx - bcx) * nx_e + (emz - bcz) * nz_e < 0.0:
                                            nx_e, nz_e = -nx_e, -nz_e
                                        d = math.hypot(emx - px, emz - pz)
                                        if d > 0.42:
                                            continue
                                        road_bonus = 1.0
                                        if segs:
                                            for ax, az, sdx, sdz, inv_l2, hw_r in segs:
                                                t = max(0.0, min(1.0, ((emx - ax) * sdx + (emz - az) * sdz) * inv_l2))
                                                rx_q, rz_q = (ax + t * sdx) - emx, (az + t * sdz) - emz
                                                d2 = rx_q * rx_q + rz_q * rz_q
                                                lim = hw_r + 0.24
                                                if d2 < lim * lim and d2 > 1e-8 and (rx_q * nx_e + rz_q * nz_e) / math.sqrt(d2) > 0.30:
                                                    road_bonus = 0.55
                                                    break
                                        sc = d * road_bonus
                                        if sc < best_score:
                                            best_score = sc
                                            best_cand = (bi, ei, emx, emz, nx_e, nz_e)
                        if best_cand is None:
                            continue
                        bi, ei, emx, emz, nx_e, nz_e = best_cand
                        if cam_blocked(emx + nx_e * 0.014, emz + nz_e * 0.014, 0.042):
                            continue
                        place("civic_church_facade.obj", emx + nx_e * 0.004, mesh_y(emx, emz), emz + nz_e * 0.004, rot_y=_rot_neg_z(nx_e, nz_e))
                        brand_building_edges.add((bi, ei))
                        claim_spot(emx + nx_e * 0.014, emz + nz_e * 0.014, 0.085)
                        ch_placed += 1
                print(f"[street_detail] civic_places: total={len(civic_places)}, churches={ch_placed}, ug_parkings={pk_placed}, pk_skipped={pk_skipped}")

        pylon_positions: list[tuple[float, float]] = []
        mega_vert_positions: list[tuple[float, float]] = []
        pylon_grid: dict[tuple[int, int], list[tuple[float, float]]] = {}
        mega_vert_grid: dict[tuple[int, int], list[tuple[float, float]]] = {}
        pylon_counts = {"retail": 0, "corporate": 0, "fuel": 0}
        _PYLON_CELL = 0.25
        _MEGA_CELL = 0.12

        def _grid_near(
            grid: dict[tuple[int, int], list[tuple[float, float]]],
            cell_sz: float,
            px_t: float,
            pz_t: float,
            min_sep2: float,
        ) -> bool:
            gx = int(math.floor(px_t / cell_sz))
            gz = int(math.floor(pz_t / cell_sz))
            for ox in (-1, 0, 1):
                for oz in (-1, 0, 1):
                    for qx, qz in grid.get((gx + ox, gz + oz), ()):
                        if (px_t - qx) ** 2 + (pz_t - qz) ** 2 < min_sep2:
                            return True
            return False

        def _grid_add(
            grid: dict[tuple[int, int], list[tuple[float, float]]],
            cell_sz: float,
            px_t: float,
            pz_t: float,
        ) -> None:
            key = (int(math.floor(px_t / cell_sz)), int(math.floor(pz_t / cell_sz)))
            grid.setdefault(key, []).append((px_t, pz_t))

        def try_place_tall_pylon(
            prop: str,
            candidates: list[tuple[float, float]],
            rot_y: float,
            scale: float,
            min_sep: float,
        ) -> bool:
            min_sep2 = min_sep * min_sep
            vert_clr2 = 0.065 * 0.065
            for px_t, pz_t in candidates:
                if (
                    cam_blocked(px_t, pz_t, 0.032)
                    or inside_building(px_t, pz_t)
                    or in_any_carriageway(px_t, pz_t, 0.018)
                    or hits_solid(px_t, pz_t, 0.022)
                ):
                    continue
                if _grid_near(pylon_grid, _PYLON_CELL, px_t, pz_t, min_sep2):
                    continue
                if _grid_near(mega_vert_grid, _MEGA_CELL, px_t, pz_t, vert_clr2):
                    continue
                place(prop, px_t, mesh_y(px_t, pz_t), pz_t, rot_y=rot_y, scale=scale)
                add_solid(px_t, pz_t, 0.020)
                pylon_positions.append((px_t, pz_t))
                _grid_add(pylon_grid, _PYLON_CELL, px_t, pz_t)
                return True
            return False

        if brands:
            brand_prop_counts: dict[str, int] = {}
            brand_placed = 0
            brand_skipped_fuel = 0
            doorplates_placed = 0
            max_brands = 2600 if profile == "showcase" else 99999
            max_doorplates = 600 if profile == "showcase" else 4000

            for bp in brands:
                if brand_placed >= max_brands:
                    break
                px, pz = bp.pos_xz
                if bp.is_fuel:
                    # Fuel stations often map OSM node under roof canopy; find clear forecourt spot
                    chosen = None
                    for rad in (0.0, 0.06, 0.11, 0.16):
                        n_ang = 1 if rad == 0.0 else 8
                        for ai in range(n_ang):
                            ang = (ai / n_ang) * 2.0 * math.pi
                            fx = px + rad * math.cos(ang)
                            fz = pz + rad * math.sin(ang)
                            if cam_blocked(fx, fz, 0.055):
                                continue
                            if in_any_carriageway(fx, fz, 0.032):
                                continue
                            if not hits_solid(fx, fz, 0.040):
                                chosen = (fx, fz)
                                break
                        if chosen is not None:
                            break
                    if chosen is None:
                        brand_skipped_fuel += 1
                        continue
                    fx, fz = chosen
                    rdx, rdz = _nearest_road_rot(fx, fz)
                    f_rot = _rot_neg_z(-rdz, rdx)
                    fy = mesh_y(fx, fz)
                    place("fuel_canopy_tw.obj", fx, fy, fz, rot_y=f_rot)
                    add_solid(fx, fz, 0.055)
                    # Roadside LED fuel-price pylon perpendicular to carriageway so oncoming traffic reads both faces
                    fuel_pylon_cands = [
                        (fx + sgn * rdx * 0.065 + (-rdz) * off, fz + sgn * rdz * 0.065 + rdx * off)
                        for sgn in (1.0, -1.0)
                        for off in (0.045, -0.045, 0.068, -0.068)
                    ]
                    if try_place_tall_pylon("pylon_sign_fuel_tall.obj", fuel_pylon_cands, _rot_neg_z(rdx, rdz), 1.0, 0.25):
                        pylon_counts["fuel"] += 1
                    brand_prop_counts[bp.prop] = brand_prop_counts.get(bp.prop, 0) + 1
                    brand_placed += 1
                    continue

                gx, gz = int(math.floor(px / brand_b_cell)), int(math.floor(pz / brand_b_cell))
                best_cand = None
                best_score = float("inf")
                for dx in (-1, 0, 1):
                    for dz in (-1, 0, 1):
                        for bi in brand_bld_grid.get((gx + dx, gz + dz), ()):
                            bb = all_buildings[bi]
                            if bb.height_m > 85.0:
                                continue
                            bcx, bcz = bb.center_xz
                            poly = bb.poly_xz
                            n_p = len(poly)
                            segs = corridor_grid.get((int(math.floor(bcx / corr_cell)), int(math.floor(bcz / corr_cell))))
                            for ei in range(n_p):
                                if (bi, ei) in brand_building_edges:
                                    continue
                                p0x, p0z = poly[ei]
                                p1x, p1z = poly[(ei + 1) % n_p]
                                ex, ez = p1x - p0x, p1z - p0z
                                elen = math.hypot(ex, ez)
                                if elen < 0.030 or elen > 0.85:
                                    continue
                                fx_e, fz_e = ex / elen, ez / elen
                                nx_e, nz_e = fz_e, -fx_e
                                emx, emz = 0.5 * (p0x + p1x), 0.5 * (p0z + p1z)
                                if (emx - bcx) * nx_e + (emz - bcz) * nz_e < 0.0:
                                    nx_e, nz_e = -nx_e, -nz_e
                                d = math.hypot(emx - px, emz - pz)
                                if d > 0.42:
                                    continue
                                # Prefer road-facing edges when available
                                road_bonus = 1.0
                                if segs:
                                    for ax, az, sdx, sdz, inv_l2, hw_r in segs:
                                        t = ((emx - ax) * sdx + (emz - az) * sdz) * inv_l2
                                        if t < 0.0:
                                            t = 0.0
                                        elif t > 1.0:
                                            t = 1.0
                                        rx_q = (ax + t * sdx) - emx
                                        rz_q = (az + t * sdz) - emz
                                        d2 = rx_q * rx_q + rz_q * rz_q
                                        lim = hw_r + 0.22
                                        if d2 < lim * lim and d2 > 1e-8:
                                            dot = (rx_q * nx_e + rz_q * nz_e) / math.sqrt(d2)
                                            if dot > 0.30:
                                                road_bonus = 0.55
                                                break
                                sc = d * road_bonus
                                if sc < best_score:
                                    best_score = sc
                                    best_cand = (bi, ei, emx, emz, fx_e, fz_e, nx_e, nz_e, elen, bb)
                if best_cand is None:
                    continue
                bi, ei, emx, emz, fx_e, fz_e, nx_e, nz_e, elen, b = best_cand
                ax_q, az_q = emx + nx_e * 0.016, emz + nz_e * 0.016
                if cam_blocked(ax_q, az_q, 0.042):
                    continue
                f_rot = _rot_neg_z(nx_e, nz_e)
                by0 = mesh_y(emx, emz) + 0.002
                b_plan = _get_b_plan(id(b), b)
                arc_hit = _match_arcade_plane(b_plan, emx, emz, nx_e, nz_e)
                can_arcade = (
                    elen >= 0.085
                    and not in_any_carriageway(ax_q, az_q, 0.018)
                    and not inside_building(ax_q, az_q)
                    and not hits_solid(ax_q, az_q, 0.036)
                    and not hits_solid(ax_q + fx_e * 0.030, az_q + fz_e * 0.030, 0.020)
                    and not hits_solid(ax_q - fx_e * 0.030, az_q - fz_e * 0.030, 0.020)
                )
                if arc_hit is not None:
                    pl, t_along = arc_hit
                    mounted = _mount_arcade_bay(
                        pl, t_along, bp.prop, f_rot, _hash_u32(bi, ei, 53), can_arcade, allow_plants=False,
                    )
                    if mounted is None:
                        continue
                    sx_v, sz_v, by0 = mounted
                    can_arcade = False
                else:
                    sf_off = 0.0370 if can_arcade else 0.0045
                    if can_arcade:
                        place("shopfront_arcade_unit.obj", ax_q, by0, az_q, rot_y=f_rot)
                        add_solid(ax_q, az_q, 0.042)
                    place(bp.prop, emx + nx_e * sf_off, by0, emz + nz_e * sf_off, rot_y=f_rot)
                    sx_v, sz_v = emx + nx_e * (0.014 if can_arcade else 0.008), emz + nz_e * (0.014 if can_arcade else 0.008)
                raw_sy = min(b.height_m * 0.0055, 0.068 + 0.010 * (_hash_u32(bi, ei, 31) % 3))
                sy = by0 + max(0.058, min(raw_sy, max(0.058, b.height_m * 0.01 - 0.018)))
                alb = bp.sign_rgb
                place("vertical_sign_frame.obj", sx_v, sy, sz_v, rot_y=f_rot)
                place("vertical_sign_unit.obj", sx_v, sy, sz_v, rot_y=f_rot,
                      extra=f"mat emissive albedo {alb[0]:.2f} {alb[1]:.2f} {alb[2]:.2f} emission {bp.emission:.2f}")
                if bp.brand_id == "chunghwa_post":
                    ppx_p = emx + nx_e * 0.052 + fx_e * 0.024
                    ppz_p = emz + nz_e * 0.052 + fz_e * 0.024
                    if (not inside_building(ppx_p, ppz_p) and not in_any_carriageway(ppx_p, ppz_p, 0.008)
                            and not hits_solid(ppx_p, ppz_p, 0.012)):
                        place("postbox_taipei.obj", ppx_p, mesh_y(ppx_p, ppz_p), ppz_p, rot_y=f_rot)
                        add_solid(ppx_p, ppz_p, 0.012)
                if doorplates_placed < max_doorplates:
                    if arc_hit is not None:
                        pl, t_along = arc_hit
                        # Snap green Taipei doorplate flush onto the nearest perimeter arcade concrete column face
                        col_t = pl.nearest_column_t(t_along)
                        dpx, dpz = pl.point_on_outer_line(col_t, extra_out=0.0006)
                        place("doorplate_taipei_green.obj", dpx, by0, dpz, rot_y=f_rot)
                    else:
                        dp_off = 0.0372 if can_arcade else 0.0022
                        dp_side = min(0.022, elen * 0.35)
                        place("doorplate_taipei_green.obj",
                              emx + nx_e * dp_off + fx_e * dp_side,
                              by0,
                              emz + nz_e * dp_off + fz_e * dp_side,
                              rot_y=f_rot)
                    doorplates_placed += 1
                brand_building_edges.add((bi, ei))
                claim_spot(ax_q, az_q, 0.085)
                if bp.zoning_archetype in arch_counts:
                    arch_counts[bp.zoning_archetype] += 1
                    total_arch_placed += 1
                    _add_pt(arch_grid[bp.zoning_archetype], 0.50, emx, emz)
                brand_prop_counts[bp.prop] = brand_prop_counts.get(bp.prop, 0) + 1
                brand_placed += 1
            print(f"[street_detail] brands: osm_total={len(brands)}, placed={brand_placed}, fuel_skipped={brand_skipped_fuel}, doorplates={doorplates_placed}, props={dict(sorted(brand_prop_counts.items()))}")

        max_corridor_facades = 2600 if profile == "showcase" else 18000
        # Pre-filter buildings before sorting (skips civic buildings, tiny sheds & ultra-tall towers)
        b_order = [
            idx for idx, bb in enumerate(all_buildings)
            if idx not in civic_building_ids and 5.5 <= bb.height_m <= 52.0 and len(bb.poly_xz) >= 3
        ]
        def _corridor_tier(idx: int) -> tuple[int, int]:
            bb = all_buildings[idx]
            if bb.kind == "commercial":
                tier = 0
            elif 5.5 <= bb.height_m <= 24.0 and abs(signed_area_2d(bb.poly_xz)) <= 0.045:
                tier = 1  # compact mixed-use shophouse / commercial street blocks city-wide
            else:
                tier = 2
            return (tier, _hash_u32(idx, 9137, 421))
        b_order.sort(key=_corridor_tier)
        for bi in b_order:
            if corridor_facades >= max_corridor_facades:
                break
            b = all_buildings[bi]
            bx_c, bz_c = b.center_xz
            segs = corridor_grid.get((int(math.floor(bx_c / corr_cell)), int(math.floor(bz_c / corr_cell))))
            if not segs:
                continue
            max_edges = 2 if b.kind == "commercial" else 1
            placed_here = 0
            poly = b.poly_xz
            n_p = len(poly)
            b_area_m2 = abs(signed_area_2d(poly)) * 10000.0
            for ei in range(n_p):
                if placed_here >= max_edges or corridor_facades >= max_corridor_facades:
                    break
                if (bi, ei) in brand_building_edges:
                    continue
                p0x, p0z = poly[ei]
                p1x, p1z = poly[(ei + 1) % n_p]
                ex, ez = p1x - p0x, p1z - p0z
                elen = math.hypot(ex, ez)
                if elen < 0.035 or elen > 0.60:
                    continue
                fx_e, fz_e = ex / elen, ez / elen
                nx_e, nz_e = fz_e, -fx_e
                mid_x, mid_z = 0.5 * (p0x + p1x), 0.5 * (p0z + p1z)
                if (mid_x - bx_c) * nx_e + (mid_z - bz_c) * nz_e < 0.0:
                    nx_e, nz_e = -nx_e, -nz_e
                t_samples = (0.28, 0.72) if elen >= 0.24 else (0.5,)
                for ts in t_samples:
                    if placed_here >= max_edges or corridor_facades >= max_corridor_facades:
                        break
                    emx, emz = p0x + ex * ts, p0z + ez * ts
                    best_dot = -1.0
                    best_hw = 0.0
                    for ax, az, sdx, sdz, inv_l2, hw_r in segs:
                        t = ((emx - ax) * sdx + (emz - az) * sdz) * inv_l2
                        if t < 0.0:
                            t = 0.0
                        elif t > 1.0:
                            t = 1.0
                        rx_q = (ax + t * sdx) - emx
                        rz_q = (az + t * sdz) - emz
                        d2 = rx_q * rx_q + rz_q * rz_q
                        lim = hw_r + 0.18
                        if d2 < lim * lim and d2 > 1e-8:
                            dot = (rx_q * nx_e + rz_q * nz_e) / math.sqrt(d2)
                            if dot > 0.35 and dot > best_dot:
                                best_dot = dot
                                best_hw = hw_r
                    if best_dot <= 0.35:
                        continue
                    ax_q, az_q = emx + nx_e * 0.016, emz + nz_e * 0.016
                    if cam_blocked(ax_q, az_q, 0.045) or not claim_spot(ax_q, az_q, 0.10):
                        continue
                    f_rot = _rot_neg_z(nx_e, nz_e)
                    by0 = mesh_y(emx, emz) + 0.002
                    bh = _hash_u32(bi, ei + int(ts * 10), 17)
                    can_arcade = (
                        elen >= 0.085
                        and not in_any_carriageway(ax_q, az_q, 0.018)
                        and not inside_building(ax_q, az_q)
                        and not hits_solid(ax_q, az_q, 0.038)
                        and not hits_solid(ax_q + fx_e * 0.030, az_q + fz_e * 0.030, 0.022)
                        and not hits_solid(ax_q - fx_e * 0.030, az_q - fz_e * 0.030, 0.022)
                    )
                    arch = _pick_commercial_archetype(b, b_area_m2, emx, emz, best_hw * 200.0, bh)
                    if arch is not None:
                        arch_counts[arch] += 1
                        total_arch_placed += 1
                        _add_pt(arch_grid[arch], 0.50, emx, emz)
                        acfg = comm_cfg[arch]
                        sf_prop = str(acfg["storefront_prop"])
                        s_rgb = acfg["sign_rgb"]
                        jr = 0.94 + 0.12 * ((bh & 0x1F) / 31.0)
                        alb = (min(1.0, float(s_rgb[0]) * jr), min(1.0, float(s_rgb[1]) * jr), min(1.0, float(s_rgb[2]) * jr))
                        em_v = float(acfg["emission"])
                    else:
                        sf_prop = "storefront_sign_horiz.obj"
                        sp = sign_palette[bh % len(sign_palette)]
                        alb = (float(sp["albedo"][0]), float(sp["albedo"][1]), float(sp["albedo"][2]))
                        em_v = float(sp["emission"])

                    # Mount commercial fascia 5 cm proud of shopfront_arcade_unit.obj's 0.0365 front edge (zero z-fighting)
                    b_plan = _get_b_plan(id(b), b)
                    arc_hit = _match_arcade_plane(b_plan, emx, emz, nx_e, nz_e)
                    if arc_hit is not None:
                        pl, t_along = arc_hit
                        mounted = _mount_arcade_bay(pl, t_along, sf_prop, f_rot, bh, can_arcade)
                        if mounted is None:
                            continue
                        sx_v, sz_v, by0 = mounted
                        can_arcade = False
                    else:
                        sf_off = 0.0370 if can_arcade else 0.0045
                        if can_arcade:
                            place("shopfront_arcade_unit.obj", ax_q, by0, az_q, rot_y=f_rot)
                            add_solid(ax_q, az_q, 0.042)
                            add_solid(ax_q + fx_e * 0.032, az_q + fz_e * 0.032, 0.028)
                            add_solid(ax_q - fx_e * 0.032, az_q - fz_e * 0.032, 0.028)
                            if sf_prop != "storefront_sign_horiz.obj" or best_hw >= 0.065 or b.kind == "commercial":
                                place(sf_prop, emx + nx_e * sf_off, by0, emz + nz_e * sf_off, rot_y=f_rot)
                            elif (bh & 1) == 0:
                                place("shop_awning_unit.obj", emx + nx_e * 0.018, by0, emz + nz_e * 0.018, rot_y=f_rot)
                        else:
                            if hits_solid(emx + nx_e * 0.010, emz + nz_e * 0.010, 0.018):
                                continue
                            if best_hw < 0.065 and sf_prop == "storefront_sign_horiz.obj":
                                place("shop_awning_unit.obj", emx + nx_e * sf_off, by0, emz + nz_e * sf_off, rot_y=f_rot)
                            else:
                                place(sf_prop, emx + nx_e * sf_off, by0, emz + nz_e * sf_off, rot_y=f_rot)
                            # Doorstep potted-plant cluster on narrow residential/mixed-use walls (Taipei greening/curb motif)
                            if b.height_m <= 22.0 and (bh % 3) == 0:
                                ppx_p = emx + nx_e * 0.006 + fx_e * 0.018
                                ppz_p = emz + nz_e * 0.006 + fz_e * 0.018
                                if (not inside_building(ppx_p, ppz_p) and not in_any_carriageway(ppx_p, ppz_p, 0.004)
                                        and not in_no_park_zone(ppx_p, ppz_p) and not hits_solid(ppx_p, ppz_p, 0.008)):
                                    place("potted_plants_tw.obj", ppx_p, by0, ppz_p, rot_y=f_rot)
                                    add_solid(ppx_p, ppz_p, 0.008)
                        sx_v, sz_v = emx + nx_e * (0.014 if can_arcade else 0.008), emz + nz_e * (0.014 if can_arcade else 0.008)
                    raw_sy = min(b.height_m * 0.0055, 0.068 + 0.010 * (bh % 3))
                    sy = by0 + max(0.058, min(raw_sy, max(0.058, b.height_m * 0.01 - 0.018)))
                    place("vertical_sign_frame.obj", sx_v, sy, sz_v, rot_y=f_rot)
                    place("vertical_sign_unit.obj", sx_v, sy, sz_v, rot_y=f_rot,
                          extra=f"mat emissive albedo {alb[0]:.2f} {alb[1]:.2f} {alb[2]:.2f} emission {em_v:.2f}")
                    if b.height_m >= 12.0 and (bh & 1) == 0:
                        if b_plan is not None and b_plan.balcony_edges:
                            concave_mount_stats["skipped_prop_balconies"] += 1
                        else:
                            place("balcony_bay_unit.obj", emx + nx_e * 0.002, by0 + 0.066, emz + nz_e * 0.002, rot_y=f_rot)
                            place("ac_unit_taipei.obj", emx + nx_e * 0.002 + fx_e * 0.012, by0 + 0.070, emz + nz_e * 0.002 + fz_e * 0.012, rot_y=f_rot)
                    placed_here += 1
                    corridor_facades += 1
        if concave_mount_stats["replaced_prop_arcades"] > 0 or concave_mount_stats["skipped_prop_balconies"] > 0:
            print(
                f"[street_detail] concave_mounted (Phase 4): "
                f"arcade_inner_sf={concave_mount_stats['arcade_inner_sf']}, "
                f"arcade_outer_fascia={concave_mount_stats['arcade_outer_fascia']}, "
                f"arcade_floor_props={concave_mount_stats['arcade_floor_props']}, "
                f"replaced_prop_arcades={concave_mount_stats['replaced_prop_arcades']}, "
                f"skipped_prop_balconies={concave_mount_stats['skipped_prop_balconies']}"
            )

        # Shared road-facing edge selector reused by 2b (mega commercial signage) and 2c (tall pylons).
        def _best_road_edge(bb_e: BuildingFootprint, min_elen: float = 0.14, max_elen: float = 1.80, road_pad: float = 0.34) -> tuple[float, float, float, float, float, float, float, float, float, float, float] | None:
            bcx_e, bcz_e = bb_e.center_xz
            segs_e = corridor_grid.get((int(math.floor(bcx_e / corr_cell)), int(math.floor(bcz_e / corr_cell))))
            if not segs_e:
                return None
            poly_e = bb_e.poly_xz
            np_e = len(poly_e)
            best_e = None
            best_sc = -1.0
            for ei_e in range(np_e):
                q0x, q0z = poly_e[ei_e]
                q1x, q1z = poly_e[(ei_e + 1) % np_e]
                ex_e, ez_e = q1x - q0x, q1z - q0z
                el_e = math.hypot(ex_e, ez_e)
                if el_e < min_elen or el_e > max_elen:
                    continue
                fx_q, fz_q = ex_e / el_e, ez_e / el_e
                nx_q, nz_q = fz_q, -fx_q
                mx_q, mz_q = 0.5 * (q0x + q1x), 0.5 * (q0z + q1z)
                if (mx_q - bcx_e) * nx_q + (mz_q - bcz_e) * nz_q < 0.0:
                    nx_q, nz_q = -nx_q, -nz_q
                best_dot_e = -1.0
                for ax, az, sdx, sdz, inv_l2, hw_r in segs_e:
                    t = ((mx_q - ax) * sdx + (mz_q - az) * sdz) * inv_l2
                    t = 0.0 if t < 0.0 else (1.0 if t > 1.0 else t)
                    rx_e = (ax + t * sdx) - mx_q
                    rz_e = (az + t * sdz) - mz_q
                    d2_e = rx_e * rx_e + rz_e * rz_e
                    lim_e = hw_r + road_pad
                    if 1e-8 < d2_e < lim_e * lim_e:
                        dot_e = (rx_e * nx_q + rz_e * nz_q) / math.sqrt(d2_e)
                        if dot_e > best_dot_e:
                            best_dot_e = dot_e
                if best_dot_e > 0.35:
                    sc_e = el_e * best_dot_e
                    if sc_e > best_sc:
                        best_sc = sc_e
                        best_e = (q0x, q0z, q1x, q1z, mx_q, mz_q, fx_q, fz_q, nx_q, nz_q, el_e)
            return best_e

        # 2b. Gigantic commercial crown signs, giant vertical LED blades & entrance directory boards
        #     for shopping malls / department stores and large commercial/office towers.
        mall_crown_signs = 0
        mega_vert_signs = 0
        directory_boards = 0
        max_mega_sites = 420 if profile == "showcase" else 1600
        mega_sites = 0
        mega_order: list[tuple[int, float, bool, int]] = []
        for idx, bb in enumerate(all_buildings):
            if idx in civic_building_ids or len(bb.poly_xz) < 3 or bb.height_m < 14.0 or bb.height_m > 95.0:
                continue
            area_m2 = abs(signed_area_2d(bb.poly_xz)) * 10000.0
            is_mall = (
                bb.shop_tag in ("mall", "department_store")
                or bb.osm_building_tag in ("mall", "department_store")
                or any(kw in bb.name for kw in ("百貨", "商場", "購物", "廣場", "SOGO", "三越", "微風", "統一時代", "遠東"))
            )
            is_big_comm = bb.kind in ("commercial", "tower") and area_m2 >= 650.0 and bb.height_m >= 16.0
            if is_mall or is_big_comm:
                mega_order.append((0 if is_mall else 1, -area_m2, is_mall, idx))
        mega_order.sort()
        for _, neg_area, is_mall, bi in mega_order:
            if mega_sites >= max_mega_sites:
                break
            b = all_buildings[bi]
            best_edge = _best_road_edge(b, min_elen=0.14, max_elen=1.40, road_pad=0.30)
            if best_edge is None:
                continue
            p0x, p0z, p1x, p1z, emx, emz, fx_e, fz_e, nx_e, nz_e, elen = best_edge
            f_rot = _rot_neg_z(nx_e, nz_e)
            by0 = mesh_y(emx, emz) + meters_to_world(b.min_height_m)
            bh_w = meters_to_world(b.height_m - b.min_height_m)
            did_any = False

            # 1) Gigantic horizontal crown fascia sign near upper facade (scaled cleanly to wall length)
            if 16.0 <= b.height_m <= 85.0 and not cam_blocked(emx + nx_e * 0.015, emz + nz_e * 0.015, 0.03):
                crown_sc = max(0.75, min(1.85, (elen * 0.62) / 0.12))
                crown_y = by0 + bh_w - 0.022 - 0.015 * crown_sc
                if crown_y > by0 + 0.075:
                    c_prop = "mall_crown_sign_red.obj" if (is_mall and (bi & 1) == 0) else "mall_crown_sign_gold.obj"
                    place(c_prop, emx + nx_e * 0.0060, crown_y, emz + nz_e * 0.0060, rot_y=f_rot, scale=crown_sc)
                    mall_crown_signs += 1
                    did_any = True

            # 2) Giant vertical illuminated LED blade near primary corner
            if b.height_m >= 22.0 and elen >= 0.12:
                vx = p0x + fx_e * min(0.028, elen * 0.14) + nx_e * 0.0135
                vz = p0z + fz_e * min(0.028, elen * 0.14) + nz_e * 0.0135
                if not cam_blocked(vx, vz, 0.03):
                    v_sc = max(0.9, min(1.65, (bh_w * 0.52) / 0.105))
                    vy = by0 + 0.055
                    if vy + 0.105 * v_sc <= by0 + bh_w + 0.02:
                        place("mall_vertical_sign_mega.obj", vx, vy, vz, rot_y=f_rot, scale=v_sc)
                        mega_vert_positions.append((vx, vz))
                        _grid_add(mega_vert_grid, _MEGA_CELL, vx, vz)
                        mega_vert_signs += 1
                        did_any = True

            # 3) Backlit entrance directory board / monolith on sidewalk plaza outside front edge
            dx_d = emx + nx_e * 0.030 + fx_e * min(0.038, elen * 0.22)
            dz_d = emz + nz_e * 0.030 + fz_e * min(0.038, elen * 0.22)
            if (not cam_blocked(dx_d, dz_d, 0.028) and not inside_building(dx_d, dz_d)
                    and not in_any_carriageway(dx_d, dz_d, 0.014) and not hits_solid(dx_d, dz_d, 0.018)):
                d_prop = "mall_directory_totem.obj" if is_mall else "commercial_directory_board.obj"
                place(d_prop, dx_d, mesh_y(dx_d, dz_d), dz_d, rot_y=f_rot)
                add_solid(dx_d, dz_d, 0.018)
                directory_boards += 1
                did_any = True

            if did_any:
                mega_sites += 1
        print(f"[street_detail] mega_commercial: sites={mega_sites}, crown_signs={mall_crown_signs}, vert_blades={mega_vert_signs}, directory_boards={directory_boards}")

        # 2c. High-rise standalone pylon pole signs (高立柱招牌) for hypermarkets/big-box retail & corporate HQ campuses.
        retail_kw = ("家樂福", "好市多", "Costco", "IKEA", "特力屋", "大潤發", "迪卡儂", "愛買", "量販", "購物", "廣場", "百貨", "賣場")
        retail_cands: list[tuple[float, int]] = []
        corp_cands: list[tuple[float, int]] = []
        for idx, bb in enumerate(all_buildings):
            if idx in civic_building_ids or len(bb.poly_xz) < 3 or bb.height_m > 95.0:
                continue
            area_m2 = abs(signed_area_2d(bb.poly_xz)) * 10000.0
            is_mall_r = (
                bb.shop_tag in ("mall", "department_store")
                or bb.osm_building_tag in ("mall", "department_store")
                or any(kw in bb.name for kw in ("百貨", "商場", "購物", "廣場", "SOGO", "三越", "微風", "統一時代", "遠東"))
            )
            is_big_box = (
                bb.height_m >= 7.0
                and (
                    ((is_mall_r or bb.shop_tag in ("supermarket", "wholesale", "furniture", "doityourself", "car", "sports")) and area_m2 >= 750.0)
                    or (any(kw in bb.name for kw in retail_kw) and area_m2 >= 450.0)
                )
            )
            if is_big_box:
                retail_cands.append((-area_m2, idx))
            elif bb.kind in ("commercial", "tower", "industrial") and area_m2 >= 1100.0 and bb.height_m >= 12.0:
                corp_cands.append((-area_m2, idx))
        retail_cands.sort()
        corp_cands.sort()
        max_retail_pylons = 90 if profile == "showcase" else 280
        max_corp_pylons = 80 if profile == "showcase" else 260
        for _, bi in retail_cands:
            if pylon_counts["retail"] >= max_retail_pylons:
                break
            edge = _best_road_edge(all_buildings[bi], min_elen=0.12)
            if edge is None:
                continue
            p0x, p0z, p1x, p1z, emx, emz, fx_e, fz_e, nx_e, nz_e, elen = edge
            # Prefer p1 (opposite the p0 vertical LED blade), then midpoint, then p0 last.
            cands_xy = [
                (bx_q + nx_e * sb, bz_q + nz_e * sb)
                for sb in (0.044, 0.060, 0.075, 0.038)
                for bx_q, bz_q in (
                    (p1x - fx_e * min(0.035, elen * 0.18), p1z - fz_e * min(0.035, elen * 0.18)),
                    (emx, emz),
                    (p0x + fx_e * min(0.035, elen * 0.18), p0z + fz_e * min(0.035, elen * 0.18)),
                )
            ]
            sc = 0.92 + 0.16 * ((bi % 3) / 2.0)
            if try_place_tall_pylon("pylon_sign_retail_tall.obj", cands_xy, _rot_neg_z(fx_e, fz_e), sc, 0.48):
                pylon_counts["retail"] += 1
        for _, bi in corp_cands:
            if pylon_counts["corporate"] >= max_corp_pylons:
                break
            edge = _best_road_edge(all_buildings[bi], min_elen=0.14)
            if edge is None:
                continue
            p0x, p0z, p1x, p1z, emx, emz, fx_e, fz_e, nx_e, nz_e, elen = edge
            cands_xy = [
                (bx_q + nx_e * sb, bz_q + nz_e * sb)
                for sb in (0.042, 0.058, 0.074)
                for bx_q, bz_q in (
                    (p1x - fx_e * min(0.038, elen * 0.20), p1z - fz_e * min(0.038, elen * 0.20)),
                    (emx, emz),
                    (p0x + fx_e * min(0.038, elen * 0.20), p0z + fz_e * min(0.038, elen * 0.20)),
                )
            ]
            if try_place_tall_pylon("pylon_sign_corporate_tall.obj", cands_xy, _rot_neg_z(fx_e, fz_e), 1.0, 0.60):
                pylon_counts["corporate"] += 1
        print(f"[street_detail] tall_pylons: retail={pylon_counts['retail']}, corporate={pylon_counts['corporate']}, fuel={pylon_counts['fuel']}")

    # 3. Deterministic stainless rooftop water tanks & commercial HVAC units across all 12 districts
    tanks_added = 0
    hvacs_added = 0
    hvac_max = int(water_tank_max * 0.45)
    for bi, b in enumerate(all_buildings):
        if b.height_m < 10.0:
            continue
        bx, bz = b.center_xz
        h_rf = _hash_u32(bi, int(bx * 10), int(bz * 10))
        if b.height_m >= 18.0 and (b.kind == "commercial" or b.height_m >= 28.0) and hvacs_added < hvac_max:
            if (h_rf % 13) == 0:
                ry = terrain.sample_y(bx, bz) + meters_to_world(b.height_m)
                place("rooftop_hvac_unit.obj", bx, ry, bz, rot_y=float((bi * 37) % 360), scale=1.0)
                hvacs_added += 1
                continue
        if tanks_added >= water_tank_max or b.height_m > 36.0:
            continue
        if (h_rf % 17) != 0:
            continue
        ry = terrain.sample_y(bx, bz) + meters_to_world(b.height_m)
        place("rooftop_water_tank.obj", bx, ry, bz, rot_y=float((bi * 47) % 360), scale=0.95)
        tanks_added += 1

    # 4. Viaduct piers are emitted parametrically with exact variable heights by elevated_structures.scene
    # (kept unused parameter `viaduct_piers` for caller compatibility).

    # 5. Generic riverside promenades (floodwall levee + instanced lamps, bollards & banyan trees)
    ob = ObjBuilder("taipei_city.mtl", xz_decimals=4, y_decimals=4)
    for rp in cfg.get("riverside_promenades", []):
        lines.append(f"# Riverside promenade: {rp['id']}")
        fz = float(rp["floodwall_z"])
        _build_slab_box(ob, "taipei_curb", float(rp["floodwall_x0"]), float(rp["floodwall_x1"]), fz - 0.04, fz + 0.04, 0.0, 0.195)
        for px in rp["lamp_xs"]:
            pz = float(rp["lamp_z"])
            py = max(terrain.sample_y(float(px), pz), float(rp["min_terrain_y"])) + float(rp["y_lift"])
            place("park_lamp_globe.obj", float(px), py, pz, rot_y=0.0)
            place("bollard_post.obj", float(px) + 0.04, py, pz - 0.03)
            place("bollard_post.obj", float(px) - 0.04, py, pz - 0.03)
        for idx, (tx, tz, sc) in enumerate(rp["trees"]):
            ty = max(terrain.sample_y(float(tx), float(tz)), 0.14) + 0.010
            place("tree_banyan_assembly.obj", float(tx), ty, float(tz), rot_y=float((idx * 53) % 360), scale=float(sc))

    # Dadaocheng Wharf riverside promenade lamps & bollards along Tamsui bank
    lines.append("# Dadaocheng Wharf waterfront promenade lamps & bollards")
    for k in range(6):
        t = k / 5.0
        px = -9.68 + t * (-10.15 - (-9.68))
        pz = -9.40 + t * (-6.60 - (-9.40))
        py = min(terrain.sample_y(px, pz), 0.14) + 0.022
        place("street_lamp_assembly.obj", px, py, pz, rot_y=90.0)
        place("bollard_post.obj", px - 0.03, py, pz - 0.02)
        place("bollard_post.obj", px - 0.03, py, pz + 0.02)

    tris = ob.write(out_dir / "street_detail.obj", "Generic riverside floodwall levees")
    (out_dir / "street_instances.scene").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"[street_detail] profile={profile}: park_trees={park_trees}, corridor_facades={corridor_facades}, rooftop_tanks={tanks_added}, rooftop_hvacs={hvacs_added}, road_signs={road_signs_placed}, total_inst={inst_count}")
    if civic_stats:
        c_summary = ", ".join(f"{r}(real={v[0]},fill={v[1]},props={v[2]})" for r, v in civic_stats.items())
        print(f"[street_detail] civic={c_summary}")
    tot_a = sum(arch_counts.values())
    if tot_a > 0:
        a_summary = ", ".join(f"{a}={100.0 * c / tot_a:.1f}%({c})" for a, c in arch_counts.items())
        print(f"[street_detail] commercial(n={tot_a}): {a_summary}")
    return tris, inst_count, cam_hints
