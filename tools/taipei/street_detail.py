"""100% generic procedural Taiwanese intersection & streetscape emitter.

Works identically for ANY real OSM intersection at ANY compass angle (3-way, 4-way,
diagonal dual-carriageways) using reusable assets/props/*.obj units instanced via
`street_instances.scene` and zero hardcoded prop coordinates.
"""

from __future__ import annotations

import json
import math
import os
import pathlib

from .coords import meters_to_world, wgs84_to_world_xz
from .geometry import ObjBuilder
from .loaders import BuildingFootprint, RoadWay, TerrainSampler, load_osm_buildings
from .road_network import (
    CURB_H,
    Intersection,
    RoadArm,
    UV_ASPHALT,
    UV_CURB,
    UV_PAVER,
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


def _emit_oriented_quad(
    ob: ObjBuilder,
    mat: str,
    cx: float,
    cz: float,
    ux: float,
    uz: float,
    rx: float,
    rz: float,
    s0: float,
    s1: float,
    t0: float,
    t1: float,
    y0: float,
    y1: float,
    uv_scale: float,
) -> None:
    p0 = (cx + ux * s0 + rx * t0, y0, cz + uz * s0 + rz * t0)
    p1 = (cx + ux * s0 + rx * t1, y0, cz + uz * s0 + rz * t1)
    p2 = (cx + ux * s1 + rx * t1, y1, cz + uz * s1 + rz * t1)
    p3 = (cx + ux * s1 + rx * t0, y1, cz + uz * s1 + rz * t0)
    us, vs = uv_scale, uv_scale
    ob.add_quad(
        mat, p0, p1, p2, p3,
        (t0 * us, s0 * vs), (t1 * us, s0 * vs), (t1 * us, s1 * vs), (t0 * us, s1 * vs),
        (0, 1, 0),
    )


def _emit_curb_wall(
    ob: ObjBuilder,
    mat: str,
    p0: tuple[float, float],
    p1: tuple[float, float],
    y_bot0: float,
    y_top0: float,
    y_bot1: float,
    y_top1: float,
) -> None:
    dx, dz = p1[0] - p0[0], p1[1] - p0[1]
    elen = math.hypot(dx, dz)
    if elen < 1e-5:
        return
    ob.add_quad(
        mat,
        (p0[0], y_bot0, p0[1]),
        (p1[0], y_bot1, p1[1]),
        (p1[0], y_top1, p1[1]),
        (p0[0], y_top0, p0[1]),
        (0, 0), (elen * UV_CURB, 0), (elen * UV_CURB, 1), (0, 1),
    )


def _point_in_poly_2d(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    inside = False
    n = len(poly)
    for i in range(n):
        x1, z1 = poly[i]
        x2, z2 = poly[(i + 1) % n]
        if ((z1 > pz) != (z2 > pz)) and (px < (x2 - x1) * (pz - z1) / max(z2 - z1, 1e-12) + x1):
            inside = not inside
    return inside


def _build_slab_box(ob: ObjBuilder, mat: str, x0: float, x1: float, z0: float, z1: float, y_bot: float, y_top: float) -> None:
    if x1 <= x0 or z1 <= z0 or y_top <= y_bot:
        return
    s = UV_CURB
    ob.add_quad(mat, (x0, y_top, z1), (x1, y_top, z1), (x1, y_top, z0), (x0, y_top, z0), (x0 * s, z1 * s), (x1 * s, z1 * s), (x1 * s, z0 * s), (x0 * s, z0 * s), (0, 1, 0))
    ob.add_quad(mat, (x0, y_bot, z1), (x1, y_bot, z1), (x1, y_top, z1), (x0, y_top, z1), (x0 * s, 0), (x1 * s, 0), (x1 * s, 1), (x0 * s, 1), (0, 0, 1))
    ob.add_quad(mat, (x1, y_bot, z0), (x0, y_bot, z0), (x0, y_top, z0), (x1, y_top, z0), (x1 * s, 0), (x0 * s, 0), (x0 * s, 1), (x1 * s, 1), (0, 0, -1))
    ob.add_quad(mat, (x1, y_bot, z1), (x1, y_bot, z0), (x1, y_top, z0), (x1, y_top, z1), (z1 * s, 0), (z0 * s, 0), (z0 * s, 1), (z1 * s, 1), (1, 0, 0))
    ob.add_quad(mat, (x0, y_bot, z0), (x0, y_bot, z1), (x0, y_top, z1), (x0, y_top, z0), (z0 * s, 0), (z1 * s, 0), (z1 * s, 1), (z0 * s, 1), (-1, 0, 0))


def _load_corridor_buildings(osm_dir: pathlib.Path, districts: list[str], cx: float, cz: float, radius: float) -> list[BuildingFootprint]:
    out: list[BuildingFootprint] = []
    for slug in districts:
        p_sum = osm_dir / f"{slug}_summary.json"
        if not p_sum.exists():
            continue
        for b in load_osm_buildings(p_sum, 18.0):
            if math.hypot(b.center_xz[0] - cx, b.center_xz[1] - cz) <= radius:
                out.append(b)
    return out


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
            tx, ty, tz = (float(c) for c in cam["target"])
            yaw = float(cam["yaw"])
            pitch = float(cam["pitch"])
            dist = float(cam["distance"])
            cp = math.cos(pitch)
            eyes.append((tx + math.sin(yaw) * cp * dist, tz + math.cos(yaw) * cp * dist))
    return eyes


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
    intersections: list[Intersection],
    profile: str = "showcase",
    config_path: pathlib.Path | None = None,
) -> tuple[int, int, list[tuple[float, float, float]], dict[str, str]]:
    """Build generic multi-intersection street_detail.obj + street_instances.scene.

    Returns (roadway_tri_count, instance_count, hero_clear_zones, cam_hints_by_id).
    """
    cfg = load_street_config(config_path)
    rules = cfg["rules"]
    curb_h = meters_to_world(float(rules["curb_h_m"]))
    sw_depth = meters_to_world(float(rules["sidewalk_depth_m"]))
    xw_w = meters_to_world(float(rules["crosswalk_width_m"]))
    mark_lift = meters_to_world(float(rules["mark_lift_m"]))
    skirt_drop = meters_to_world(float(rules["skirt_drop_m"]))
    arm_len = meters_to_world(float(rules["arm_detail_length_m"].get(profile, 135.0)))
    lamp_step = meters_to_world(float(rules["lamp_spacing_m"]))
    med_lamp_step = meters_to_world(float(rules["median_lamp_spacing_m"]))
    tree_step = meters_to_world(float(rules["tree_spacing_m"]))
    hedge_step = meters_to_world(float(rules["median_hedge_spacing_m"]))
    bollard_step = meters_to_world(float(rules["bollard_spacing_m"]))
    zebra_step = meters_to_world(float(rules["zebra_spacing_m"]))
    cam_clear_r = meters_to_world(float(rules["camera_clearance_m"]))
    sign_palette = rules["sign_palette"]

    views_json = props_dir.parent / "scenes" / "taipei_views.json"
    cam_eyes = _compute_camera_eyes(views_json)
    osm_dir = props_dir.parent.parent / "data" / "taipei" / "osm"

    ob = ObjBuilder("taipei_city.mtl", xz_decimals=4, y_decimals=4)
    mesh_y = _make_terrain_mesh_sampler(terrain, nx, nz, x0, x1, z0, z1)

    props_rel = os.path.relpath(props_dir, out_dir).replace("\\", "/")
    lines: list[str] = [
        "# Generic procedural multi-intersection streetscape instances.",
        "# Every assets/props/*.obj file is saved ONCE on disk and parsed once by ObjAssetCache.",
        "",
    ]
    inst_count = 0

    def cam_blocked(x: float, z: float, pad: float = 0.0) -> bool:
        lim = cam_clear_r + pad
        return any(math.hypot(x - ex, z - ez) < lim for ex, ez in cam_eyes)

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

    def place_tree(tx: float, ty: float, tz: float, scale: float, seed: int) -> None:
        if cam_blocked(tx, tz, 0.020):
            return
        yaw0 = (seed * 53) % 360
        place("tree_trunk_unit.obj", tx, ty, tz, rot_y=float(yaw0), scale=scale)
        offsets = (
            (0.0, 0.030 * scale, 0.0, 1.05 * scale, yaw0),
            (0.011 * scale, 0.034 * scale, 0.006 * scale, 0.80 * scale, (yaw0 + 115) % 360),
            (-0.010 * scale, 0.032 * scale, -0.007 * scale, 0.78 * scale, (yaw0 + 230) % 360),
        )
        for ox, oy, oz, cs, cyaw in offsets:
            place("tree_canopy_unit.obj", tx + ox, ty + oy, tz + oz, rot_y=float(cyaw), scale=cs)

    hero_clear_zones: list[tuple[float, float, float]] = []
    cam_hints: dict[str, str] = {}

    for f_idx, focus in enumerate(cfg.get("focus_intersections", [])):
        fid = str(focus["id"])
        seed_xz = wgs84_to_world_xz(float(focus["lat"]), float(focus["lon"]))
        junc = find_nearest_intersection(intersections, seed_xz, max_dist=1.8, min_arms=3)
        if junc is None:
            continue

        cx, cz = junc.center_xz
        # Sort arms CCW by azimuth so arm[i] (+r) ALWAYS borders arm[(i+1)%n] (-r)
        arms = sorted(junc.arms, key=lambda a: math.atan2(a.dir_xz[1], a.dir_xz[0]))
        max_hw = max(max(0.055, (a.width_m * 0.5) / 100.0) for a in arms)
        apron_r = max_hw + 0.045
        # Register corridor clear zone so roads_3d.obj skips overlapping geometry cleanly
        hero_clear_zones.append((cx, cz, apron_r + arm_len * 0.92))

        # Level intersection apron height matching terrain mesh across the apron itself
        max_ty = mesh_y(cx, cz)
        min_ty = max_ty
        for ang_i in range(12):
            ang = (ang_i / 12.0) * 2.0 * math.pi
            sy_t = mesh_y(cx + math.cos(ang) * apron_r, cz + math.sin(ang) * apron_r)
            max_ty = max(max_ty, sy_t)
            min_ty = min(min_ty, sy_t)
        y_apron = max_ty + 0.0065
        apron_skirt = max(skirt_drop, (y_apron - min_ty) + 0.08)
        y_sw_apron = y_apron + curb_h

        def arm_elev(arm_obj: RoadArm, s: float, t: float) -> float:
            ux, uz = arm_obj.dir_xz
            rx, rz = -uz, ux
            px, pz = cx + ux * s + rx * t, cz + uz * s + rz * t
            flat_end = apron_r + xw_w + 0.08
            if s <= flat_end:
                return y_apron
            blend = max(0.0, min(1.0, (s - flat_end) / max(0.45, arm_len * 0.65)))
            smooth = blend * blend * (3.0 - 2.0 * blend)
            ter = mesh_y(px, pz) + 0.0115
            return max(ter, y_apron * (1.0 - smooth) + ter * smooth)

        # Compute unobstructed default pedestrian eye-level camera on arm 0's +r corner
        a0_cam = arms[0]
        ux0, uz0 = a0_cam.dir_xz
        rx0, rz0 = -uz0, ux0
        hw0_cam = max(0.055, (a0_cam.width_m * 0.5) / 100.0)
        # Stand at the outer crosswalk edge on the paved corner plaza (in front of signal mast)
        eye_s = apron_r + 0.022
        eye_t = hw0_cam + 0.014
        eye_x = cx + ux0 * eye_s + rx0 * eye_t
        eye_z = cz + uz0 * eye_s + rz0 * eye_t
        cam_eyes.append((eye_x, eye_z))

        # 1. Watertight central asphalt intersection disc covering all road-arm corner diagonals
        n_disc = 24
        center_v = (cx, y_apron, cz)
        disc_r = math.hypot(apron_r, max_hw) + 0.022
        for i in range(n_disc):
            a0 = (i / n_disc) * 2.0 * math.pi
            a1 = ((i + 1) / n_disc) * 2.0 * math.pi
            p0 = (cx + math.cos(a0) * disc_r, y_apron, cz + math.sin(a0) * disc_r)
            p1 = (cx + math.cos(a1) * disc_r, y_apron, cz + math.sin(a1) * disc_r)
            ob.add_tri("taipei_asphalt", center_v, p1, p0, (0, 0), (disc_r * UV_ASPHALT, 0), (0, disc_r * UV_ASPHALT), normal=(0, 1, 0))
            _emit_curb_wall(
                ob, "taipei_curb",
                (p1[0], p1[2]), (p0[0], p0[2]),
                y_apron - apron_skirt, y_apron, y_apron - apron_skirt, y_apron,
            )

        # 1b. Continuous corner sidewalk plazas connecting every adjacent arm pair (arm[i] +r -> arm[i+1] -r)
        for ai in range(len(arms)):
            a_cur = arms[ai]
            a_nxt = arms[(ai + 1) % len(arms)]
            ang0 = math.atan2(a_cur.dir_xz[1], a_cur.dir_xz[0])
            ang1 = math.atan2(a_nxt.dir_xz[1], a_nxt.dir_xz[0])
            d_ang = (ang1 - ang0) % (2.0 * math.pi)
            if d_ang <= 0.15 or d_ang >= math.pi * 0.95:
                continue
            hw_c = max(0.055, (a_cur.width_m * 0.5) / 100.0)
            hw_n = max(0.055, (a_nxt.width_m * 0.5) / 100.0)
            uxc, uzc = a_cur.dir_xz
            rxc, rzc = -uzc, uxc
            uxn, uzn = a_nxt.dir_xz
            rxn, rzn = -uzn, uxn
            pi0 = (cx + uxc * apron_r + rxc * hw_c, cz + uzc * apron_r + rzc * hw_c)
            po0 = (cx + uxc * apron_r + rxc * (hw_c + sw_depth), cz + uzc * apron_r + rzc * (hw_c + sw_depth))
            pi1 = (cx + uxn * apron_r - rxn * hw_n, cz + uzn * apron_r - rzn * hw_n)
            po1 = (cx + uxn * apron_r - rxn * (hw_n + sw_depth), cz + uzn * apron_r - rzn * (hw_n + sw_depth))
            ob.add_quad(
                "taipei_sidewalk",
                (pi0[0], y_sw_apron, pi0[1]),
                (pi1[0], y_sw_apron, pi1[1]),
                (po1[0], y_sw_apron, po1[1]),
                (po0[0], y_sw_apron, po0[1]),
                (0.0, 0.0), (0.0, sw_depth * UV_PAVER), (sw_depth * UV_PAVER, sw_depth * UV_PAVER), (sw_depth * UV_PAVER, 0.0),
                (0, 1, 0),
            )
            _emit_curb_wall(ob, "taipei_curb", pi0, pi1, y_apron - apron_skirt, y_sw_apron, y_apron - apron_skirt, y_sw_apron)
            _emit_curb_wall(ob, "taipei_curb", po1, po0, y_apron - apron_skirt, y_sw_apron, y_apron - apron_skirt, y_sw_apron)

        # 2. Load nearby real OSM buildings for collision avoidance, qilou, facade relief & water tanks
        corridor_blds = _load_corridor_buildings(osm_dir, list(focus.get("districts", [])), cx, cz, apron_r + arm_len + 0.35)

        def inside_building(x: float, z: float) -> bool:
            for b in corridor_blds:
                if math.hypot(b.center_xz[0] - x, b.center_xz[1] - z) > 0.65:
                    continue
                if _point_in_poly_2d(x, z, b.poly_xz):
                    return True
            return False

        lines.append(f"# === Generic intersection: {focus.get('name', fid)} ({len(arms)} OSM arms at ({cx:.2f}, {cz:.2f})) ===")

        # 3. Emit EVERY road arm identically in its true local (ux, uz) / (rx, rz) frame
        segs = max(4, int(math.ceil(arm_len / 0.25)))
        seg_ds = arm_len / segs
        for a_idx, arm in enumerate(arms):
            ux, uz = arm.dir_xz
            rx, rz = -uz, ux
            hw = max(0.055, (arm.width_m * 0.5) / 100.0)
            rot_arm = _rot_pos_x(ux, uz)         # prop +X points OUTWARD along arm
            rot_in = _rot_pos_x(-ux, -uz)        # prop +X points INWARD toward center
            rot_sig = _rot_neg_z(-rx, -rz)       # mast arm spans -r; signal face -X looks -u (toward incoming traffic!)
            s_base = apron_r

            # Segmented asphalt + raised sidewalks + watertight granite curbs/skirts + lane markings
            for si in range(segs):
                s0 = s_base + si * seg_ds
                s1 = s0 + seg_ds
                y0 = arm_elev(arm, s0, 0.0)
                y1 = arm_elev(arm, s1, 0.0)
                seg_sk = max(apron_skirt, skirt_drop)
                _emit_oriented_quad(ob, "taipei_asphalt", cx, cz, ux, uz, rx, rz, s0, s1, -hw, hw, y0, y1, UV_ASPHALT)
                # Right (+r) and Left (-r) raised tiled concrete sidewalks
                _emit_oriented_quad(ob, "taipei_sidewalk", cx, cz, ux, uz, rx, rz, s0, s1, hw, hw + sw_depth, y0 + curb_h, y1 + curb_h, UV_PAVER)
                _emit_oriented_quad(ob, "taipei_sidewalk", cx, cz, ux, uz, rx, rz, s0, s1, -hw - sw_depth, -hw, y0 + curb_h, y1 + curb_h, UV_PAVER)
                # Inner curb vertical risers (facing road)
                rp0 = (cx + ux * s0 + rx * hw, cz + uz * s0 + rz * hw)
                rp1 = (cx + ux * s1 + rx * hw, cz + uz * s1 + rz * hw)
                _emit_curb_wall(ob, "taipei_curb", rp0, rp1, y0 - seg_sk, y0 + curb_h, y1 - seg_sk, y1 + curb_h)
                lp0 = (cx + ux * s0 - rx * hw, cz + uz * s0 - rz * hw)
                lp1 = (cx + ux * s1 - rx * hw, cz + uz * s1 - rz * hw)
                _emit_curb_wall(ob, "taipei_curb", lp1, lp0, y1 - seg_sk, y1 + curb_h, y0 - seg_sk, y0 + curb_h)
                # Outer sidewalk skirts (prevent floating edges on sloping DEM)
                rop0 = (cx + ux * s0 + rx * (hw + sw_depth), cz + uz * s0 + rz * (hw + sw_depth))
                rop1 = (cx + ux * s1 + rx * (hw + sw_depth), cz + uz * s1 + rz * (hw + sw_depth))
                _emit_curb_wall(ob, "taipei_curb", rop1, rop0, y1 - seg_sk, y1 + curb_h, y0 - seg_sk, y0 + curb_h)
                lop0 = (cx + ux * s0 - rx * (hw + sw_depth), cz + uz * s0 - rz * (hw + sw_depth))
                lop1 = (cx + ux * s1 - rx * (hw + sw_depth), cz + uz * s1 - rz * (hw + sw_depth))
                _emit_curb_wall(ob, "taipei_curb", lop0, lop1, y0 - seg_sk, y0 + curb_h, y1 - seg_sk, y1 + curb_h)
                # Front sidewalk end-caps at s = s_base (facing intersection apron)
                if si == 0:
                    _emit_curb_wall(ob, "taipei_curb", rop0, rp0, y0 - seg_sk, y0 + curb_h, y0 - seg_sk, y0 + curb_h)
                    _emit_curb_wall(ob, "taipei_curb", lp0, lop0, y0 - seg_sk, y0 + curb_h, y0 - seg_sk, y0 + curb_h)

                # Center double-yellow line or raised median curb
                if arm.has_median and hw >= 0.110 and s0 >= s_base + xw_w + 0.06:
                    _emit_oriented_quad(ob, "taipei_curb", cx, cz, ux, uz, rx, rz, s0, s1, -0.011, 0.011, y0 + curb_h, y1 + curb_h, UV_CURB)
                elif not arm.oneway:
                    _emit_oriented_quad(ob, "taipei_road_yellow", cx, cz, ux, uz, rx, rz, s0, s1, -0.0022, -0.0008, y0 + mark_lift, y1 + mark_lift, 1.0)
                    _emit_oriented_quad(ob, "taipei_road_yellow", cx, cz, ux, uz, rx, rz, s0, s1, 0.0008, 0.0022, y0 + mark_lift, y1 + mark_lift, 1.0)

                # Dashed white lane lines
                if hw >= 0.085 and s0 >= s_base + xw_w + 0.04:
                    for frac in (-0.66, -0.33, 0.33, 0.66):
                        lt = hw * frac
                        _emit_oriented_quad(ob, "taipei_road_white", cx, cz, ux, uz, rx, rz, s0 + 0.03, min(s1, s0 + 0.12), lt - 0.0008, lt + 0.0008, y0 + mark_lift, y1 + mark_lift, 1.0)

            # Emerald-green crosswalk backing strip (綠底行穿線) + beveled white zebra stripes (斑馬線)
            s_xw0 = s_base + 0.004
            s_xw1 = s_xw0 + xw_w
            y_xw = arm_elev(arm, 0.5 * (s_xw0 + s_xw1), 0.0)
            _emit_oriented_quad(ob, "taipei_road_green", cx, cz, ux, uz, rx, rz, s_xw0, s_xw1, -hw + 0.003, hw - 0.003, y_xw + mark_lift * 0.45, y_xw + mark_lift * 0.45, 1.0)
            t_cur = -hw + 0.012
            while t_cur < hw - 0.008:
                zx = cx + ux * (0.5 * (s_xw0 + s_xw1)) + rx * t_cur
                zz = cz + uz * (0.5 * (s_xw0 + s_xw1)) + rz * t_cur
                place("zebra_stripe_unit.obj", zx, y_xw, zz, rot_y=rot_arm)
                t_cur += zebra_step

            # Red no-parking curb lines (紅線) near corners on both sides
            _emit_oriented_quad(ob, "taipei_curb_red", cx, cz, ux, uz, rx, rz, s_base, s_base + 0.14, hw - 0.0022, hw - 0.0002, y_xw + mark_lift, y_xw + mark_lift, 1.0)
            _emit_oriented_quad(ob, "taipei_curb_red", cx, cz, ux, uz, rx, rz, s_base, s_base + 0.14, -hw + 0.0002, -hw + 0.0022, y_xw + mark_lift, y_xw + mark_lift, 1.0)

            # Stop line & scooter waiting box (機車停等區) on incoming (-r) lanes
            if not arm.oneway:
                s_st = s_xw1 + 0.018
                _emit_oriented_quad(ob, "taipei_road_white", cx, cz, ux, uz, rx, rz, s_st, s_st + 0.005, -hw + 0.004, -0.006, y_xw + mark_lift, y_xw + mark_lift, 1.0)
                _emit_oriented_quad(ob, "taipei_road_white", cx, cz, ux, uz, rx, rz, s_st + 0.048, s_st + 0.052, -hw + 0.004, -0.006, y_xw + mark_lift, y_xw + mark_lift, 1.0)

            # Tactile paving & corner stainless steel bollards on BOTH corners of every arm
            for side in (-1.0, 1.0):
                t_tac = side * (hw + 0.008)
                for ds in (0.012, 0.032, 0.052):
                    sx = cx + ux * (s_xw0 + ds) + rx * t_tac
                    sz = cz + uz * (s_xw0 + ds) + rz * t_tac
                    if not inside_building(sx, sz):
                        place("tactile_tile_unit.obj", sx, arm_elev(arm, s_xw0 + ds, t_tac) + curb_h, sz, rot_y=_rot_neg_z(-ux, -uz))
                t_bol = side * (hw + 0.006)
                for bi in range(4):
                    sb = s_xw0 + 0.006 + bi * bollard_step
                    bx = cx + ux * sb + rx * t_bol
                    bz = cz + uz * sb + rz * t_bol
                    if not inside_building(bx, bz) and not cam_blocked(bx, bz, 0.008):
                        place("bollard_post.obj", bx, arm_elev(arm, sb, t_bol) + curb_h, bz)

            # Cantilever traffic mast + 3-aspect housing + active RED lens + emerald street sign + pedestrian signal
            s_pole = s_xw1 + 0.020
            t_pole = hw + 0.016
            px = cx + ux * s_pole + rx * t_pole
            pz = cz + uz * s_pole + rz * t_pole
            py = arm_elev(arm, s_pole, t_pole) + curb_h
            if not inside_building(px, pz) and not cam_blocked(px, pz, 0.012):
                place("pole_base_plinth.obj", px, py, pz, rot_y=rot_sig)
                place("traffic_mast_cantilever.obj", px, py, pz, rot_y=rot_sig)
                # Housing hangs 6.4 m along mast arm (-r direction)
                hx = px - rx * 0.064
                hz = pz - rz * 0.064
                hy = py + 0.0528
                place("traffic_signal_housing_3.obj", hx, hy, hz, rot_y=rot_sig)
                # Active RED emissive lens facing oncoming traffic along -u
                face_dx, face_dz = -ux * 0.0021, -uz * 0.0021
                for li, l_off in enumerate((-0.0048, 0.0, 0.0048)):
                    lx = hx + face_dx + rx * l_off
                    lz = hz + face_dz + rz * l_off
                    ex = "mat emissive albedo 1.0 0.04 0.02 emission 12.0" if li == 0 else ""
                    place("signal_lens.obj", lx, hy, lz, rot_y=rot_sig, extra=ex)
                place("street_sign_blade.obj", px - rx * 0.030, py + 0.0532, pz - rz * 0.030, rot_y=rot_sig)

            # Opposite pedestrian countdown/stop signal post on -r corner
            ppx = cx + ux * (s_xw1 + 0.014) - rx * (hw + 0.012)
            ppz = cz + uz * (s_xw1 + 0.014) - rz * (hw + 0.012)
            if not inside_building(ppx, ppz) and not cam_blocked(ppx, ppz, 0.010):
                place("pedestrian_signal_post.obj", ppx, arm_elev(arm, s_xw1 + 0.014, -hw - 0.012) + curb_h, ppz, rot_y=rot_sig)

            # Sidewalk utility props (hydrant, bin, utility box) on major arms
            if arm.hw_class >= 3:
                for p_obj, ds, side, rot_o in (
                    ("hydrant_taipei.obj", 0.046, 1.0, rot_arm),
                    ("trash_bin_taipei.obj", 0.068, 1.0, rot_arm),
                    ("utility_box_taipei.obj", 0.095, -1.0, rot_in),
                ):
                    sx = cx + ux * (s_xw1 + ds) + rx * side * (hw + 0.022)
                    sz = cz + uz * (s_xw1 + ds) + rz * side * (hw + 0.022)
                    if not inside_building(sx, sz) and not cam_blocked(sx, sz, 0.012):
                        place(p_obj, sx, arm_elev(arm, s_xw1 + ds, side * (hw + 0.022)) + curb_h, sz, rot_y=rot_o)

            # Arterial street lamps, trees & median planter hedges along arm
            s_cur = s_xw1 + 0.14
            l_idx = 0
            while s_cur < arm_len + s_base - 0.10:
                for side in (-1.0, 1.0):
                    t_l = side * (hw + 0.018)
                    lx = cx + ux * s_cur + rx * t_l
                    lz = cz + uz * s_cur + rz * t_l
                    if not inside_building(lx, lz) and not cam_blocked(lx, lz, 0.015):
                        ly = arm_elev(arm, s_cur, t_l) + curb_h
                        arm_ry = _rot_neg_z(-side * rx, -side * rz)
                        place("pole_base_plinth.obj", lx, ly, lz, scale=0.82)
                        place("street_lamp_pole.obj", lx, ly, lz)
                        place("street_lamp_arm.obj", lx, ly + 0.0695, lz, rot_y=arm_ry)
                if arm.has_median and hw >= 0.110 and l_idx % 2 == 0:
                    mx = cx + ux * (s_cur + 0.08)
                    mz = cz + uz * (s_cur + 0.08)
                    my = arm_elev(arm, s_cur + 0.08, 0.0) + curb_h
                    place("pole_base_plinth.obj", mx, my, mz, scale=0.78)
                    place("street_lamp_pole.obj", mx, my, mz)
                    place("street_lamp_arm.obj", mx, my + 0.0695, mz, rot_y=_rot_neg_z(rx, rz))
                    place("street_lamp_arm.obj", mx, my + 0.0695, mz, rot_y=_rot_neg_z(-rx, -rz))
                s_cur += lamp_step
                l_idx += 1

            s_tr = s_xw1 + 0.24
            t_idx = 0
            while s_tr < arm_len + s_base - 0.12:
                for side in (-1.0, 1.0):
                    t_pos = side * (hw + 0.044)
                    tx = cx + ux * s_tr + rx * t_pos
                    tz = cz + uz * s_tr + rz * t_pos
                    if not inside_building(tx, tz):
                        place_tree(tx, arm_elev(arm, s_tr, t_pos) + curb_h, tz, 0.96 + 0.14 * ((t_idx + int(side > 0)) % 3), f_idx * 100 + a_idx * 23 + t_idx)
                if arm.has_median and hw >= 0.110 and s_tr < arm_len + s_base - 0.22:
                    hx = cx + ux * (s_tr + 0.14)
                    hz = cz + uz * (s_tr + 0.14)
                    place("planter_hedge_unit.obj", hx, arm_elev(arm, s_tr + 0.14, 0.0) + curb_h, hz, rot_y=rot_arm)
                s_tr += tree_step
                t_idx += 1

            # Bus shelter, YouBike 2.0, MRT entrance & overhead gantry on primary/major arms
            if arm.hw_class >= 3 and a_idx % 2 == 0:
                s_bs = s_xw1 + 0.36
                if s_bs < arm_len + s_base - 0.10:
                    bx = cx + ux * s_bs + rx * (hw + 0.046)
                    bz = cz + uz * s_bs + rz * (hw + 0.046)
                    if not inside_building(bx, bz) and not cam_blocked(bx, bz, 0.03):
                        place("bus_shelter_unit.obj", bx, arm_elev(arm, s_bs, hw + 0.046) + curb_h, bz, rot_y=_rot_neg_z(-rx, -rz))
            if focus.get("has_gantry") and arm.hw_class >= 4 and hw >= 0.105 and a_idx == 0:
                s_g = s_xw1 + 0.56
                gx = cx + ux * s_g + rx * (hw * 0.48)
                gz = cz + uz * s_g + rz * (hw * 0.48)
                place("overhead_gantry_sign.obj", gx, arm_elev(arm, s_g, hw * 0.48), gz, rot_y=_rot_pos_x(ux, uz))
            if focus.get("has_mrt") and arm.hw_class >= 4 and a_idx == 0:
                s_m = s_xw1 + 0.48
                mx = cx + ux * s_m - rx * (hw + 0.042)
                mz = cz + uz * s_m - rz * (hw + 0.042)
                if not inside_building(mx, mz) and not cam_blocked(mx, mz, 0.04):
                    place("mrt_entrance_canopy.obj", mx, arm_elev(arm, s_m, -hw - 0.042) + curb_h, mz, rot_y=rot_arm)
            if focus.get("has_youbike") and arm.hw_class >= 3 and a_idx == 1:
                s_yb = s_xw1 + 0.28
                yx = cx + ux * s_yb + rx * (hw + 0.036)
                yz = cz + uz * s_yb + rz * (hw + 0.036)
                if not inside_building(yx, yz) and not cam_blocked(yx, yz, 0.03):
                    place("youbike_rack_unit.obj", yx, arm_elev(arm, s_yb, hw + 0.036) + curb_h, yz, rot_y=_rot_neg_z(-rx, -rz))

            # Right-hand-traffic vehicles & queued commuter scooters along real lanes
            lane_out = hw * 0.42
            lane_in = -hw * 0.42
            for v_obj, s_v, t_v, r_v in (
                ("sedan_taxi_taipei.obj", s_xw1 + 0.19, lane_out, rot_arm),
                ("sedan_car_taipei.obj", s_xw1 + 0.34, lane_in, rot_in),
                ("city_bus_taipei.obj", s_xw1 + 0.50, hw * 0.72, rot_arm) if arm.hw_class >= 4 else ("sedan_taxi_taipei.obj", s_xw1 + 0.50, lane_out, rot_arm),
            ):
                if s_v > arm_len + s_base - 0.08:
                    continue
                vx = cx + ux * s_v + rx * t_v
                vz = cz + uz * s_v + rz * t_v
                if not cam_blocked(vx, vz, 0.04):
                    place(v_obj, vx, arm_elev(arm, s_v, t_v), vz, rot_y=r_v)

            if not arm.oneway:
                for sc_i, dt in enumerate((0.025, 0.048, 0.070)):
                    sc_s = s_xw1 + 0.038 + (sc_i % 2) * 0.012
                    sc_t = -dt
                    if abs(sc_t) < hw - 0.015:
                        sx = cx + ux * sc_s + rx * sc_t
                        sz = cz + uz * sc_s + rz * sc_t
                        if not cam_blocked(sx, sz, 0.025):
                            place("scooter_taipei.obj", sx, arm_elev(arm, sc_s, sc_t), sz, rot_y=rot_in)

            # Lane arrows, drain grates & manhole covers
            for la_s, la_t, la_r in ((s_xw1 + 0.10, lane_in, rot_in), (s_xw1 + 0.14, lane_out, rot_arm)):
                ax = cx + ux * la_s + rx * la_t
                az = cz + uz * la_s + rz * la_t
                place("lane_arrow_unit.obj", ax, arm_elev(arm, la_s, la_t), az, rot_y=la_r)
            for ds in (0.04, 0.18, 0.36):
                for side in (-1.0, 1.0):
                    dgx = cx + ux * (s_xw1 + ds) + rx * side * (hw - 0.006)
                    dgz = cz + uz * (s_xw1 + ds) + rz * side * (hw - 0.006)
                    place("drain_grate_unit.obj", dgx, arm_elev(arm, s_xw1 + ds, side * (hw - 0.006)), dgz, rot_y=rot_arm)
            mx = cx + ux * (s_xw1 + 0.22) + rx * (hw * 0.18)
            mz = cz + uz * (s_xw1 + 0.22) + rz * (hw * 0.18)
            place("manhole_cover_unit.obj", mx, arm_elev(arm, s_xw1 + 0.22, hw * 0.18), mz)

        # 4. Automatic building facade dressing (qilou arcades, framed vertical signs, balconies, AC units, water tanks)
        facade_used = 0
        tank_used = 0
        max_facades = int(rules.get("hero_facade_max_per_arm", 3)) * len(arms)
        max_tanks = int(rules.get("water_tank_max_per_intersection", 6))
        for b_idx, b in enumerate(corridor_blds):
            bx, bz = b.center_xz
            dist_c = math.hypot(bx - cx, bz - cz)
            if dist_c > apron_r + min(arm_len, 1.15):
                continue
            by0 = terrain.sample_y(bx, bz)
            if tank_used < max_tanks and 10.0 <= b.height_m <= 34.0 and dist_c >= apron_r + 0.14:
                ry = by0 + meters_to_world(b.height_m)
                place("rooftop_water_tank.obj", bx - 0.012, ry, bz - 0.008, rot_y=float((tank_used * 45) % 360))
                place("rooftop_water_tank.obj", bx + 0.012, ry, bz + 0.008, rot_y=float((tank_used * 45 + 120) % 360), scale=0.88)
                tank_used += 1

            if facade_used >= max_facades or b.height_m < 10.0:
                continue
            # Find edge facing closest arm centerline
            best = None
            best_d = 1e9
            pts = b.poly_xz
            for ei in range(len(pts)):
                p0, p1 = pts[ei], pts[(ei + 1) % len(pts)]
                ex, ez = p1[0] - p0[0], p1[1] - p0[1]
                elen = math.hypot(ex, ez)
                if elen < 0.055:
                    continue
                emx, emz = 0.5 * (p0[0] + p1[0]), 0.5 * (p0[1] + p1[1])
                nx_e, nz_e = -ez / elen, ex / elen
                if nx_e * (emx - bx) + nz_e * (emz - bz) < 0.0:
                    nx_e, nz_e = -nx_e, -nz_e
                # Distance from edge midpoint to nearest arm centerline
                for arm in arms:
                    ux, uz = arm.dir_xz
                    rx, rz = -uz, ux
                    s_p = (emx - cx) * ux + (emz - cz) * uz
                    t_p = abs((emx - cx) * rx + (emz - cz) * rz)
                    hw_a = max(0.055, (arm.width_m * 0.5) / 100.0)
                    if apron_r <= s_p <= apron_r + 0.85 and hw_a + 0.020 <= t_p <= hw_a + 0.19:
                        if t_p < best_d:
                            best_d = t_p
                            best = (p0, p1, emx, emz, nx_e, nz_e, ex, ez, elen)
            if not best:
                continue
            p0, p1, emx, emz, nx_e, nz_e, ex, ez, elen = best
            f_rot = _rot_neg_z(nx_e, nz_e)
            # Ground-floor qilou arcade bay + 1 framed backlit vertical sign
            ax = emx + nx_e * 0.018
            az = emz + nz_e * 0.018
            if not cam_blocked(ax, az, 0.045):
                place("shopfront_arcade_unit.obj", ax, by0 + 0.012, az, rot_y=f_rot)
                sp = sign_palette[(f_idx * 7 + b_idx) % len(sign_palette)]
                alb = sp["albedo"]
                em_v = float(sp["emission"])
                sx = emx + nx_e * 0.014
                sz = emz + nz_e * 0.014
                sy = by0 + 0.068 + 0.010 * (b_idx % 3)
                place("vertical_sign_frame.obj", sx, sy, sz, rot_y=f_rot)
                place("vertical_sign_unit.obj", sx, sy, sz, rot_y=f_rot,
                      extra=f"mat emissive albedo {alb[0]:.2f} {alb[1]:.2f} {alb[2]:.2f} emission {em_v:.2f}")
            # Upper-floor 3D balcony slabs + split-AC condensers
            max_fl = min(5, max(2, int(b.height_m // 3.4) - 1))
            for fl in range(2, max_fl + 1):
                fy = by0 + meters_to_world(fl * 3.4)
                px = emx + nx_e * 0.002
                pz = emz + nz_e * 0.002
                if fl % 2 == 0:
                    place("balcony_bay_unit.obj", px, fy, pz, rot_y=f_rot)
                place("ac_unit_taipei.obj", px + (ex / elen) * 0.012, fy + 0.004, pz + (ez / elen) * 0.012, rot_y=f_rot)
            facade_used += 1

        # Emit default unobstructed pedestrian eye-level camera hint matching (eye_x, eye_z)
        eye_y = arm_elev(a0_cam, eye_s, eye_t) + curb_h + 0.0170
        tx, ty, tz = cx - ux0 * 0.60, eye_y + 0.11, cz - uz0 * 0.60
        dx_c, dy_c, dz_c = tx - eye_x, ty - eye_y, tz - eye_z
        dl = max(1e-6, math.sqrt(dx_c * dx_c + dy_c * dy_c + dz_c * dz_c))
        pitch_c = -math.asin(max(-1.0, min(1.0, dy_c / dl)))
        yaw_c = math.atan2(-dx_c / dl, -dz_c / dl)
        cam_hints[fid] = f"{tx:.4f},{ty:.4f},{tz:.4f},{yaw_c:.4f},{pitch_c:.4f},{dl:.2f},64.0"
        lines.append("")

    # 5. Generic riverside promenades from config (floodwalls + reused street lamps, bollards & park trees)
    for rp in cfg.get("riverside_promenades", []):
        lines.append(f"# Riverside promenade: {rp['id']} (cross-district prop reuse)")
        fz = float(rp["floodwall_z"])
        _build_slab_box(ob, "taipei_curb", float(rp["floodwall_x0"]), float(rp["floodwall_x1"]), fz - 0.04, fz + 0.04, 0.0, 0.195)
        for px in rp["lamp_xs"]:
            pz = float(rp["lamp_z"])
            py = max(terrain.sample_y(float(px), pz), float(rp["min_terrain_y"])) + float(rp["y_lift"])
            place("pole_base_plinth.obj", float(px), py, pz, scale=0.80)
            place("street_lamp_pole.obj", float(px), py, pz)
            place("street_lamp_arm.obj", float(px), py + 0.0695, pz, rot_y=0.0)
            place("bollard_post.obj", float(px) + 0.04, py, pz - 0.03)
            place("bollard_post.obj", float(px) - 0.04, py, pz - 0.03)
        for idx, (tx, tz, sc) in enumerate(rp["trees"]):
            ty = max(terrain.sample_y(float(tx), float(tz)), 0.14) + 0.010
            place_tree(float(tx), ty, float(tz), float(sc), idx + 300)
        lines.append("")

    tris = ob.write(
        out_dir / "street_detail.obj",
        "Generic multi-intersection procedural roadway/sidewalk slabs & floodwalls",
    )
    (out_dir / "street_instances.scene").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return tris, inst_count, hero_clear_zones, cam_hints
