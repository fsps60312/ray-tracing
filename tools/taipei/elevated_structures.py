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
from .loaders import MAJOR_RIVER_CHANNELS, ElevatedRailWay, FloodwallWay, RoadWay, SkybridgeWay
from .road_network import IntersectionApron, _clean_polyline, _clip_segment_outside_circles, _simplify_poly, _split_long_segs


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


def _layer_deck_height(layer: int) -> float:
    if layer <= 1:
        return 0.070
    if layer == 2:
        return 0.135
    return 0.195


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
            if doff >= min_doff and (not skip_river or not _near_river(px, pz, pad=0.04)):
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
) -> dict[str, int]:
    """Write `out_dir/elevated_structures.scene` referencing `taipei_city.mtl`."""
    lines: list[str] = [
        "# Taipei City procedural elevated structures (consumed on the fly by src/io/proc_mesh.cpp)",
        "# Data: © OpenStreetMap contributors (ODbL v1.0)",
        "mtllib taipei_city.mtl",
        "",
    ]

    # Spatial index of surface road endpoints for smooth expressway ramps (layer -> 0).
    surf_end_cells: set[tuple[int, int]] = set()
    end_cell = 0.12
    for rw in roads:
        if rw.is_tunnel or rw.hw_class > 6 or len(rw.pts_xz) < 2:
            continue
        if rw.layer > 0 or (rw.flags & 1) != 0:
            continue
        for ep in (rw.pts_xz[0], rw.pts_xz[-1]):
            surf_end_cells.add((int(math.floor(ep[0] / end_cell)), int(math.floor(ep[1] / end_cell))))

    def touches_surface(pt: tuple[float, float]) -> bool:
        gx, gz = int(math.floor(pt[0] / end_cell)), int(math.floor(pt[1] / end_cell))
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                if (gx + dx, gz + dz) in surf_end_cells:
                    return True
        return False

    # Build arterial apron exclusion index for raised boulevard medians
    ap_cell = 0.5
    ap_grid: dict[tuple[int, int], list[IntersectionApron]] = {}
    for ap in aprons:
        gx, gz = int(math.floor(ap.cx / ap_cell)), int(math.floor(ap.cz / ap_cell))
        ap_grid.setdefault((gx, gz), []).append(ap)

    stats = {
        "expressway_sweeps": 0,
        "mrt_sweeps": 0,
        "skybridge_sweeps": 0,
        "floodwall_sweeps": 0,
        "median_sweeps": 0,
        "pillars": 0,
    }

    # 1. Elevated Expressways & Highway Bridges (box_deck + acoustic sound barriers + variable-height piers)
    exp_eps = 0.18 if profile == "full" else 0.24
    exp_seg = 1.60 if profile == "full" else 2.20
    exp_pier_sp = 0.34 if profile == "full" else 0.48
    ramp_len = 0.35
    for rw in roads:
        if rw.is_tunnel or rw.hw_class > 6 or len(rw.pts_xz) < 2:
            continue
        if not (rw.layer > 0 or (rw.flags & 1) != 0):
            continue
        raw_pts = _clean_polyline(_split_long_segs(_simplify_poly(rw.pts_xz, exp_eps), exp_seg))
        if len(raw_pts) < 2:
            continue
        ramp_s = touches_surface(raw_pts[0])
        ramp_e = touches_surface(raw_pts[-1])
        target_off = _layer_deck_height(max(1, rw.layer))
        w_m = max(6.0, rw.width_m)
        w = w_m / 100.0
        depth = 0.016
        mat_top = _choose_road_mat(rw)
        is_urban_exp = rw.hw_class >= 5 and rw.width_m >= 9.0
        pier_style = "portal" if w_m >= 14.0 else "hammerhead"
        cap_w = min(w_m * 0.85, 22.0) / 100.0

        for pts in _split_around_bridges(raw_pts, extra_pad=0.08):
            s_cum = _cum_len(pts)
            tot = s_cum[-1]
            if tot < 0.06:
                continue
            deck_offs: list[float] = []
            for s in s_cum:
                f = 1.0
                if ramp_s and s < ramp_len:
                    t = s / ramp_len
                    f = min(f, t * t * (3.0 - 2.0 * t))
                if ramp_e and (tot - s) < ramp_len:
                    t = (tot - s) / ramp_len
                    f = min(f, t * t * (3.0 - 2.0 * t))
                deck_offs.append(0.002 + (target_off - 0.002) * f)
            pts3 = [(pts[i][0], mesh_y(pts[i][0], pts[i][1]) + deck_offs[i], pts[i][1]) for i in range(len(pts))]
            mx, mz = pts[len(pts) // 2]
            barrier_h = 0.022 if (is_urban_exp and not _near_river(mx, mz, pad=0.06)) else 0.0
            lines.append(
                f"sweep profile box_deck width {w:.3f} depth {depth:.3f} wall_h 0.010 barrier_h {barrier_h:.3f} uv_v 8.333 "
                f"mat_top {mat_top} mat_side taipei_bridge_deck mat_parapet taipei_curb "
                f"mat_glass taipei_modern_white mat_rail taipei_pole_metal pts {_fmt_pts(pts3)}"
            )
            stats["expressway_sweeps"] += 1
            stats["pillars"] += _emit_pillar_line(
                lines, pts, deck_offs, depth, s_cum, exp_pier_sp, mesh_y,
                pier_style, cap_w, "taipei_bridge_deck", "taipei_curb", min_doff=0.032, skip_river=False,
            )

    # 2. Elevated MRT & Rail Viaducts (dual-track concrete U-guideway + acoustic walls + steel rails + piers)
    dedup_rails = _dedup_parallel_rail(elevated_rails)
    mrt_eps = 0.13 if profile == "full" else 0.18
    mrt_seg = 1.30 if profile == "full" else 1.80
    mrt_pier_sp = 0.30 if profile == "full" else 0.42
    for rw in dedup_rails:
        raw_pts = _clean_polyline(_split_long_segs(_simplify_poly(rw.pts_xz, mrt_eps), mrt_seg))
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
            )

    # 3. Pedestrian Overpasses & Covered Xinyi Skywalk Skybridges
    sky_eps = 0.08 if profile == "full" else 0.12
    for sb in skybridges:
        raw_pts = _clean_polyline(_simplify_poly(sb.pts_xz, sky_eps))
        if len(raw_pts) < 2:
            continue
        target_off = 0.054 if sb.layer <= 1 else 0.092
        w = max(0.038 if sb.covered else 0.028, sb.width_m / 100.0)
        depth = 0.006
        roof_h = 0.028 if sb.covered else 0.0
        for pts in _split_around_bridges(raw_pts, extra_pad=0.04):
            s_cum = _cum_len(pts)
            tot = s_cum[-1]
            if tot < 0.08:
                continue
            # Keep ALL covered Xinyi skywalks; filter short open walkways
            if not sb.covered and tot < (0.22 if profile == "showcase" else 0.12):
                continue
            pts3 = [(pts[i][0], mesh_y(pts[i][0], pts[i][1]) + target_off, pts[i][1]) for i in range(len(pts))]
            lines.append(
                f"sweep profile skybridge width {w:.3f} depth {depth:.3f} wall_h 0.012 roof_h {roof_h:.3f} "
                f"mat_top taipei_sidewalk mat_side taipei_pole_metal mat_glass taipei_glass_blue "
                f"mat_roof taipei_modern_white mat_rail taipei_spire pts {_fmt_pts(pts3)}"
            )
            stats["skybridge_sweeps"] += 1
            # End support columns (and mid-span piers every ~22 m on long spans only)
            deck_offs = [target_off] * len(pts)
            if tot >= 0.28:
                stats["pillars"] += _emit_pillar_line(
                    lines, pts, deck_offs, depth, s_cum, 0.22, mesh_y,
                    "column", w, "taipei_pole_metal", "taipei_curb", min_doff=0.025, skip_river=True,
                )
            else:
                for idx_e in (0, len(pts) - 1):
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
    med_eps = 0.08 if profile == "full" else 0.12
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

    out_path = out_dir / "elevated_structures.scene"
    out_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return stats
