"""Generate compact parametric `.scene` directives for all real elevated Taipei structures.

Uses C++23 `src/io/proc_mesh.{h,cpp}` (`sweep` + quantized BLAS-instanced `pillar`) so every
variable-length/width/height/shape elevated object is synthesized cleanly on the fly:
  1. Elevated expressways & highway bridges (`box_deck` + acoustic barriers + `hammerhead`/`portal` piers)
  2. Elevated MRT & rail viaducts (`u_guideway` dual-track concrete trough + steel rails + piers)
  3. Pedestrian overpasses & covered Xinyi skywalks (`skybridge` + glass canopy + ribs + `column` piers)
  4. River floodwalls / levees (`wall`, tapered concrete bank walls)
  5. Raised boulevard medians (`wall`, low 35 cm concrete island outside upgraded intersections)
"""

from __future__ import annotations

import math
import pathlib

from .bridges import is_excluded_by_bridge
from .loaders import MAJOR_RIVER_CHANNELS, ElevatedRailWay, FloodwallWay, RoadWay, SkybridgeWay, TransitNode
from .road_network import IntersectionApron, _clean_polyline, _clip_segment_outside_circles, _simplify_poly, _split_long_segs
from .road_topology import (
    TROUGH_WALL_H,
    TUNNEL_CLEAR_H,
    TUNNEL_COVER_DEPTH,
    RoadTopologyGraph,
    extract_vehicular_tunnel_plans,
    find_lifted_ramp_indices,
    solve_elevated_way_plans,
)


def has_3d_sidewalk(rw: RoadWay) -> bool:
    """True for arterial boulevards that receive physical 15 cm raised 3D sidewalks & granite curbs."""
    return (
        not rw.is_tunnel
        and rw.layer == 0
        and (rw.flags & 1) == 0
        and (rw.hw_class >= 4 or (rw.hw_class == 3 and rw.width_m >= 16.0))
    )


def _near_river(x: float, z: float, pad: float = 0.05) -> bool:
    for pts, hw in MAJOR_RIVER_CHANNELS:
        lim = hw + pad
        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            l2 = dx * dx + dz * dz
            t = 0.0 if l2 < 1e-8 else max(0.0, min(1.0, ((x - ax) * dx + (z - az) * dz) / l2))
            if math.hypot(x - (ax + t * dx), z - (az + t * dz)) <= lim:
                return True
    return False


def _fmt_pts(pts3: list[tuple[float, float, float]]) -> str:
    return ";".join(f"{x:.3f},{y:.4f},{z:.3f}" for x, y, z in pts3)


def _split_around_bridges_with_offs(
    pts: list[tuple[float, float]],
    offs: list[float],
    extra_pad: float = 0.08,
) -> list[tuple[list[tuple[float, float]], list[float]]]:
    chains: list[tuple[list[tuple[float, float]], list[float]]] = []
    cur_p: list[tuple[float, float]] = []
    cur_o: list[float] = []
    for i in range(len(pts) - 1):
        ax, az = pts[i]
        bx, bz = pts[i + 1]
        mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
        if is_excluded_by_bridge(mx, mz, extra_pad=extra_pad):
            if len(cur_p) >= 2:
                chains.append((cur_p, cur_o))
            cur_p, cur_o = [], []
        else:
            if not cur_p:
                cur_p = [(ax, az), (bx, bz)]
                cur_o = [offs[i], offs[i + 1]]
            else:
                cur_p.append((bx, bz))
                cur_o.append(offs[i + 1])
    if len(cur_p) >= 2:
        chains.append((cur_p, cur_o))
    return chains


def _split_around_bridges(pts: list[tuple[float, float]], extra_pad: float = 0.08) -> list[list[tuple[float, float]]]:
    chains: list[list[tuple[float, float]]] = []
    cur: list[tuple[float, float]] = []
    for i in range(len(pts) - 1):
        ax, az = pts[i]
        bx, bz = pts[i + 1]
        mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
        if is_excluded_by_bridge(mx, mz, extra_pad=extra_pad):
            if len(cur) >= 2:
                chains.append(cur)
            cur = []
        else:
            if not cur:
                cur = [(ax, az), (bx, bz)]
            else:
                cur.append((bx, bz))
    if len(cur) >= 2:
        chains.append(cur)
    return chains


def _chain_polylines(items: list, key_fn, allow_reverse_fn, tol: float = 0.015, min_dot: float = 0.75) -> list:
    """Greedily chain tangent-aligned consecutive OSM ways sharing identical attributes."""
    if len(items) < 2:
        return items

    def unit_tan(p0: tuple[float, float], p1: tuple[float, float]) -> tuple[float, float] | None:
        dx, dz = p1[0] - p0[0], p1[1] - p0[1]
        l = math.hypot(dx, dz)
        return (dx / l, dz / l) if l > 1e-6 else None

    groups: dict[tuple, list] = {}
    for it in items:
        if len(it.pts_xz) >= 2:
            groups.setdefault(key_fn(it), []).append(it)

    out = []
    for grp in groups.values():
        used = [False] * len(grp)
        for start_i in range(len(grp)):
            if used[start_i]:
                continue
            used[start_i] = True
            base = grp[start_i]
            pts = list(base.pts_xz)
            can_rev = allow_reverse_fn(base)

            # Extend forward from tail, then backward from head
            for _pass in range(2):
                changed = True
                while changed:
                    changed = False
                    tail = pts[-1]
                    t_out = unit_tan(pts[-2], pts[-1])
                    if t_out is None:
                        break
                    best_j = -1
                    best_rev = False
                    best_d = tol
                    for j, cand in enumerate(grp):
                        if used[j]:
                            continue
                        cp = cand.pts_xz
                        d_fwd = math.hypot(cp[0][0] - tail[0], cp[0][1] - tail[1])
                        if d_fwd <= best_d:
                            t_in = unit_tan(cp[0], cp[1])
                            if t_in and (t_out[0] * t_in[0] + t_out[1] * t_in[1]) >= min_dot:
                                best_d, best_j, best_rev = d_fwd, j, False
                        if can_rev:
                            d_rev = math.hypot(cp[-1][0] - tail[0], cp[-1][1] - tail[1])
                            if d_rev <= best_d:
                                t_in = unit_tan(cp[-1], cp[-2])
                                if t_in and (t_out[0] * t_in[0] + t_out[1] * t_in[1]) >= min_dot:
                                    best_d, best_j, best_rev = d_rev, j, True
                    if best_j >= 0:
                        used[best_j] = True
                        cp = list(reversed(grp[best_j].pts_xz)) if best_rev else grp[best_j].pts_xz
                        pts.extend(cp[1:])
                        changed = True
                if _pass == 0:
                    pts.reverse()
            pts.reverse()
            out.append((base, pts))
    return out


def _cum_len(pts: list[tuple[float, float]]) -> list[float]:
    s = [0.0]
    for i in range(len(pts) - 1):
        s.append(s[-1] + math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]))
    return s


def _dedup_parallel_rail(rails: list[ElevatedRailWay]) -> list[ElevatedRailWay]:
    """Merge near-parallel twin-track OSM centerlines (within 7 m & 20°) into a single 9.2 m dual-track viaduct."""
    if not rails:
        return []
    ordered = sorted(rails, key=lambda r: (r.width_m, _cum_len(r.pts_xz)[-1]), reverse=True)
    # Sample spatial buckets of kept viaduct midpoints & tangent directions
    cell = 0.25
    grid: dict[tuple[int, int], list[tuple[float, float, float, float, int]]] = {}
    kept: list[ElevatedRailWay] = []
    for rw in ordered:
        pts = rw.pts_xz
        # Check if >= 60% of sample points fall closely parallel to an already-kept viaduct at same layer
        n_check = 0
        n_dup = 0
        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            slen = math.hypot(dx, dz)
            if slen < 1e-4:
                continue
            tx, tz = dx / slen, dz / slen
            steps = max(1, int(math.ceil(slen / 0.14)))
            for k in range(steps):
                t = (k + 0.5) / steps
                px, pz = ax + dx * t, az + dz * t
                n_check += 1
                gx, gz = int(math.floor(px / cell)), int(math.floor(pz / cell))
                matched = False
                for dz_i in (-1, 0, 1):
                    for dx_i in (-1, 0, 1):
                        for ox, oz, otx, otz, olay in grid.get((gx + dx_i, gz + dz_i), ()):
                            if abs(olay - rw.layer) > 2:
                                continue
                            if math.hypot(px - ox, pz - oz) <= 0.115 and abs(tx * otx + tz * otz) >= 0.90:
                                matched = True
                                break
                        if matched:
                            break
                    if matched:
                        break
                if matched:
                    n_dup += 1
        if n_check > 0 and (n_dup / n_check) >= 0.60:
            # Widen the existing parallel single-track corridor conceptually; twin-track defaults to 9.2 m below
            continue
        merged_w = max(rw.width_m, 9.2) if rw.railway_type in ("subway", "light_rail", "rail") else rw.width_m
        kept.append(ElevatedRailWay(pts_xz=rw.pts_xz, layer=rw.layer, width_m=merged_w, railway_type=rw.railway_type, is_bridge=rw.is_bridge))
        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            slen = math.hypot(dx, dz)
            if slen < 1e-4:
                continue
            tx, tz = dx / slen, dz / slen
            steps = max(1, int(math.ceil(slen / 0.10)))
            for k in range(steps + 1):
                t = k / steps
                px, pz = ax + dx * t, az + dz * t
                gx, gz = int(math.floor(px / cell)), int(math.floor(pz / cell))
                grid.setdefault((gx, gz), []).append((px, pz, tx, tz, rw.layer))
    return kept


def _choose_road_mat(rw: RoadWay) -> str:
    oneway = (rw.flags & 2) != 0
    if rw.hw_class <= 1:
        return "taipei_road_local"
    if rw.hw_class == 2:
        if oneway:
            return "taipei_road_oneway"
        return "taipei_road_local" if rw.width_m < 11.5 else "taipei_road_arterial_2way"
    if rw.hw_class >= 6:
        return "taipei_road_expressway"
    return "taipei_road_oneway" if oneway else "taipei_road_arterial_2way"


def _emit_pillar_line(
    lines: list[str],
    pts: list[tuple[float, float]],
    deck_offs: list[float],
    depth: float,
    s_cum: list[float],
    spacing: float,
    mesh_y,
    style: str,
    cap_w: float,
    mat_main: str,
    mat_trim: str,
    min_doff: float = 0.032,
    skip_river: bool = False,
    station_excl: list[tuple[float, float, float]] | None = None,
) -> int:
    count = 0
    next_p = spacing * 0.5
    for i in range(len(pts) - 1):
        s0, s1 = s_cum[i], s_cum[i + 1]
        if s1 <= s0 + 1e-5:
            continue
        ax, az = pts[i]
        bx, bz = pts[i + 1]
        dx, dz = bx - ax, bz - az
        slen = s1 - s0
        rx, rz = -dz / slen, dx / slen
        rot_y = math.degrees(math.atan2(-rz, rx))
        while next_p <= s1:
            t = (next_p - s0) / slen
            px = ax + dx * t
            pz = az + dz * t
            doff = deck_offs[i] + (deck_offs[i + 1] - deck_offs[i]) * t
            in_station = bool(station_excl) and any(math.hypot(px - sx, pz - sz) < sr for sx, sz, sr in station_excl)
            if doff >= min_doff and not in_station and (not skip_river or not _near_river(px, pz, pad=0.04)):
                gy = mesh_y(px, pz)
                y_top = gy + doff - depth
                h_pier = max(0.025, doff - depth + 0.025)
                lines.append(
                    f"pillar style {style} pos {px:.3f} {y_top:.4f} {pz:.3f} "
                    f"height {h_pier:.4f} cap_w {cap_w:.3f} rot {rot_y:.1f} "
                    f"mat {mat_main} mat_trim {mat_trim}"
                )
                count += 1
            next_p += spacing
    return count


def build_elevated_structures_scene(
    out_dir: pathlib.Path,
    roads: list[RoadWay],
    elevated_rails: list[ElevatedRailWay],
    skybridges: list[SkybridgeWay],
    floodwalls: list[FloodwallWay],
    aprons: list[IntersectionApron],
    mesh_y,
    profile: str,
    mrt_stations: list[TransitNode] | None = None,
    bus_island_zones: list[tuple[float, float]] | None = None,
    skybridge_docks: dict[tuple[int, int], object] | None = None,
    topo: RoadTopologyGraph | None = None,
    tunnel_plans: list | None = None,
) -> dict[str, int]:
    """Write `out_dir/elevated_structures.scene` referencing `taipei_city.mtl`."""
    lines: list[str] = [
        "# Taipei City procedural elevated structures & underground vehicular tunnels (src/io/proc_mesh.cpp)",
        "# Data: © OpenStreetMap contributors (ODbL v1.0)",
        "mtllib taipei_city.mtl",
        "",
    ]

    if topo is None:
        topo = RoadTopologyGraph(roads)
    lifted_ramp_ids = find_lifted_ramp_indices(topo)
    if tunnel_plans is None:
        tunnel_plans = extract_vehicular_tunnel_plans(topo, mesh_y)

    # Spatial index of tunnel portal/trough cutouts so raised medians & 3D sidewalks never block open portals
    cut_cell = 0.5
    cut_grid: dict[tuple[int, int], list[tuple[float, float, float]]] = {}
    for tp in tunnel_plans:
        for tc in tp.cutouts:
            r_c = math.hypot(tc.hl, tc.hw) + 0.035
            for gx in range(int(math.floor((tc.cx - r_c) / cut_cell)), int(math.floor((tc.cx + r_c) / cut_cell)) + 1):
                for gz in range(int(math.floor((tc.cz - r_c) / cut_cell)), int(math.floor((tc.cz + r_c) / cut_cell)) + 1):
                    cut_grid.setdefault((gx, gz), []).append((tc.cx, tc.cz, r_c))

    # Build arterial apron exclusion index for raised boulevard medians
    ap_cell = 0.5
    ap_grid: dict[tuple[int, int], list[IntersectionApron]] = {}
    for ap in aprons:
        gx, gz = int(math.floor(ap.cx / ap_cell)), int(math.floor(ap.cz / ap_cell))
        ap_grid.setdefault((gx, gz), []).append(ap)

    stats = {
        "expressway_sweeps": 0,
        "elevated_ramps": 0,
        "tunnel_tubes": 0,
        "underpass_troughs": 0,
        "terrain_cutouts": 0,
        "mrt_sweeps": 0,
        "mrt_stations": 0,
        "skybridge_sweeps": 0,
        "floodwall_sweeps": 0,
        "median_sweeps": 0,
        "sidewalk_sweeps": 0,
        "pillars": 0,
    }

    # 1. Elevated Expressways, Highway Bridges & Exact-Node-Solved *_link Ramps
    exp_pier_sp = 0.34 if profile == "full" else 0.48
    max_ramp_step = 0.22 if profile == "full" else 0.30
    elev_plans = solve_elevated_way_plans(topo, max_ramp_step=max_ramp_step)
    for ep in elev_plans:
        rw = ep.road
        w_m = max(6.0, rw.width_m)
        w = w_m / 100.0
        depth = 0.016
        mat_top = _choose_road_mat(rw)
        is_urban_exp = (not ep.is_ramp_connector) and rw.hw_class >= 5 and rw.width_m >= 9.0
        pier_style = "portal" if w_m >= 14.0 else "hammerhead"
        cap_w = min(w_m * 0.85, 22.0) / 100.0

        for pts, deck_offs in _split_around_bridges_with_offs(ep.pts_xz, ep.deck_offs, extra_pad=0.08):
            s_cum = _cum_len(pts)
            tot = s_cum[-1]
            if tot < 0.04:
                continue
            pts3 = [(pts[i][0], mesh_y(pts[i][0], pts[i][1]) + deck_offs[i], pts[i][1]) for i in range(len(pts))]
            mx, mz = pts[len(pts) // 2]
            avg_off = sum(deck_offs) / len(deck_offs)
            barrier_h = 0.022 if (is_urban_exp and avg_off >= 0.045 and not _near_river(mx, mz, pad=0.06)) else 0.0
            lines.append(
                f"sweep profile box_deck width {w:.3f} depth {depth:.3f} wall_h 0.010 barrier_h {barrier_h:.3f} uv_v 8.333 "
                f"mat_top {mat_top} mat_side taipei_bridge_deck mat_parapet taipei_curb "
                f"mat_glass taipei_sound_barrier mat_rail taipei_pole_metal pts {_fmt_pts(pts3)}"
            )
            stats["expressway_sweeps"] += 1
            if ep.is_ramp_connector:
                stats["elevated_ramps"] += 1
            stats["pillars"] += _emit_pillar_line(
                lines, pts, deck_offs, depth, s_cum, exp_pier_sp, mesh_y,
                pier_style, cap_w, "taipei_bridge_deck", "taipei_curb", min_doff=0.032, skip_river=False,
            )

    # 2. Elevated MRT & Rail Viaducts (dual-track concrete U-guideway + acoustic walls + steel rails + stations + piers)
    dedup_rails = _dedup_parallel_rail(elevated_rails)

    # Match OSM railway=station nodes against elevated rail viaducts to emit quantized station halls
    station_excl: list[tuple[float, float, float]] = []
    placed_station_pts: list[tuple[float, float]] = []
    _MRT_MAT_BY_COLOR = {
        "brown": "taipei_mrt_brown",
        "red": "taipei_mrt_red",
        "green": "taipei_mrt_green",
        "orange": "taipei_mrt_orange",
        "yellow": "taipei_mrt_yellow",
        "blue": "taipei_landmark_roof_blue",
    }
    if mrt_stations and dedup_rails:
        for st in mrt_stations:
            sx, sz = st.pos_xz
            lcol = getattr(st, "line_color", "")
            best_d = 0.95 if (st.is_elevated or lcol in ("brown", "yellow", "red")) else 0.42
            best_hit: tuple[float, float, float, float, float, int] | None = None
            for rw in dedup_rails:
                pts = rw.pts_xz
                for i in range(len(pts) - 1):
                    ax, az = pts[i]
                    bx, bz = pts[i + 1]
                    dx, dz = bx - ax, bz - az
                    l2 = dx * dx + dz * dz
                    if l2 < 1e-8:
                        continue
                    t = max(0.0, min(1.0, ((sx - ax) * dx + (sz - az) * dz) / l2))
                    qx, qz = ax + dx * t, az + dz * t
                    d = math.hypot(sx - qx, sz - qz)
                    if d < best_d:
                        best_d = d
                        slen = math.sqrt(l2)
                        best_hit = (qx, qz, dx / slen, dz / slen, rw.width_m, rw.layer)
            if best_hit is None:
                continue
            qx, qz, tx, tz, rw_w, layer = best_hit
            # Deduplicate multi-line interchange hubs (avoid double-stacking stations within 120 m)
            if any(math.hypot(qx - px, qz - pz) < 1.20 for px, pz in placed_station_pts):
                continue
            placed_station_pts.append((qx, qz))
            rot_y = math.degrees(math.atan2(tx, tz))
            deck_h = 0.105 if layer <= 1 else 0.160
            st_len = 0.74 if rw_w <= 9.6 else 0.96
            st_wid = 0.22
            mat_accent = _MRT_MAT_BY_COLOR.get(lcol, "taipei_landmark_roof_blue")
            gy = mesh_y(qx, qz)
            lines.append(
                f"station pos {qx:.3f} {gy:.4f} {qz:.3f} deck_h {deck_h:.3f} "
                f"length {st_len:.2f} width {st_wid:.2f} rot {rot_y:.1f} "
                f"mat_side taipei_bridge_deck mat_trim taipei_curb mat_glass taipei_glass_blue "
                f"mat_roof taipei_canopy_panel mat_rail taipei_pole_metal mat_accent {mat_accent}"
            )
            station_excl.append((qx, qz, st_len * 0.52))
            stats["mrt_stations"] += 1

    mrt_eps = 0.012 if profile == "full" else 0.020
    mrt_seg = 1.00 if profile == "full" else 1.40
    mrt_pier_sp = 0.30 if profile == "full" else 0.42
    chained_mrt = _chain_polylines(
        dedup_rails,
        key_fn=lambda rw: (rw.layer, round(rw.width_m), rw.railway_type),
        allow_reverse_fn=lambda _rw: True,
    )
    for rw, chain_pts in chained_mrt:
        raw_pts = _clean_polyline(_split_long_segs(_simplify_poly(chain_pts, mrt_eps), mrt_seg))
        if len(raw_pts) < 2:
            continue
        target_off = 0.105 if rw.layer <= 1 else 0.160
        w = max(0.052, rw.width_m / 100.0)
        depth = 0.018
        cap_w = max(0.045, w * 0.82)
        for pts in _split_around_bridges(raw_pts, extra_pad=0.04):
            s_cum = _cum_len(pts)
            if s_cum[-1] < 0.08:
                continue
            deck_offs = [target_off] * len(pts)
            pts3 = [(pts[i][0], mesh_y(pts[i][0], pts[i][1]) + target_off, pts[i][1]) for i in range(len(pts))]
            lines.append(
                f"sweep profile u_guideway width {w:.3f} depth {depth:.3f} wall_h 0.014 "
                f"mat_top taipei_roof_concrete mat_side taipei_bridge_deck mat_parapet taipei_curb "
                f"mat_rail taipei_pole_metal pts {_fmt_pts(pts3)}"
            )
            stats["mrt_sweeps"] += 1
            stats["pillars"] += _emit_pillar_line(
                lines, pts, deck_offs, depth, s_cum, mrt_pier_sp, mesh_y,
                "hammerhead", cap_w, "taipei_bridge_deck", "taipei_curb", min_doff=0.045, skip_river=False,
                station_excl=station_excl,
            )

    # 3. Pedestrian Overpasses & Covered Xinyi Skywalk Skybridges
    sky_eps = 0.08 if profile == "full" else 0.12
    sb_all_verts: list[tuple[int, float, float]] = []
    sb_emitted: list[tuple[int, list[tuple[float, float]], bool, int]] = []
    sb_docked_ends: set[tuple[int, int]] = set()
    stats["skybridges_docked"] = 0
    sb_id = 0
    for raw_idx, sb in enumerate(skybridges):
        raw_pts = _clean_polyline(_simplify_poly(sb.pts_xz, sky_eps))
        if len(raw_pts) < 2:
            continue
        orig_ep0 = sb.pts_xz[0]
        orig_ep1 = sb.pts_xz[-1]
        dk0 = skybridge_docks.get((raw_idx, 0)) if skybridge_docks else None
        dk1 = skybridge_docks.get((raw_idx, 1)) if skybridge_docks else None
        target_off = 0.054 if sb.layer <= 1 else 0.092
        w = max(0.038 if sb.covered else 0.028, sb.width_m / 100.0)
        depth = 0.006
        roof_h = 0.028 if sb.covered else 0.0
        pieces = _split_around_bridges(raw_pts, extra_pad=0.04)
        for p_idx, pts in enumerate(pieces):
            end0_docked = False
            end1_docked = False
            if dk0 is not None and p_idx == 0 and len(pts) >= 2:
                if math.hypot(pts[0][0] - orig_ep0[0], pts[0][1] - orig_ep0[1]) <= 0.08:
                    dx_d = math.hypot(pts[0][0] - dk0.dock_xz[0], pts[0][1] - dk0.dock_xz[1])
                    if dx_d > 0.005:
                        pts = [dk0.dock_xz] + list(pts)
                    else:
                        pts = [dk0.dock_xz] + list(pts[1:])
                    end0_docked = True
            if dk1 is not None and p_idx == len(pieces) - 1 and len(pts) >= 2:
                if math.hypot(pts[-1][0] - orig_ep1[0], pts[-1][1] - orig_ep1[1]) <= 0.08:
                    dx_d = math.hypot(pts[-1][0] - dk1.dock_xz[0], pts[-1][1] - dk1.dock_xz[1])
                    if dx_d > 0.005:
                        pts = list(pts) + [dk1.dock_xz]
                    else:
                        pts = list(pts[:-1]) + [dk1.dock_xz]
                    end1_docked = True
            s_cum = _cum_len(pts)
            tot = s_cum[-1]
            if tot < 0.08:
                continue
            # Keep ALL covered Xinyi skywalks; filter short open walkways
            if not sb.covered and tot < (0.22 if profile == "showcase" else 0.12):
                continue
            if end0_docked:
                stats["skybridges_docked"] += 1
            if end1_docked:
                stats["skybridges_docked"] += 1
            pts3 = [(pts[i][0], mesh_y(pts[i][0], pts[i][1]) + target_off, pts[i][1]) for i in range(len(pts))]
            lines.append(
                f"sweep profile skybridge width {w:.3f} depth {depth:.3f} wall_h 0.012 roof_h {roof_h:.3f} "
                f"mat_top taipei_sidewalk mat_side taipei_pole_metal mat_glass taipei_glass_blue "
                f"mat_roof taipei_canopy_panel mat_rail taipei_spire pts {_fmt_pts(pts3)}"
            )
            stats["skybridge_sweeps"] += 1
            if end0_docked:
                sb_docked_ends.add((sb_id, 0))
            if end1_docked:
                sb_docked_ends.add((sb_id, 1))
            for vx, vz in pts:
                sb_all_verts.append((sb_id, vx, vz))
            sb_emitted.append((sb_id, pts, sb.covered, sb.layer))
            sb_id += 1
            # End support columns (skip docked ends so columns never embed inside mall walls).
            deck_offs = [target_off] * len(pts)
            if tot >= 0.28:
                stats["pillars"] += _emit_pillar_line(
                    lines, pts, deck_offs, depth, s_cum, 0.22, mesh_y,
                    "column", w, "taipei_pole_metal", "taipei_curb", min_doff=0.025, skip_river=True,
                )
            else:
                for end_i, idx_e in ((0, 0), (1, len(pts) - 1)):
                    if (end_i == 0 and end0_docked) or (end_i == 1 and end1_docked):
                        continue
                    px, pz = pts[idx_e]
                    if _near_river(px, pz, pad=0.04):
                        continue
                    gy = mesh_y(px, pz)
                    y_top = gy + target_off - depth
                    h_p = max(0.025, target_off - depth + 0.015)
                    lines.append(
                        f"pillar style column pos {px:.3f} {y_top:.4f} {pz:.3f} "
                        f"height {h_p:.4f} cap_w {w:.3f} rot 0.0 mat taipei_pole_metal mat_trim taipei_curb"
                    )
                    stats["pillars"] += 1

    # Collect free terminal endpoints of layer==1 pedestrian skybridges for grounded stair towers
    sb_cell = 0.10
    sb_vgrid: dict[tuple[int, int], list[tuple[int, float, float]]] = {}
    for sid, vx, vz in sb_all_verts:
        sb_vgrid.setdefault((int(math.floor(vx / sb_cell)), int(math.floor(vz / sb_cell))), []).append((sid, vx, vz))
    skybridge_terminals: list[tuple[float, float, float, float, bool]] = []
    for sid, pts, covered, layer in sb_emitted:
        if layer > 1 or len(pts) < 2:
            continue
        for end_i, ((px, pz), (qx, qz)) in enumerate(((pts[0], pts[1]), (pts[-1], pts[-2]))):
            if (sid, end_i) in sb_docked_ends:
                continue
            if _near_river(px, pz, pad=0.05):
                continue
            gx, gz = int(math.floor(px / sb_cell)), int(math.floor(pz / sb_cell))
            connected = False
            for dz_i in (-1, 0, 1):
                for dx_i in (-1, 0, 1):
                    for osid, ovx, ovz in sb_vgrid.get((gx + dx_i, gz + dz_i), ()):
                        if osid != sid and math.hypot(px - ovx, pz - ovz) <= 0.07:
                            connected = True
                            break
                    if connected:
                        break
                if connected:
                    break
            if not connected:
                dx, dz = px - qx, pz - qz
                dl = math.hypot(dx, dz)
                if dl >= 1e-6:
                    skybridge_terminals.append((px, pz, dx / dl, dz / dl, covered))
    stats["skybridge_terminals"] = skybridge_terminals

    # 4. River Floodwalls & Levees (tapered concrete retaining walls)
    for fw in floodwalls:
        pts = _clean_polyline(_simplify_poly(fw.pts_xz, 0.08))
        if len(pts) < 2 or _cum_len(pts)[-1] < 0.15:
            continue
        wh = max(0.040, min(0.085, fw.height_m / 100.0))
        pts3 = [(x, mesh_y(x, z), z) for x, z in pts]
        lines.append(
            f"sweep profile wall width 0.024 top_width 0.010 depth 0.025 wall_h {wh:.3f} "
            f"mat_side taipei_bridge_deck mat_top taipei_curb pts {_fmt_pts(pts3)}"
        )
        stats["floodwall_sweeps"] += 1

    # 5. Raised Boulevard Medians on surface dual-carriageway arterials (outside upgraded intersections)
    bus_grid: dict[tuple[int, int], list[tuple[float, float]]] = {}
    if bus_island_zones:
        for bx_z, bz_z in bus_island_zones:
            key = (int(math.floor(bx_z / ap_cell)), int(math.floor(bz_z / ap_cell)))
            bus_grid.setdefault(key, []).append((bx_z, bz_z))
    med_eps = 0.015 if profile == "full" else 0.025
    med_seg = 0.70 if profile == "full" else 1.00
    for rw in roads:
        if rw.is_tunnel or rw.layer > 0 or (rw.flags & 1) != 0:
            continue
        if rw.hw_class not in (3, 4, 5) or (rw.flags & 4) == 0:
            continue
        raw_pts = _clean_polyline(_split_long_segs(_simplify_poly(rw.pts_xz, med_eps), med_seg))
        if len(raw_pts) < 2:
            continue
        cur: list[tuple[float, float]] = []
        chains: list[list[tuple[float, float]]] = []
        for i in range(len(raw_pts) - 1):
            ax, az = raw_pts[i]
            bx, bz = raw_pts[i + 1]
            mnx, mxx = min(ax, bx) - 0.35, max(ax, bx) + 0.35
            mnz, mxz = min(az, bz) - 0.35, max(az, bz) + 0.35
            circles: list[tuple[float, float, float]] = []
            seen_ap: set[int] = set()
            for gx in range(int(math.floor(mnx / ap_cell)), int(math.floor(mxx / ap_cell)) + 1):
                for gz in range(int(math.floor(mnz / ap_cell)), int(math.floor(mxz / ap_cell)) + 1):
                    for ap in ap_grid.get((gx, gz), ()):
                        aid = id(ap)
                        if aid in seen_ap:
                            continue
                        seen_ap.add(aid)
                        rc = ap.apron_r + 0.09
                        if ap.cx + rc >= mnx and ap.cx - rc <= mxx and ap.cz + rc >= mnz and ap.cz - rc <= mxz:
                            circles.append((ap.cx, ap.cz, rc))
            if bus_grid:
                seen_bus: set[tuple[float, float]] = set()
                for gx in range(int(math.floor(mnx / ap_cell)), int(math.floor(mxx / ap_cell)) + 1):
                    for gz in range(int(math.floor(mnz / ap_cell)), int(math.floor(mxz / ap_cell)) + 1):
                        for bpt in bus_grid.get((gx, gz), ()):
                            if bpt in seen_bus:
                                continue
                            seen_bus.add(bpt)
                            bx_z, bz_z = bpt
                            if mnx <= bx_z <= mxx and mnz <= bz_z <= mxz:
                                circles.append((bx_z, bz_z, 0.11))
            if cut_grid:
                for gx in range(int(math.floor(mnx / cut_cell)), int(math.floor(mxx / cut_cell)) + 1):
                    for gz in range(int(math.floor(mnz / cut_cell)), int(math.floor(mxz / cut_cell)) + 1):
                        for cx_c, cz_c, rc_c in cut_grid.get((gx, gz), ()):
                            if cx_c + rc_c >= mnx and cx_c - rc_c <= mxx and cz_c + rc_c >= mnz and cz_c - rc_c <= mxz:
                                circles.append((cx_c, cz_c, rc_c))
            for t0, t1 in _clip_segment_outside_circles(ax, az, bx, bz, circles):
                p0 = (ax + (bx - ax) * t0, az + (bz - az) * t0)
                p1 = (ax + (bx - ax) * t1, az + (bz - az) * t1)
                if math.hypot(p1[0] - p0[0], p1[1] - p0[1]) < 0.06:
                    continue
                if cur and math.hypot(p0[0] - cur[-1][0], p0[1] - cur[-1][1]) < 1e-3:
                    cur.append(p1)
                else:
                    if len(cur) >= 2:
                        chains.append(cur)
                    cur = [p0, p1]
        if len(cur) >= 2:
            chains.append(cur)
        for ch in chains:
            if _cum_len(ch)[-1] < 0.14:
                continue
            pts3 = [(x, mesh_y(x, z), z) for x, z in ch]
            lines.append(
                f"sweep profile wall width 0.016 top_width 0.013 depth 0.008 wall_h 0.0035 "
                f"mat_side taipei_curb mat_top taipei_park pts {_fmt_pts(pts3)}"
            )
            stats["median_sweeps"] += 1

    # 6. True 3D Raised 15 cm Sidewalks with granite curbs & barrier-free end ramps (major arterials)
    # Build spatial index of ALL crossing surface streets (hw_class >= 1) so curbs never block alleys/driveways.
    sw_cell = 0.40
    all_road_segs: dict[tuple[int, int], list[tuple[int, float, float, float, float, float]]] = {}
    par_grid: dict[tuple[int, int], list[tuple[int, float, float, float, float, float]]] = {}
    for rid, rw in enumerate(roads):
        if rw.is_tunnel or rw.layer > 0 or (rw.flags & 1) != 0 or rw.hw_class < 1:
            continue
        hw_r = max(0.032, (rw.width_m * 0.5) / 100.0)
        pts_r = rw.pts_xz
        for i in range(len(pts_r) - 1):
            ax, az = pts_r[i]
            bx, bz = pts_r[i + 1]
            dx, dz = bx - ax, bz - az
            slen = math.hypot(dx, dz)
            if slen < 1e-4:
                continue
            tx, tz = dx / slen, dz / slen
            mnx, mxx = min(ax, bx) - 0.10, max(ax, bx) + 0.10
            mnz, mxz = min(az, bz) - 0.10, max(az, bz) + 0.10
            for gx in range(int(math.floor(mnx / sw_cell)), int(math.floor(mxx / sw_cell)) + 1):
                for gz in range(int(math.floor(mnz / sw_cell)), int(math.floor(mxz / sw_cell)) + 1):
                    all_road_segs.setdefault((gx, gz), []).append((rid, ax, az, bx, bz, hw_r))
                    if rw.hw_class >= 3:
                        par_grid.setdefault((gx, gz), []).append((rid, 0.5 * (ax + bx), 0.5 * (az + bz), tx, tz, hw_r))

    def has_parallel_twin(rid: int, px: float, pz: float, nx: float, nz: float, hw_self: float) -> bool:
        lim = hw_self * 2.0 + 0.08
        gx, gz = int(math.floor(px / sw_cell)), int(math.floor(pz / sw_cell))
        for dx_i in (-1, 0, 1):
            for dz_i in (-1, 0, 1):
                for orid, ox, oz, otx, otz, _ in par_grid.get((gx + dx_i, gz + dz_i), ()):
                    if orid == rid:
                        continue
                    vx, vz = ox - px, oz - pz
                    dist = math.hypot(vx, vz)
                    if dist < 0.015 or dist > lim:
                        continue
                    # Twin carriageway sits on this side (dot with outward normal > 0.6) and runs parallel
                    if (vx * nx + vz * nz) / dist > 0.60 and abs(otx * (-nz) + otz * nx) > 0.85:
                        return True
        return False

    sw_eps = 0.015 if profile == "full" else 0.025
    for rid, rw in enumerate(roads):
        if rid in lifted_ramp_ids or not has_3d_sidewalk(rw) or len(rw.pts_xz) < 2:
            continue
        hw = max(0.055, (rw.width_m * 0.5) / 100.0)
        sw_w = 0.032 if rw.hw_class >= 4 else 0.026
        pts = _clean_polyline(_simplify_poly(rw.pts_xz, sw_eps))
        if len(pts) < 2:
            continue
        for side in (-1.0, 1.0):
            cur_sw: list[tuple[float, float]] = []
            chains_sw: list[list[tuple[float, float]]] = []
            for i in range(len(pts) - 1):
                ax, az = pts[i]
                bx, bz = pts[i + 1]
                dx, dz = bx - ax, bz - az
                slen = math.hypot(dx, dz)
                if slen < 0.04:
                    continue
                rx, rz = -dz / slen, dx / slen
                nx_s, nz_s = rx * side, rz * side
                mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
                if _near_river(mx, mz, pad=0.05) or has_parallel_twin(rid, mx, mz, nx_s, nz_s, hw):
                    if len(cur_sw) >= 2:
                        chains_sw.append(cur_sw)
                    cur_sw = []
                    continue

                # Offset centerline to sidewalk middle
                lat_off = hw + sw_w * 0.5 + 0.002
                sax, saz = ax + nx_s * lat_off, az + nz_s * lat_off
                sbx, sbz = bx + nx_s * lat_off, bz + nz_s * lat_off

                mnx, mxx = min(sax, sbx) - 0.25, max(sax, sbx) + 0.25
                mnz, mxz = min(saz, sbz) - 0.25, max(saz, sbz) + 0.25
                circles_sw: list[tuple[float, float, float]] = []
                seen_ap: set[int] = set()
                for gx in range(int(math.floor(mnx / ap_cell)), int(math.floor(mxx / ap_cell)) + 1):
                    for gz in range(int(math.floor(mnz / ap_cell)), int(math.floor(mxz / ap_cell)) + 1):
                        for ap in ap_grid.get((gx, gz), ()):
                            aid = id(ap)
                            if aid in seen_ap:
                                continue
                            seen_ap.add(aid)
                            rc = ap.apron_r + 0.055
                            if ap.cx + rc >= mnx and ap.cx - rc <= mxx and ap.cz + rc >= mnz and ap.cz - rc <= mxz:
                                circles_sw.append((ap.cx, ap.cz, rc))
                if cut_grid:
                    for gx in range(int(math.floor(mnx / cut_cell)), int(math.floor(mxx / cut_cell)) + 1):
                        for gz in range(int(math.floor(mnz / cut_cell)), int(math.floor(mxz / cut_cell)) + 1):
                            for cx_c, cz_c, rc_c in cut_grid.get((gx, gz), ()):
                                if cx_c + rc_c >= mnx and cx_c - rc_c <= mxx and cz_c + rc_c >= mnz and cz_c - rc_c <= mxz:
                                    circles_sw.append((cx_c, cz_c, rc_c))

                # Clip against any crossing surface street (hw_class >= 1) intersecting this sidewalk segment
                s_dx, s_dz = sbx - sax, sbz - saz
                s_l2 = s_dx * s_dx + s_dz * s_dz
                for gx in range(int(math.floor(min(sax, sbx) / sw_cell)), int(math.floor(max(sax, sbx) / sw_cell)) + 1):
                    for gz in range(int(math.floor(min(saz, sbz) / sw_cell)), int(math.floor(max(saz, sbz) / sw_cell)) + 1):
                        for orid, ox0, oz0, ox1, oz1, ohw in all_road_segs.get((gx, gz), ()):
                            if orid == rid:
                                continue
                            odx, odz = ox1 - ox0, oz1 - oz0
                            denom = s_dx * odz - s_dz * odx
                            if abs(denom) < 1e-8:
                                continue
                            # Require non-parallel crossing (>= ~20 deg)
                            ol = math.hypot(odx, odz)
                            if ol < 1e-4 or abs(denom) / (slen * ol) < 0.34:
                                continue
                            t = ((ox0 - sax) * odz - (oz0 - saz) * odx) / denom
                            u = ((ox0 - sax) * s_dz - (oz0 - saz) * s_dx) / denom
                            if -0.05 <= t <= 1.05 and -0.05 <= u <= 1.05:
                                ix_p = sax + s_dx * max(0.0, min(1.0, t))
                                iz_p = saz + s_dz * max(0.0, min(1.0, t))
                                circles_sw.append((ix_p, iz_p, ohw + 0.042))

                for t0, t1 in _clip_segment_outside_circles(sax, saz, sbx, sbz, circles_sw):
                    if s_l2 < 1e-8:
                        continue
                    p0 = (sax + s_dx * t0, saz + s_dz * t0)
                    p1 = (sax + s_dx * t1, saz + s_dz * t1)
                    if math.hypot(p1[0] - p0[0], p1[1] - p0[1]) < 0.04:
                        continue
                    if cur_sw and math.hypot(p0[0] - cur_sw[-1][0], p0[1] - cur_sw[-1][1]) < 1e-3:
                        cur_sw.append(p1)
                    else:
                        if len(cur_sw) >= 2:
                            chains_sw.append(cur_sw)
                        cur_sw = [p0, p1]
            if len(cur_sw) >= 2:
                chains_sw.append(cur_sw)

            for ch in chains_sw:
                if _cum_len(ch)[-1] < 0.08:
                    continue
                # Ensure local -hw (granite curb face) points toward the road centerline!
                # Going forward (+side=right) has -miter pointing LEFT (toward road);
                # going reversed (-side=left) has -miter pointing RIGHT (toward road).
                ordered = ch if side > 0.0 else list(reversed(ch))
                pts3 = [(x, mesh_y(x, z), z) for x, z in ordered]
                lines.append(
                    f"sweep profile sidewalk width {sw_w:.3f} depth 0.0025 wall_h 0.0015 "
                    f"mat_top taipei_sidewalk mat_parapet taipei_curb mat_side taipei_curb pts {_fmt_pts(pts3)}"
                )
                stats["sidewalk_sweeps"] += 1

    # 7. Underground Vehicular Tunnels & Descending Underpass Troughs (drivable via SceneCollider3D + DEM cutouts)
    for tp in tunnel_plans:
        w = tp.width_m * 0.01
        mat_top = "taipei_road_expressway" if tp.hw_class >= 6 else ("taipei_road_oneway" if tp.oneway else "taipei_road_arterial_2way")
        if len(tp.tube_pts3) >= 2:
            lines.append(
                f"sweep profile tunnel_tube width {w:.3f} roof_h {TUNNEL_CLEAR_H:.3f} uv_v 8.333 "
                f"mat_top {mat_top} mat_side taipei_canopy_panel mat_roof taipei_bridge_deck "
                f"mat_parapet taipei_curb mat_glass taipei_landmark_glow pts {_fmt_pts(tp.tube_pts3)}"
            )
            stats["tunnel_tubes"] += 1
        for trough3 in tp.troughs_pts3:
            if len(trough3) >= 2:
                lines.append(
                    f"sweep profile underpass_trough width {w:.3f} depth {TUNNEL_COVER_DEPTH:.3f} wall_h {TROUGH_WALL_H:.3f} uv_v 8.333 "
                    f"mat_top {mat_top} mat_side taipei_bridge_deck mat_parapet taipei_curb pts {_fmt_pts(trough3)}"
                )
                stats["underpass_troughs"] += 1
        for tc in tp.cutouts:
            lines.append(
                f"terrain_cutout {tc.cx:.4f} {tc.cz:.4f} {tc.ux:.5f} {tc.uz:.5f} "
                f"{tc.hl:.4f} {tc.hw:.4f} {tc.y_floor:.4f} {tc.flags}"
            )
            stats["terrain_cutouts"] += 1

    out_path = out_dir / "elevated_structures.scene"
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return stats
