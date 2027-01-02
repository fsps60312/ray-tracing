#!/usr/bin/env python3
"""Build modular 3D Taipei City (.obj/.mtl/.png/.scene) from open data.

Reads:
  - data/taipei/osm/*.json        (OpenStreetMap ODbL v1.0, © OpenStreetMap contributors)
  - data/taipei/gov/*.geojson     (optional Taipei City / data.gov.tw OGDL v1.0)
  - data/taipei/dtm/*.{grd,xyz}   (optional MOI/NLSC 20m DTM OGDL v1.0)
  - data/taipei/dem/*.png         (Mapzen Terrarium 30m SRTM/USGS PNG tiles)

Usage:
  python3 tools/taipei/build_city.py --profile showcase --out-dir assets/taipei --scene-out assets/scenes/taipei_city.scene
  python3 tools/taipei/build_city.py --profile full --out-dir build/taipei --scene-out build/taipei/taipei_city.scene
"""

from __future__ import annotations

import argparse
from concurrent.futures import ProcessPoolExecutor, as_completed
import dataclasses
import json
import math
import os
import pathlib
import sys
import time

_ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.taipei.bridges import build_bridges_obj, is_excluded_by_bridge
from tools.taipei.cache import load_or_build_cache
from tools.taipei.concave_planes import (
    BuildingConcavePlan,
    ConcaveRecessSpec,
    ConcaveVoidSpec,
    DockKey,
    SkybridgeDock,
    building_dock_key,
    canonicalize_building_poly_xz,
    compute_city_concave_map,
    match_building_passages,
    match_skybridge_docks,
)
from tools.taipei.coords import meters_to_world, wgs84_to_world_xz
from tools.taipei.districts import DISTRICTS, DistrictInfo
from tools.taipei.elevated_structures import build_elevated_structures_scene
from tools.taipei.geometry import ObjBuilder, signed_area_2d
from tools.taipei.ground_map import write_rtg_ground_map
from tools.taipei.landmarks import build_landmarks_obj, is_excluded_by_landmark
from tools.taipei.loaders import (
    MAJOR_RIVER_CHANNELS,
    BuildingFootprint,
    TerrainSampler,
    export_dem_grid,
    load_detailed_osm_roads,
    load_geojson_buildings,
    load_osm_building_passages,
    load_osm_buildings,
    load_osm_civic_places,
    load_osm_cycleways,
    load_osm_elevated_rail,
    load_osm_floodwalls,
    load_osm_polygons,
    load_osm_skybridges,
    load_osm_transit,
    load_osm_underpasses,
)
from tools.taipei.brands import BrandPOI, load_osm_brands
from tools.taipei.building_overlap import resolve_building_overlaps
from tools.taipei.materials import generate_taipei_materials
from tools.taipei.prop_library import generate_prop_library
from tools.taipei.road_network import build_city_arterial_roads_obj, build_road_graph
from tools.taipei.road_topology import TUNNEL_CLEAR_H, RoadTopologyGraph, extract_vehicular_tunnel_plans
from tools.taipei.street_detail import _make_terrain_mesh_sampler, _point_in_poly_2d, build_street_detail_obj

OSM_DIR = _ROOT / "data" / "taipei" / "osm"
GOV_DIR = _ROOT / "data" / "taipei" / "gov"
DTM_DIR = _ROOT / "data" / "taipei" / "dtm"
DEM_DIR = _ROOT / "data" / "taipei" / "dem"

# Taipei City world bounds (1 unit = 100 m; Taipei Main Station = (0, 0))
TERRAIN_X0, TERRAIN_X1 = -72.0, 152.0
TERRAIN_Z0, TERRAIN_Z1 = -182.0, 102.0


def _pick_roof_mat(b: BuildingFootprint) -> str:
    if b.civic_role == "church" and b.roof_shape != "flat":
        return "taipei_station_roof"
    if (
        b.kind == "tower"
        or b.height_m >= 32.0
        or b.civic_role in ("church", "parking", "hospital", "school", "police", "fire_station", "post_library")
        or b.osm_building_tag in ("industrial", "warehouse")
    ):
        return "taipei_roof_concrete"
    h_idx = abs(int(round(b.center_xz[0] * 53.0 + b.center_xz[1] * 29.0)))
    # ~35% of low/mid-rise Taipei residential & mixed rooftops have iconic waterproof green paint
    if (h_idx % 20) < 7:
        return "taipei_roof_green"
    return "taipei_roof_concrete"


def _pick_facade_mat(b: BuildingFootprint) -> str:
    h_idx = abs(int(round(b.center_xz[0] * 37.0 + b.center_xz[1] * 91.0)))
    if b.civic_role == "church" and b.height_m <= 26.0:
        return ("taipei_residential_warm", "taipei_residential_cream", "taipei_modern_white")[h_idx % 3]
    if b.civic_role == "parking":
        return ("taipei_modern_white", "taipei_residential_slate")[h_idx % 2]
    if b.civic_role in ("hospital", "school", "police", "fire_station", "post_library") and b.kind != "tower":
        return ("taipei_modern_white", "taipei_commercial", "taipei_residential_cream")[h_idx % 3]
    if b.kind == "tower":
        return ("taipei_glass_blue", "taipei_glass_bronze", "taipei_modern_white")[h_idx % 3]
    if b.kind == "commercial":
        return ("taipei_commercial", "taipei_modern_white", "taipei_glass_bronze")[h_idx % 3]
    return ("taipei_residential_cream", "taipei_residential_warm", "taipei_residential_slate")[h_idx % 3]


def _build_terrain(out_dir: pathlib.Path, terrain: TerrainSampler, nx: int, nz: int) -> int:
    ob = ObjBuilder("taipei_city.mtl")
    dx = (TERRAIN_X1 - TERRAIN_X0) / nx
    dz = (TERRAIN_Z1 - TERRAIN_Z0) / nz
    heights = [[terrain.sample_y(TERRAIN_X0 + ix * dx, TERRAIN_Z0 + iz * dz) for ix in range(nx + 1)] for iz in range(nz + 1)]

    for iz in range(nz):
        z0 = TERRAIN_Z0 + iz * dz
        z1 = z0 + dz
        fz0 = iz / nz
        fz1 = (iz + 1) / nz
        # Clamp inside [0.001, 0.999] so fract() never wraps; v=1 maps to top/north of PNG
        v0 = 0.999 - 0.998 * fz0
        v1 = 0.999 - 0.998 * fz1
        for ix in range(nx):
            x0 = TERRAIN_X0 + ix * dx
            x1 = x0 + dx
            u0 = 0.001 + 0.998 * (ix / nx)
            u1 = 0.001 + 0.998 * ((ix + 1) / nx)
            ob.add_quad(
                "taipei_ground",
                (x0, heights[iz + 1][ix], z1),
                (x1, heights[iz + 1][ix + 1], z1),
                (x1, heights[iz][ix + 1], z0),
                (x0, heights[iz][ix], z0),
                (u0, v1),
                (u1, v1),
                (u1, v0),
                (u0, v0),
            )
    return ob.write(out_dir / "terrain.obj", f"Taipei Basin & mountain terrain ({terrain.mode})")


def _wave_normal(x: float, z: float) -> tuple[float, float, float]:
    w1 = math.cos(x * 42.0 + z * 28.0) * 0.024
    w2 = math.cos(x * 19.0 - z * 53.0) * 0.018
    w3 = math.sin(x * 91.0 + z * 77.0) * 0.012
    nx = w1 + w2 + w3
    nz = w1 * 0.8 - w2 * 1.1 + w3 * 0.6
    nl = math.sqrt(nx * nx + 1.0 + nz * nz)
    return (nx / nl, 1.0 / nl, nz / nl)


def _add_wave_tri(
    ob: ObjBuilder,
    mat: str,
    p0: tuple[float, float, float],
    p1: tuple[float, float, float],
    p2: tuple[float, float, float],
    uv0: tuple[float, float],
    uv1: tuple[float, float],
    uv2: tuple[float, float],
) -> None:
    vi0 = ob._add_vert(*p0)
    vi1 = ob._add_vert(*p1)
    vi2 = ob._add_vert(*p2)
    ti0 = ob._add_uv(*uv0)
    ti1 = ob._add_uv(*uv1)
    ti2 = ob._add_uv(*uv2)
    ni0 = ob._add_norm(*_wave_normal(p0[0], p0[2]))
    ni1 = ob._add_norm(*_wave_normal(p1[0], p1[2]))
    ni2 = ob._add_norm(*_wave_normal(p2[0], p2[2]))
    ob.faces.append((mat, [(vi0, ti0, ni0), (vi1, ti1, ni1), (vi2, ti2, ni2)]))


def _build_ribbon_river(ob: ObjBuilder, pts_xz: list[tuple[float, float]], half_w: float, terrain: TerrainSampler, profile: str) -> int:
    tris = 0
    fine_step = 0.24 if profile == "showcase" else 0.14
    coarse_step = 1.20 if profile == "showcase" else 0.70
    for i in range(len(pts_xz) - 1):
        ax, az = pts_xz[i]
        bx, bz = pts_xz[i + 1]
        ex, ez = bx - ax, bz - az
        elen = math.hypot(ex, ez)
        if elen < 1e-4:
            continue
        nx_v, nz_v = -ez / elen * half_w, ex / elen * half_w
        # Fine smooth-normal wave grid along Keelung River Dazhi Bridge view (generic .obj vn!)
        mid_x, mid_z = 0.5 * (ax + bx), 0.5 * (az + bz)
        fine = (20.0 <= mid_x <= 39.0 and -37.0 <= mid_z <= -24.0)
        step = fine_step if fine else coarse_step
        n_len = max(2, int(math.ceil(elen / step)))
        n_wid = max(2, int(math.ceil((half_w * 2.0) / step)))
        for il in range(n_len):
            t0 = il / n_len
            t1 = (il + 1) / n_len
            for iw in range(n_wid):
                s0 = -1.0 + 2.0 * (iw / n_wid)
                s1 = -1.0 + 2.0 * ((iw + 1) / n_wid)
                x00 = ax + ex * t0 + nx_v * s0
                z00 = az + ez * t0 + nz_v * s0
                x10 = ax + ex * t0 + nx_v * s1
                z10 = az + ez * t0 + nz_v * s1
                x11 = ax + ex * t1 + nx_v * s1
                z11 = az + ez * t1 + nz_v * s1
                x01 = ax + ex * t1 + nx_v * s0
                z01 = az + ez * t1 + nz_v * s0
                p0 = (x00, min(terrain.sample_y(x00, z00), 0.14) + 0.046, z00)
                p1 = (x10, min(terrain.sample_y(x10, z10), 0.14) + 0.046, z10)
                p2 = (x11, min(terrain.sample_y(x11, z11), 0.14) + 0.046, z11)
                p3 = (x01, min(terrain.sample_y(x01, z01), 0.14) + 0.046, z01)
                u0, u1 = (s0 + 1.0) * 0.5, (s1 + 1.0) * 0.5
                v0, v1 = t0 * elen * 0.1, t1 * elen * 0.1
                _add_wave_tri(ob, "taipei_river", p0, p1, p2, (u0, v0), (u1, v0), (u1, v1))
                _add_wave_tri(ob, "taipei_river", p0, p2, p3, (u0, v0), (u1, v1), (u0, v1))
                tris += 2
    return tris


def _point_in_water_poly(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    inside = False
    n = len(poly)
    j = n - 1
    for i in range(n):
        xi, zi = poly[i]
        xj, zj = poly[j]
        if ((zi > pz) != (zj > pz)) and (px < (xj - xi) * (pz - zi) / ((zj - zi) if abs(zj - zi) > 1e-12 else 1e-12) + xi):
            inside = not inside
        j = i
    return inside


def _build_rivers(out_dir: pathlib.Path, terrain: TerrainSampler, mesh_y, profile: str) -> int:
    ob = ObjBuilder("taipei_city.mtl")
    count = 0
    kept: list[tuple[float, list[tuple[float, float]]]] = []
    water_path = OSM_DIR / "taipei_water.json"
    if water_path.exists():
        polys = load_osm_polygons(water_path, lambda t: t.get("natural") == "water" or t.get("water") == "river" or t.get("waterway") == "riverbank")
        min_area = 0.25 if profile == "showcase" else 0.02
        for p in polys:
            area = abs(signed_area_2d(p))
            if area >= min_area:
                kept.append((area, p))
        kept.sort(key=lambda t: t[0], reverse=True)
        limit = 120 if profile == "showcase" else len(kept)
        for area, p in kept[:limit]:
            ys_edge = sorted(mesh_y(x, z) for x, z in p)
            min_y = ys_edge[0]
            med_y = ys_edge[len(ys_edge) // 2]
            p70_y = ys_edge[min(len(ys_edge) - 1, int(len(ys_edge) * 0.70))]
            # Case A: low-basin tidal rivers (Tamsui, Keelung, Xindian)
            if area >= 2.0 and med_y <= 0.125:
                count += ob.add_flat_polygon(p, lambda x, z: min(mesh_y(x, z), 0.12), "taipei_river", y_offset=0.008, uv_scale=0.06)
                continue
            # Case B: inland lakes & park ponds — conform smoothly to terrain with flush offset & low 60 cm curb collar
            max_cap = med_y + 0.012
            surf_off = 0.0045 if area >= 2.0 else 0.0022
            def _y_water(x: float, z: float, mc: float = max_cap, so: float = surf_off) -> float:
                return min(mesh_y(x, z), mc) + so
            count += ob.add_flat_polygon(p, _y_water, "taipei_river", y_offset=0.0, uv_scale=0.06)
            if profile != "showcase" or area >= 0.5:
                ccw_pos = signed_area_2d(p) > 0.0
                n = len(p)
                for i in range(n):
                    ax, az = p[i]
                    bx, bz = p[(i + 1) % n]
                    elen = math.hypot(bx - ax, bz - az)
                    if elen < 1e-4:
                        continue
                    ya = _y_water(ax, az)
                    yb = _y_water(bx, bz)
                    ya_top, ya_bot = ya + 0.0002, ya - 0.0065
                    yb_top, yb_bot = yb + 0.0002, yb - 0.0065
                    if ccw_pos:
                        ob.add_quad("taipei_curb", (ax, ya_bot, az), (bx, yb_bot, bz), (bx, yb_top, bz), (ax, ya_top, az),
                                    uv0=(0.0, 0.0), uv1=(elen * 4.0, 0.0), uv2=(elen * 4.0, 1.0), uv3=(0.0, 1.0))
                    else:
                        ob.add_quad("taipei_curb", (bx, yb_bot, bz), (ax, ya_bot, az), (ax, ya_top, az), (bx, yb_top, bz),
                                    uv0=(0.0, 0.0), uv1=(elen * 4.0, 0.0), uv2=(elen * 4.0, 1.0), uv3=(0.0, 1.0))
                    count += 2

    # Fallback ribbon only when real OSM river multipolygons are absent (never overlap Keelung/Tamsui/Xindian polygons!)
    if len(kept) < 10:
        for pts, hw in MAJOR_RIVER_CHANNELS:
            count += _build_ribbon_river(ob, pts, hw * 0.72, terrain, profile)
    return ob.write(out_dir / "rivers.obj", "Taipei rivers (Tamsui, Keelung, Xindian) — © OpenStreetMap contributors")


def _select_showcase_buildings(blds: list[BuildingFootprint], cap: int) -> list[BuildingFootprint]:
    """Select tallest & most spatially representative buildings across the district."""
    if len(blds) <= cap:
        return blds
    blds_sorted = sorted(blds, key=lambda b: b.height_m, reverse=True)
    chosen: list[BuildingFootprint] = []
    seen_cells: dict[tuple[int, int], int] = {}
    used_ids: set[int] = set()

    # Pass 1: top skyline towers
    top_n = max(24, cap // 4)
    for b in blds_sorted:
        if len(chosen) >= top_n:
            break
        cell = (int(math.floor(b.center_xz[0] / 2.2)), int(math.floor(b.center_xz[1] / 2.2)))
        if seen_cells.get(cell, 0) < 3:
            chosen.append(b)
            used_ids.add(id(b))
            seen_cells[cell] = seen_cells.get(cell, 0) + 1

    # Pass 2: even spatial urban fabric across all neighborhoods
    for b in blds_sorted:
        if len(chosen) >= cap:
            break
        if id(b) in used_ids:
            continue
        cell = (int(math.floor(b.center_xz[0] / 2.8)), int(math.floor(b.center_xz[1] / 2.8)))
        if seen_cells.get(cell, 0) < 4:
            chosen.append(b)
            used_ids.add(id(b))
            seen_cells[cell] = seen_cells.get(cell, 0) + 1

    for b in blds_sorted:
        if len(chosen) >= cap:
            break
        if id(b) not in used_ids:
            chosen.append(b)
            used_ids.add(id(b))
    return chosen


def _point_near_river(x: float, z: float, pad: float = 0.55) -> bool:
    for pts, hw in MAJOR_RIVER_CHANNELS:
        lim = hw + pad
        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            ex, ez = bx - ax, bz - az
            l2 = ex * ex + ez * ez
            if l2 < 1e-8:
                continue
            t = max(0.0, min(1.0, ((x - ax) * ex + (z - az) * ez) / l2))
            if math.hypot(x - (ax + t * ex), z - (az + t * ez)) < lim:
                return True
    return False


_INFILL_CELL = 0.12  # 12 m spatial exclusion grid for upgraded intersections & surface roads
_RAIL_CORRIDOR_CELL = 2.0  # 200 m spatial grid for elevated MRT right-of-way exclusion
_INFILL_BLOCKED_CELLS: set[tuple[int, int]] = set()
_RAIL_CORRIDOR_GRID: dict[tuple[int, int], list[tuple[float, float, float, float, float]]] = {}
_SHARED_TERRAIN: TerrainSampler | None = None
_SHARED_CAL_PRIORS: dict | None = None
_SHARED_PARK_BBOX_POLYS: list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]] | None = None
_SHARED_WATER_BBOX_POLYS: list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]] | None = None
_SHARED_CONCAVE_BY_KEY: dict[DockKey, BuildingConcavePlan] | None = None
_SHARED_CONCAVE_BY_OID: dict[int, BuildingConcavePlan] | None = None
_SHARED_DISTRICT_RAW_BLDS: dict[str, list[BuildingFootprint]] | None = None
_TUNNEL_CLEAR_CELL = 0.60
_SHARED_TUNNEL_CLEAR_GRID: dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]] | None = None


def _build_tunnel_clear_grid(tunnel_plans: list) -> dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]]:
    """Spatial grid of underground tunnel ceiling heights so building -16 m basement skirts never block tunnels."""
    grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]] = {}
    c = _TUNNEL_CLEAR_CELL
    for tp in tunnel_plans:
        hw_pad = (tp.width_m * 0.5) * 0.01 + 0.025
        pts3 = tp.tube_pts3
        for i in range(len(pts3) - 1):
            ax, ay, az = pts3[i]
            bx, by, bz = pts3[i + 1]
            y_ceil = max(ay, by) + TUNNEL_CLEAR_H + 0.008
            ent = (ax, az, bx, bz, hw_pad, y_ceil)
            for gz in range(int(math.floor((min(az, bz) - hw_pad) / c)), int(math.floor((max(az, bz) + hw_pad) / c)) + 1):
                for gx in range(int(math.floor((min(ax, bx) - hw_pad) / c)), int(math.floor((max(ax, bx) + hw_pad) / c)) + 1):
                    grid.setdefault((gx, gz), []).append(ent)
    return grid


def _tunnel_ceiling_under_building(
    pts_xz: list[tuple[float, float]],
    center_xz: tuple[float, float],
    grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]] | None,
) -> float | None:
    if not grid:
        return None
    c = _TUNNEL_CLEAR_CELL
    xs = [p[0] for p in pts_xz]
    zs = [p[1] for p in pts_xz]
    probes = [center_xz, *pts_xz]
    max_ceil: float | None = None
    seen: set[int] = set()
    for gz in range(int(math.floor(min(zs) / c)), int(math.floor(max(zs) / c)) + 1):
        for gx in range(int(math.floor(min(xs) / c)), int(math.floor(max(xs) / c)) + 1):
            for ent in grid.get((gx, gz), ()):
                eid = id(ent)
                if eid in seen:
                    continue
                seen.add(eid)
                ax, az, bx, bz, hw_pad, y_ceil = ent
                lim2 = hw_pad * hw_pad
                for px, pz in probes:
                    if _pt_seg_dist2_2d(px, pz, ax, az, bx, bz) <= lim2:
                        if max_ceil is None or y_ceil > max_ceil:
                            max_ceil = y_ceil
                        break
    return max_ceil

_MAJOR_COMMERCIAL_CATS = frozenset({"bank", "supermarket", "retail_3c", "fastfood", "drugstore"})
_INSTITUTIONAL_ROLES = frozenset({"hospital", "school", "police", "fire_station", "post_library"})


def calibrate_buildings(blds: list[BuildingFootprint], priors: dict | None) -> dict[str, int]:
    """Calibrate missing/low OSM building heights, model types, roofs & civic roles from official doorplates + OSM POIs."""
    stats = {
        "heights_calibrated": 0,
        "heights_boosted": 0,
        "to_commercial": 0,
        "to_tower": 0,
        "to_residential": 0,
        "churches": 0,
        "parkings": 0,
    }
    if not priors or not blds:
        return stats

    cell = float(priors["cell"])
    inv_c = 1.0 / cell
    door_grid = priors["door_grid"]
    brand_grid = priors["brand_grid"]
    civic_grid = priors["civic_grid"]

    for b in blds:
        poly = b.poly_xz
        n = len(poly)
        if n < 3:
            continue
        x0 = z0 = float("inf")
        x1 = z1 = float("-inf")
        for px, pz in poly:
            if px < x0: x0 = px
            if px > x1: x1 = px
            if pz < z0: z0 = pz
            if pz > z1: z1 = pz
        area_m2 = abs(signed_area_2d(poly)) * 10000.0
        pad = 0.06
        gx0 = int(math.floor((x0 - pad) * inv_c))
        gx1 = int(math.floor((x1 + pad) * inv_c))
        gz0 = int(math.floor((z0 - pad) * inv_c))
        gz1 = int(math.floor((z1 + pad) * inv_c))

        # 1. Doorplate match (strict PIP first; tight 3.5 m fallback capped at <= 12F on >= 30 m^2 buildings)
        max_floor = 0
        door_rows = 0
        has_basement = False
        pip_hits = 0
        if door_grid:
            for gz in range(gz0, gz1 + 1):
                for gx in range(gx0, gx1 + 1):
                    for wx, wz, fl, rcnt, hb in door_grid.get((gx, gz), ()):
                        if x0 <= wx <= x1 and z0 <= wz <= z1 and _point_in_poly_2d(wx, wz, poly):
                            pip_hits += 1
                            if fl > max_floor:
                                max_floor = fl
                            door_rows += rcnt
                            if hb:
                                has_basement = True
            if pip_hits == 0 and area_m2 >= 30.0:
                best_d2 = 0.035 * 0.035
                best_rec: tuple[int, int, bool] | None = None
                for gz in range(gz0, gz1 + 1):
                    for gx in range(gx0, gx1 + 1):
                        for wx, wz, fl, rcnt, hb in door_grid.get((gx, gz), ()):
                            if fl > 12:
                                continue
                            if wx < x0 - 0.035 or wx > x1 + 0.035 or wz < z0 - 0.035 or wz > z1 + 0.035:
                                continue
                            for i in range(n):
                                ax, az = poly[i]
                                bx, bz = poly[(i + 1) % n]
                                d2 = _pt_seg_dist2_2d(wx, wz, ax, az, bx, bz)
                                if d2 < best_d2:
                                    best_d2 = d2
                                    best_rec = (fl, rcnt, hb)
                if best_rec is not None:
                    max_floor, door_rows, has_basement = best_rec

        if area_m2 < 60.0:
            max_floor = min(max_floor, 5)
        elif area_m2 < 120.0:
            max_floor = min(max_floor, 14)

        # 2. Brand match (interior PIP or within 5 m of edge)
        brand_cats: set[str] = set()
        if brand_grid:
            b_lim2 = 0.05 * 0.05
            for gz in range(gz0, gz1 + 1):
                for gx in range(gx0, gx1 + 1):
                    for wx, wz, cat in brand_grid.get((gx, gz), ()):
                        if wx < x0 - 0.05 or wx > x1 + 0.05 or wz < z0 - 0.05 or wz > z1 + 0.05:
                            continue
                        if x0 <= wx <= x1 and z0 <= wz <= z1 and _point_in_poly_2d(wx, wz, poly):
                            brand_cats.add(cat)
                            continue
                        for i in range(n):
                            ax, az = poly[i]
                            bx, bz = poly[(i + 1) % n]
                            if _pt_seg_dist2_2d(wx, wz, ax, az, bx, bz) <= b_lim2:
                                brand_cats.add(cat)
                                break

        # 3. Civic place match (church or multi-storey parking)
        civic_match = ""
        if civic_grid:
            c_lim2 = 0.06 * 0.06
            for gz in range(gz0, gz1 + 1):
                for gx in range(gx0, gx1 + 1):
                    for wx, wz, role in civic_grid.get((gx, gz), ()):
                        if wx < x0 - 0.06 or wx > x1 + 0.06 or wz < z0 - 0.06 or wz > z1 + 0.06:
                            continue
                        if x0 <= wx <= x1 and z0 <= wz <= z1 and _point_in_poly_2d(wx, wz, poly):
                            civic_match = role
                            break
                        if area_m2 >= 60.0 and not b.civic_role:
                            for i in range(n):
                                ax, az = poly[i]
                                bx, bz = poly[(i + 1) % n]
                                if _pt_seg_dist2_2d(wx, wz, ax, az, bx, bz) <= c_lim2:
                                    civic_match = role
                                    break
                        if civic_match:
                            break
                    if civic_match:
                        break
                if civic_match:
                    break

        # 4. Civic role & roof calibration
        if civic_match == "church" or b.civic_role == "church":
            if b.civic_role != "church":
                stats["churches"] += 1
            b.civic_role = "church"
            if b.height_m <= 24.0 and b.roof_shape == "flat":
                b.roof_shape = "hipped"
        elif civic_match == "parking" or b.civic_role == "parking":
            if b.civic_role != "parking":
                stats["parkings"] += 1
            b.civic_role = "parking"
            b.kind = "commercial"
        elif b.civic_role in _INSTITUTIONAL_ROLES and b.height_m < 62.0:
            b.kind = "commercial"

        # 5. Height calibration from official doorplate max floor
        has_major_commercial = bool(brand_cats & _MAJOR_COMMERCIAL_CATS)
        if max_floor >= 1:
            if max_floor >= 16 or b.kind == "tower":
                floor_h = 3.8
            elif b.kind == "commercial" or has_major_commercial or b.civic_role in ("hospital", "school"):
                floor_h = 3.5
            else:
                floor_h = 3.2
            parapet = 2.0 if max_floor >= 12 else 1.2
            cal_h = max(3.8, min(180.0, max_floor * floor_h + parapet))
            if not b.has_explicit_height and not b.has_explicit_levels:
                b.height_m = cal_h
                b.floor_count = max_floor
                stats["heights_calibrated"] += 1
            elif not b.has_explicit_height and b.has_explicit_levels and cal_h > b.height_m + 5.5:
                b.height_m = cal_h
                b.floor_count = max_floor
                stats["heights_boosted"] += 1
        if has_basement:
            b.has_basement = True

        # 6. Model-type (kind) supplementation for generic OSM buildings (or tower promotion at >= 62 m)
        orig_kind = b.kind
        if b.civic_role not in ("church", "parking"):
            if not b.has_explicit_kind or b.height_m >= 62.0:
                if b.height_m >= 62.0:
                    b.kind = "tower"
                elif not b.has_explicit_kind:
                    if (has_major_commercial or len(brand_cats) >= 2) and b.height_m >= 12.0:
                        b.kind = "commercial"
                    elif brand_cats and b.height_m >= 24.0:
                        b.kind = "commercial"
                    elif 36.0 <= b.height_m < 62.0:
                        b.kind = "residential" if door_rows >= 24 else "commercial"
                    elif max_floor >= 1 and b.height_m < 20.0 and not has_major_commercial:
                        b.kind = "residential"
        if b.kind != orig_kind:
            if b.kind == "commercial":
                stats["to_commercial"] += 1
            elif b.kind == "tower":
                stats["to_tower"] += 1
            elif b.kind == "residential":
                stats["to_residential"] += 1
    return stats


def _pt_seg_dist2_2d(px: float, pz: float, ax: float, az: float, bx: float, bz: float) -> float:
    ex, ez = bx - ax, bz - az
    l2 = ex * ex + ez * ez
    if l2 < 1e-10:
        dx, dz = px - ax, pz - az
        return dx * dx + dz * dz
    t = max(0.0, min(1.0, ((px - ax) * ex + (pz - az) * ez) / l2))
    dx = px - (ax + t * ex)
    dz = pz - (az + t * ez)
    return dx * dx + dz * dz


def _build_rail_corridor_grid(
    elevated_rails: list,
    cell: float = _RAIL_CORRIDOR_CELL,
) -> dict[tuple[int, int], list[tuple[float, float, float, float, float]]]:
    """Spatial grid of elevated MRT rail segments (ax, az, bx, bz, half_w) for building exclusion."""
    grid: dict[tuple[int, int], list[tuple[float, float, float, float, float]]] = {}
    for rw in elevated_rails:
        half_w = max(0.052, rw.width_m / 200.0 + 0.008)
        pts = rw.pts_xz
        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            seg = (ax, az, bx, bz, half_w)
            gx0 = int(math.floor((min(ax, bx) - half_w) / cell))
            gx1 = int(math.floor((max(ax, bx) + half_w) / cell))
            gz0 = int(math.floor((min(az, bz) - half_w) / cell))
            gz1 = int(math.floor((max(az, bz) + half_w) / cell))
            for gz in range(gz0, gz1 + 1):
                for gx in range(gx0, gx1 + 1):
                    grid.setdefault((gx, gz), []).append(seg)
    return grid


def _building_blocks_elevated_rail(b: BuildingFootprint) -> bool:
    """Return True if a building footprint encroaches on an elevated MRT viaduct right-of-way."""
    if not _RAIL_CORRIDOR_GRID or b.height_m < 5.0:
        return False
    poly = b.poly_xz
    if not poly:
        return False
    minx = min(p[0] for p in poly)
    maxx = max(p[0] for p in poly)
    minz = min(p[1] for p in poly)
    maxz = max(p[1] for p in poly)
    pad = 0.12
    gx0 = int(math.floor((minx - pad) / _RAIL_CORRIDOR_CELL))
    gx1 = int(math.floor((maxx + pad) / _RAIL_CORRIDOR_CELL))
    gz0 = int(math.floor((minz - pad) / _RAIL_CORRIDOR_CELL))
    gz1 = int(math.floor((maxz + pad) / _RAIL_CORRIDOR_CELL))
    cands: set[tuple[float, float, float, float, float]] = set()
    for gz in range(gz0, gz1 + 1):
        for gx in range(gx0, gx1 + 1):
            segs = _RAIL_CORRIDOR_GRID.get((gx, gz))
            if segs:
                cands.update(segs)
    if not cands:
        return False
    n = len(poly)
    for ax, az, bx, bz, hw in cands:
        if max(ax, bx) + hw < minx or min(ax, bx) - hw > maxx:
            continue
        if max(az, bz) + hw < minz or min(az, bz) - hw > maxz:
            continue
        hw2 = hw * hw
        if _pt_seg_dist2_2d(b.center_xz[0], b.center_xz[1], ax, az, bx, bz) <= hw2:
            return True
        for i in range(n):
            p0 = poly[i]
            if _pt_seg_dist2_2d(p0[0], p0[1], ax, az, bx, bz) <= hw2:
                return True
            p1 = poly[(i + 1) % n]
            mx = 0.5 * (p0[0] + p1[0])
            mz = 0.5 * (p0[1] + p1[1])
            if _pt_seg_dist2_2d(mx, mz, ax, az, bx, bz) <= hw2:
                return True
        seg_len = math.hypot(bx - ax, bz - az)
        steps = max(1, int(math.ceil(seg_len / 0.08)))
        for s_i in range(steps + 1):
            t = s_i / steps
            sx = ax + (bx - ax) * t
            sz = az + (bz - az) * t
            if minx <= sx <= maxx and minz <= sz <= maxz and _point_in_poly_2d(sx, sz, poly):
                return True
    return False


def _build_infill_exclusion_cells(roads: list, aprons: list, elevated_rails: list | None = None) -> set[tuple[int, int]]:
    """Build city-wide O(1) exclusion grid tightly hugging roads (+4 m), intersections & elevated rail."""
    blocked: set[tuple[int, int]] = set()
    inv_c = 1.0 / _INFILL_CELL

    def mark_circle(cx: float, cz: float, radius: float) -> None:
        gx0 = int(math.floor((cx - radius) * inv_c))
        gx1 = int(math.floor((cx + radius) * inv_c))
        gz0 = int(math.floor((cz - radius) * inv_c))
        gz1 = int(math.floor((cz + radius) * inv_c))
        r2 = radius * radius
        for gz in range(gz0, gz1 + 1):
            pz = (gz + 0.5) * _INFILL_CELL
            dz = pz - cz
            for gx in range(gx0, gx1 + 1):
                px = (gx + 0.5) * _INFILL_CELL
                dx = px - cx
                if dx * dx + dz * dz <= r2:
                    blocked.add((gx, gz))

    for ap in aprons:
        mark_circle(ap.cx, ap.cz, ap.apron_r + 0.08)

    for rw in roads:
        if rw.is_tunnel or rw.hw_class < 1 or rw.hw_class >= 6 or (rw.flags & 1) != 0 or rw.layer > 0:
            continue
        pts = rw.pts_xz
        pad = 0.04 + (rw.width_m * 0.5) / 100.0
        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            seg_len = math.hypot(bx - ax, bz - az)
            steps = max(1, int(math.ceil(seg_len / _INFILL_CELL)))
            for s_i in range(steps + 1):
                t = s_i / steps
                mark_circle(ax + (bx - ax) * t, az + (bz - az) * t, pad)

    if elevated_rails:
        for rw in elevated_rails:
            pts = rw.pts_xz
            pad = max(0.08, rw.width_m / 200.0 + 0.05)
            for i in range(len(pts) - 1):
                ax, az = pts[i]
                bx, bz = pts[i + 1]
                seg_len = math.hypot(bx - ax, bz - az)
                steps = max(1, int(math.ceil(seg_len / _INFILL_CELL)))
                for s_i in range(steps + 1):
                    t = s_i / steps
                    mark_circle(ax + (bx - ax) * t, az + (bz - az) * t, pad)
    return blocked


def _with_bboxes(polys: list[list[tuple[float, float]]]) -> list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]]:
    out: list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]] = []
    for p in polys:
        if len(p) < 3:
            continue
        xs = [q[0] for q in p]
        zs = [q[1] for q in p]
        out.append(((min(xs), min(zs), max(xs), max(zs)), p))
    return out


def _build_poly_grid(
    items: list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]],
) -> dict[tuple[int, int], list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]]]:
    """Unit-cell (1.0 world unit = 100 m) spatial grid for O(k) bbox-filtered polygon checks."""
    g: dict[tuple[int, int], list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]]] = {}
    for it in items:
        b0, b1, b2, b3 = it[0]
        for gz in range(int(math.floor(b1)), int(math.floor(b3)) + 1):
            for gx in range(int(math.floor(b0)), int(math.floor(b2)) + 1):
                g.setdefault((gx, gz), []).append(it)
    return g


def _synthesize_urban_infill(
    existing: list[BuildingFootprint],
    bbox_xz: tuple[float, float, float, float],
    terrain: TerrainSampler,
    park_polys: list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]],
    water_polys: list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]],
    max_infill: int,
    slug: str,
    blocked_cells: set[tuple[int, int]] | None = None,
) -> list[BuildingFootprint]:
    """Deterministically fill empty basin gaps near real OSM buildings using exact polygon exclusion."""
    if not existing or max_infill <= 0:
        return []
    bx0, bz0, bx1, bz1 = bbox_xz
    occ_cell = 0.12  # 12 m spatial hash marking every real OSM building bbox (+3 m margin)
    occ_inv = 1.0 / occ_cell
    occ_grid: set[tuple[int, int]] = set()
    cell = 0.24  # 24 m tight infill grid matching Taipei urban walkup blocks
    nx = max(1, int(math.ceil((bx1 - bx0) / cell)))
    nz = max(1, int(math.ceil((bz1 - bz0) / cell)))
    real_cells: set[tuple[int, int]] = set()
    for b in existing:
        pxs = [p[0] for p in b.poly_xz]
        pzs = [p[1] for p in b.poly_xz]
        mx0, mx1 = min(pxs) - 0.03, max(pxs) + 0.03
        mz0, mz1 = min(pzs) - 0.03, max(pzs) + 0.03
        for gz in range(int(math.floor(mz0 * occ_inv)), int(math.floor(mz1 * occ_inv)) + 1):
            for gx in range(int(math.floor(mx0 * occ_inv)), int(math.floor(mx1 * occ_inv)) + 1):
                occ_grid.add((gx, gz))
        ix = int(math.floor((b.center_xz[0] - bx0) / cell))
        iz = int(math.floor((b.center_xz[1] - bz0) / cell))
        if 0 <= ix < nx and 0 <= iz < nz:
            real_cells.add((ix, iz))

    # Mark cells near real OSM buildings (<= ~240 m)
    near_real: set[tuple[int, int]] = set()
    for rx, rz in real_cells:
        for dz in range(-6, 7):
            for dx in range(-6, 7):
                if dx * dx + dz * dz <= 40:
                    ix, iz = rx + dx, rz + dz
                    if 0 <= ix < nx and 0 <= iz < nz:
                        near_real.add((ix, iz))

    # Songshan Airport exclusion box (WGS84 25.062..25.075, 121.535..121.569)
    ap_x0, ap_z1 = wgs84_to_world_xz(25.062, 121.535)
    ap_x1, ap_z0 = wgs84_to_world_xz(25.075, 121.569)

    park_g = _build_poly_grid(park_polys)
    water_g = _build_poly_grid(water_polys)
    slug_seed = sum(ord(ch) * (i + 17) for i, ch in enumerate(slug))
    out: list[BuildingFootprint] = []
    candidates = sorted(near_real - real_cells)
    candidates.sort(key=lambda c: ((c[0] * 73856093) ^ (c[1] * 19349663) ^ slug_seed) & 0xFFFFF)
    for ix, iz in candidates:
        if len(out) >= max_infill:
            break
        cx = bx0 + (ix + 0.5) * cell
        cz = bz0 + (iz + 0.5) * cell
        if ap_x0 <= cx <= ap_x1 and ap_z0 <= cz <= ap_z1:
            continue
        if is_excluded_by_landmark(cx, cz) or is_excluded_by_bridge(cx, cz, extra_pad=0.35):
            continue
        if _point_near_river(cx, cz, pad=1.55):
            continue
        h = ((ix * 374761393) ^ (iz * 668265263) ^ slug_seed) & 0xFFFF
        hw = 0.065 + 0.030 * ((h & 0xFF) / 255.0)
        hd = 0.065 + 0.030 * (((h >> 8) & 0xFF) / 255.0)
        height_m = 11.0 + 13.0 * (((h * 31) & 0xFF) / 255.0)
        ox = cx + (((h >> 3) & 15) / 15.0 - 0.5) * 0.06
        oz = cz + (((h >> 7) & 15) / 15.0 - 0.5) * 0.06
        sample_pts = (
            (ox, oz),
            (ox - hw, oz - hd),
            (ox + hw, oz - hd),
            (ox + hw, oz + hd),
            (ox - hw, oz + hd),
        )
        # Hoist O(1) cell checks above polygon/DEM probes (zero mutations, bit-identical output).
        if any((int(math.floor(qx * occ_inv)), int(math.floor(qz * occ_inv))) in occ_grid for qx, qz in sample_pts):
            continue
        if blocked_cells and any(
            (int(math.floor(qx / _INFILL_CELL)), int(math.floor(qz / _INFILL_CELL))) in blocked_cells
            for qx, qz in sample_pts
        ):
            continue
        park_probes = (
            (cx, cz),
            (cx - 0.14, cz - 0.14),
            (cx + 0.14, cz - 0.14),
            (cx + 0.14, cz + 0.14),
            (cx - 0.14, cz + 0.14),
        )
        if any(
            pb[0] <= qx <= pb[2] and pb[1] <= qz <= pb[3] and _point_in_poly_2d(qx, qz, poly)
            for qx, qz in park_probes
            for pb, poly in park_g.get((int(math.floor(qx)), int(math.floor(qz))), ())
        ):
            continue
        water_probes = (
            (cx, cz),
            (cx - 0.50, cz),
            (cx + 0.50, cz),
            (cx, cz - 0.50),
            (cx, cz + 0.50),
            (cx - 0.35, cz - 0.35),
            (cx + 0.35, cz + 0.35),
        )
        if any(
            wb[0] <= qx <= wb[2] and wb[1] <= qz <= wb[3] and _point_in_poly_2d(qx, qz, poly)
            for qx, qz in water_probes
            for wb, poly in water_g.get((int(math.floor(qx)), int(math.floor(qz))), ())
        ):
            continue
        yc = terrain.sample_y(cx, cz)
        if yc >= 0.36:
            continue
        sx = abs(terrain.sample_y(cx + 0.12, cz) - terrain.sample_y(cx - 0.12, cz)) / 0.24
        sz = abs(terrain.sample_y(cx, cz + 0.12) - terrain.sample_y(cx, cz - 0.12)) / 0.24
        if math.hypot(sx, sz) >= 0.16:
            continue
        poly = [(ox - hw, oz - hd), (ox + hw, oz - hd), (ox + hw, oz + hd), (ox - hw, oz + hd)]
        out.append(
            BuildingFootprint(
                poly_xz=poly,
                height_m=height_m,
                min_height_m=0.0,
                roof_shape="flat",
                kind="residential" if height_m < 21.0 else "commercial",
                source="infill",
                center_xz=(ox, oz),
            )
        )
    return out


_DISTRICT_BBOXES: list[tuple[str, float, float, float, float, float, float]] = []
for _dd in DISTRICTS:
    _s, _w, _n, _e = _dd.bbox_wgs84
    _bx0, _bz1 = wgs84_to_world_xz(_s, _w)
    _bx1, _bz0 = wgs84_to_world_xz(_n, _e)
    _DISTRICT_BBOXES.append((_dd.slug, _bx0, _bz0, _bx1, _bz1, 0.5 * (_bx0 + _bx1), 0.5 * (_bz0 + _bz1)))


def _district_owns_point(slug: str, cx: float, cz: float) -> bool:
    """Assign overlapping district-bbox points uniquely to the nearest district center (zero duplicate buildings!)."""
    best_slug = ""
    best_d2 = float("inf")
    for d_slug, bx0, bz0, bx1, bz1, dcx, dcz in _DISTRICT_BBOXES:
        if bx0 <= cx <= bx1 and bz0 <= cz <= bz1:
            d2 = (cx - dcx) ** 2 + (cz - dcz) ** 2
            if d2 < best_d2:
                best_d2 = d2
                best_slug = d_slug
    return best_slug == slug


def _format_building_holes(b: BuildingFootprint, use_obb: bool) -> str:
    if use_obb or not getattr(b, "holes_xz", None):
        return ""
    return " " + " ".join(
        "hole " + ";".join(f"{hx:.3f},{hz:.3f}" for hx, hz in hr) + " hole_parapet"
        for hr in b.holes_xz
    )


def _format_building_recesses(recesses: list[ConcaveRecessSpec]) -> str:
    if not recesses:
        return ""
    return " " + " ".join(rc.to_scene_token() for rc in recesses)


def _format_building_voids(voids: list[ConcaveVoidSpec]) -> str:
    if not voids:
        return ""
    return " " + " ".join(vd.to_scene_token() for vd in voids)


def _build_district_worker(args: tuple[str, str, str]) -> tuple[str, int, int, int, dict[str, int]]:
    slug, profile, out_dir_str = args
    out_dir = pathlib.Path(out_dir_str)
    d: DistrictInfo = next(x for x in DISTRICTS if x.slug == slug)
    terrain = _SHARED_TERRAIN if _SHARED_TERRAIN is not None else TerrainSampler(DTM_DIR, DEM_DIR)

    blds: list[BuildingFootprint] = []
    if _SHARED_DISTRICT_RAW_BLDS is not None and slug in _SHARED_DISTRICT_RAW_BLDS:
        blds.extend(_SHARED_DISTRICT_RAW_BLDS[slug])
    else:
        full_osm = OSM_DIR / f"{slug}_full.json"
        sum_osm = OSM_DIR / f"{slug}_summary.json"
        if full_osm.exists() and (profile == "full" or not sum_osm.exists()):
            blds.extend(load_osm_buildings(full_osm, d.default_height_m))
        elif sum_osm.exists():
            blds.extend(load_osm_buildings(sum_osm, d.default_height_m))

    if GOV_DIR.exists():
        for gj in sorted(GOV_DIR.glob(f"{slug}*.geojson")):
            blds.extend(load_geojson_buildings(gj, d.default_height_m))

    s, w, n, e = d.bbox_wgs84
    bx0, bz1 = wgs84_to_world_xz(s, w)
    bx1, bz0 = wgs84_to_world_xz(n, e)

    # Exact park & water polygon exclusion (fork-shared + bbox/grid-accelerated) loaded BEFORE building filter
    park_polys: list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]] = []
    if _SHARED_PARK_BBOX_POLYS is not None:
        for (px0, pz0, px1, pz1), p in _SHARED_PARK_BBOX_POLYS:
            if px1 >= bx0 and px0 <= bx1 and pz1 >= bz0 and pz0 <= bz1:
                park_polys.append(((px0, pz0, px1, pz1), p))
    else:
        park_path = OSM_DIR / "taipei_parks.json"
        if park_path.exists():
            for (px0, pz0, px1, pz1), p in _with_bboxes(load_osm_polygons(park_path, lambda t: t.get("leisure") == "park")):
                if px1 >= bx0 and px0 <= bx1 and pz1 >= bz0 and pz0 <= bz1:
                    park_polys.append(((px0, pz0, px1, pz1), p))
    water_polys: list[tuple[tuple[float, float, float, float], list[tuple[float, float]]]] = []
    if _SHARED_WATER_BBOX_POLYS is not None:
        for (px0, pz0, px1, pz1), p in _SHARED_WATER_BBOX_POLYS:
            if px1 >= bx0 and px0 <= bx1 and pz1 >= bz0 and pz0 <= bz1:
                water_polys.append(((px0, pz0, px1, pz1), p))
    else:
        water_path = OSM_DIR / "taipei_water.json"
        if water_path.exists():
            for (px0, pz0, px1, pz1), p in _with_bboxes(
                load_osm_polygons(water_path, lambda t: t.get("natural") == "water" or t.get("water") == "river" or t.get("waterway") == "riverbank")
            ):
                if px1 >= bx0 and px0 <= bx1 and pz1 >= bz0 and pz0 <= bz1:
                    water_polys.append(((px0, pz0, px1, pz1), p))
    water_g = _build_poly_grid(water_polys)

    def _pt_in_water(px: float, pz: float) -> bool:
        for (wx0, wz0, wx1, wz1), wp in water_g.get((int(math.floor(px)), int(math.floor(pz))), ()):
            if wx0 <= px <= wx1 and wz0 <= pz <= wz1 and _point_in_water_poly(px, pz, wp):
                return True
        return False

    def _building_in_water(b: BuildingFootprint) -> bool:
        if _pt_in_water(b.center_xz[0], b.center_xz[1]):
            return True
        hits = 0
        for px, pz in b.poly_xz:
            if _pt_in_water(px, pz):
                hits += 1
                if hits >= 2:
                    return True
        return False

    filtered: list[BuildingFootprint] = []
    rail_dropped = 0
    for b in blds:
        cx, cz = b.center_xz
        if not (bx0 <= cx <= bx1 and bz0 <= cz <= bz1):
            continue
        if not _district_owns_point(slug, cx, cz):
            continue
        if is_excluded_by_landmark(cx, cz) or is_excluded_by_bridge(cx, cz):
            continue
        if _building_in_water(b):
            continue
        if _building_blocks_elevated_rail(b):
            rail_dropped += 1
            continue
        # Drop micro-footprints (< 10 m^2 regardless of height), tall toothpick slivers (< 2.2 m wide & >= 12 m tall), and tiny low sheds
        area_w = abs(signed_area_2d(b.poly_xz))
        perim_w = sum(
            math.hypot(b.poly_xz[(i + 1) % len(b.poly_xz)][0] - b.poly_xz[i][0],
                       b.poly_xz[(i + 1) % len(b.poly_xz)][1] - b.poly_xz[i][1])
            for i in range(len(b.poly_xz))
        )
        eff_w = (4.0 * area_w / perim_w) if perim_w > 1e-6 else 0.0
        if area_w < 0.0010 or (b.height_m >= 12.0 and eff_w < 0.022) or (b.height_m < 8.0 and area_w < 0.0014):
            continue
        filtered.append(b)

    filtered, ov_stats = resolve_building_overlaps(filtered)
    cal_stats = calibrate_buildings(filtered, _SHARED_CAL_PRIORS)
    cal_stats["ov_in"] = ov_stats["input"]
    cal_stats["ov_out"] = ov_stats["output"]
    cal_stats["ov_comps"] = ov_stats["components"]
    cal_stats["ov_replaced"] = ov_stats["outlines_replaced_by_parts"]
    cal_stats["ov_dups"] = ov_stats["duplicates_dropped"]
    cal_stats["ov_stack"] = ov_stats["towers_stacked"]
    cal_stats["ov_micro"] = ov_stats["micro_separated"]

    infill_cap = 320 if profile == "showcase" else 3000
    infill = [
        b for b in _synthesize_urban_infill(
            filtered, (bx0, bz0, bx1, bz1), terrain, park_polys, water_polys, infill_cap, slug, _INFILL_BLOCKED_CELLS
        )
        if _district_owns_point(slug, b.center_xz[0], b.center_xz[1])
    ]

    tier_items: list[tuple[BuildingFootprint, bool]] = []
    if profile == "showcase":
        hero = _select_showcase_buildings(filtered, d.showcase_cap)
        hero_ids = {id(b) for b in hero}
        rest = [b for b in filtered if id(b) not in hero_ids]
        # Deterministic spatial shuffle so OBB urban fabric spreads evenly across all streets
        rest.sort(key=lambda b: abs(int(round(b.center_xz[0] * 7919.0 + b.center_xz[1] * 104729.0))) % 999983)
        fabric = rest[: int(d.fabric_cap * 1.6)]
        tier_items = [(b, False) for b in hero] + [(b, True) for b in fabric] + [(b, True) for b in infill]
    else:
        # Full city: LOD2 exact polygons >= 26m, compact LOD1 OBB < 26m + infill for unmapped gaps
        tier_items = [(b, b.height_m < 26.0) for b in filtered] + [(b, True) for b in infill]

    lines: list[str] = [
        f"# Taipei City — {d.en_name} District ({d.zh_name}) | {len(tier_items)} parametric buildings | © OpenStreetMap contributors",
    ]
    roof_map = {"pyramidal": "pyramidal", "hipped": "hipped", "dome": "dome"}
    b_tris_est = 0
    conc_by_key = _SHARED_CONCAVE_BY_KEY or {}
    conc_by_oid = _SHARED_CONCAVE_BY_OID or {}
    for b, use_obb in tier_items:
        ground_y = terrain.sample_y(b.center_xz[0], b.center_xz[1])
        is_elev_bldg = b.min_height_m > 0.5
        y_base = ground_y + (meters_to_world(b.min_height_m) if is_elev_bldg else -0.16)
        y_top = ground_y + meters_to_world(b.height_m)
        y_base_shift = 0.0
        if not is_elev_bldg and _SHARED_TUNNEL_CLEAR_GRID:
            t_ceil = _tunnel_ceiling_under_building(b.poly_xz, b.center_xz, _SHARED_TUNNEL_CLEAR_GRID)
            if t_ceil is not None and t_ceil > y_base:
                if y_top <= t_ceil + 0.015:
                    continue
                y_base_shift = t_ceil - y_base
                y_base = t_ceil
        if y_top <= y_base + 0.005:
            continue
        canon_pts = canonicalize_building_poly_xz(b.poly_xz)
        if len(canon_pts) < 3:
            continue
        recesses: list[ConcaveRecessSpec] = []
        voids: list[ConcaveVoidSpec] = []
        if b.source != "infill" and y_base_shift == 0.0:
            plan = conc_by_key.get(building_dock_key(b, canon_pts))
            if plan is None and b.osm_id and not is_elev_bldg:
                cand = conc_by_oid.get(int(b.osm_id))
                if cand is not None and cand.n_verts == len(canon_pts):
                    plan = cand
            if plan is not None:
                bh_cur = y_top - y_base
                recesses = [
                    rc for rc in plan.recesses
                    if 0 <= rc.edge_index < len(canon_pts) and rc.y1_rel <= bh_cur - 0.01
                ]
                voids = [
                    vd for vd in plan.voids
                    if (
                        0 <= vd.edge_a < len(canon_pts)
                        and 0 <= vd.edge_b < len(canon_pts)
                        and vd.edge_a != vd.edge_b
                        and vd.y1_rel <= bh_cur - 0.01
                    )
                ]
        # Phase 1.5–4: never drop real courtyards, recesses, or through-voids via OBB fallback.
        has_holes = bool(getattr(b, "holes_xz", None))
        if has_holes or recesses or voids:
            use_obb = False
        pts_s = ";".join(f"{px:.3f},{pz:.3f}" for px, pz in canon_pts)
        rs = roof_map.get(b.roof_shape.lower(), "flat")
        if b.kind == "tower":
            uv_u, uv_v = 0.28, 0.42
        elif b.kind == "commercial":
            uv_u, uv_v = 0.22, 0.34
        else:
            uv_u, uv_v = 0.19, 0.26
        flags_s = ""
        if not use_obb and b.height_m >= 26.0:
            flags_s += " crown"
        if is_elev_bldg:
            flags_s += " cap_bot"
        hole_s = _format_building_holes(b, use_obb)
        rec_s = _format_building_recesses(recesses)
        void_s = _format_building_voids(voids)
        if has_holes:
            cal_stats["conc_hole_bldgs"] = cal_stats.get("conc_hole_bldgs", 0) + 1
            cal_stats["conc_hole_rings"] = cal_stats.get("conc_hole_rings", 0) + len(b.holes_xz)
        for rc in recesses:
            if rc.kind == "colonnade2f":
                cal_stats["conc_colonnade2f"] = cal_stats.get("conc_colonnade2f", 0) + 1
            elif rc.kind == "skybridge":
                cal_stats["conc_skybridge_doors"] = cal_stats.get("conc_skybridge_doors", 0) + 1
            elif rc.kind == "balcony":
                cal_stats["conc_balcony"] = cal_stats.get("conc_balcony", 0) + 1
            elif rc.kind == "arcade1f":
                cal_stats["conc_arcade1f"] = cal_stats.get("conc_arcade1f", 0) + 1
        for vd in voids:
            if (vd.flags & 1) != 0:
                cal_stats["conc_wind_voids"] = cal_stats.get("conc_wind_voids", 0) + 1
            else:
                cal_stats["conc_passage_voids"] = cal_stats.get("conc_passage_voids", 0) + 1
        lines.append(
            f"building y0 {y_base:.4f} y1 {y_top:.4f} roof {rs} wall {_pick_facade_mat(b)} "
            f"roof_mat {_pick_roof_mat(b)} uv_u {uv_u:.2f} uv_v {uv_v:.2f}{flags_s} pts {pts_s}{hole_s}{rec_s}{void_s}"
        )
        b_tris_est += max(10, len(canon_pts) * 3)

    out_sc = out_dir / "districts" / f"{slug}.scene"
    out_sc.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return slug, len(tier_items), b_tris_est, rail_dropped, cal_stats


def _build_new_taipei_rim(out_dir: pathlib.Path, terrain: TerrainSampler, profile: str) -> tuple[int, int]:
    """Emit opposite-riverbank real OSM buildings (Sanchong/Luzhou + Yonghe/Zhonghe) outside Taipei bboxes."""
    rim_path = OSM_DIR / "new_taipei_rim_full.json"
    if not rim_path.exists():
        return 0, 0
    taipei_boxes = []
    for d in DISTRICTS:
        s, w, n, e = d.bbox_wgs84
        bx0, bz1 = wgs84_to_world_xz(s, w)
        bx1, bz0 = wgs84_to_world_xz(n, e)
        taipei_boxes.append((bx0, bz0, bx1, bz1))

    raw_blds = load_osm_buildings(rim_path, 18.0)
    filtered: list[BuildingFootprint] = []
    for b in raw_blds:
        cx, cz = b.center_xz
        if not (TERRAIN_X0 + 0.5 <= cx <= TERRAIN_X1 - 0.5 and TERRAIN_Z0 + 0.5 <= cz <= TERRAIN_Z1 - 0.5):
            continue
        if any(x0 <= cx <= x1 and z0 <= cz <= z1 for x0, z0, x1, z1 in taipei_boxes):
            continue
        if _point_near_river(cx, cz, pad=0.10):
            continue
        area_w = abs(signed_area_2d(b.poly_xz))
        perim_w = sum(
            math.hypot(b.poly_xz[(i + 1) % len(b.poly_xz)][0] - b.poly_xz[i][0],
                       b.poly_xz[(i + 1) % len(b.poly_xz)][1] - b.poly_xz[i][1])
            for i in range(len(b.poly_xz))
        )
        eff_w = (4.0 * area_w / perim_w) if perim_w > 1e-6 else 0.0
        if area_w < 0.0010 or (b.height_m >= 12.0 and eff_w < 0.022) or (b.height_m < 8.0 and area_w < 0.0014):
            continue
        filtered.append(b)

    filtered, rim_ov = resolve_building_overlaps(filtered)
    print(f"[taipei] New Taipei rim overlaps resolved: {rim_ov}")

    if profile == "showcase" and len(filtered) > 1200:
        filtered.sort(key=lambda b: (b.height_m >= 24.0, abs(int(round(b.center_xz[0] * 7919.0 + b.center_xz[1] * 104729.0))) % 999983), reverse=True)
        filtered = filtered[:1200]

    lines: list[str] = [
        f"# New Taipei City opposite-riverbank rim (Sanchong/Luzhou & Yonghe/Zhonghe) | {len(filtered)} buildings | © OpenStreetMap contributors",
    ]
    b_tris_est = 0
    for b in filtered:
        gy = terrain.sample_y(b.center_xz[0], b.center_xz[1])
        y0 = gy - 0.16
        y1 = gy + meters_to_world(b.height_m)
        if y1 <= y0 + 0.005:
            continue
        pts_s = ";".join(f"{px:.3f},{pz:.3f}" for px, pz in b.poly_xz)
        uv_u = 0.28 if b.kind == "tower" else (0.22 if b.kind == "commercial" else 0.19)
        uv_v = 0.42 if b.kind == "tower" else (0.34 if b.kind == "commercial" else 0.26)
        hole_s = _format_building_holes(b, False)
        lines.append(
            f"building y0 {y0:.4f} y1 {y1:.4f} roof flat wall {_pick_facade_mat(b)} "
            f"roof_mat {_pick_roof_mat(b)} uv_u {uv_u:.2f} uv_v {uv_v:.2f} pts {pts_s}{hole_s}"
        )
        b_tris_est += max(10, len(b.poly_xz) * 3)
    out_sc = out_dir / "districts" / "new_taipei_rim.scene"
    out_sc.write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(filtered), b_tris_est


def _write_scene_manifest(scene_out: pathlib.Path, out_dir: pathlib.Path, profile: str, has_rim: bool = False) -> None:
    rel = os.path.relpath(out_dir, scene_out.parent).replace("\\", "/")
    lines = [
        f"# Taipei City 3D ({profile}) — open-data modular 12-district scene",
        "# Data: © OpenStreetMap contributors (ODbL v1.0); Terrain: Mapzen/SRTM. See docs/DATA_LICENSES.md.",
        "# World scale: 1 unit = 100 m | origin = Taipei Main Station | +X East, +Y Up, -Z North",
        "camera target 35.0 1.6 8.0 yaw 0.44 pitch 0.19 distance 36.0 fov 42.0",
        "sky 0.65",
        "metal_roughness 0.22",
        "sun -0.82 0.38 -0.43",
        "haze 0.0014",
        "sun_direct 3.2",
        "",
        f"mtllib {rel}/taipei_city.mtl",
        f"terrain_dem nx {112 if profile == 'showcase' else 144} nz {140 if profile == 'showcase' else 180} mat taipei_ground",
        f"mesh {rel}/rivers.obj",
        f"mesh {rel}/bridges.obj",
        f"mesh {rel}/landmarks.obj",
        f"include {rel}/elevated_structures.scene",
        f"mesh {rel}/street_detail.obj",
        f"include {rel}/street_instances.scene",
    ]
    for d in DISTRICTS:
        lines.append(f"include {rel}/districts/{d.slug}.scene")
    if has_rim:
        lines.append(f"include {rel}/districts/new_taipei_rim.scene")
    scene_out.parent.mkdir(parents=True, exist_ok=True)
    scene_out.write_text("\n".join(lines) + "\n", encoding="utf-8")


class _StageTimer:
    def __init__(self) -> None:
        self._t0 = time.monotonic()
        self._last = self._t0
        self.stages: list[tuple[str, float]] = []

    def mark(self, name: str) -> None:
        now = time.monotonic()
        self.stages.append((name, now - self._last))
        self._last = now

    def summary(self, profile: str) -> None:
        total = time.monotonic() - self._t0
        shown = [(n, d) for n, d in sorted(self.stages, key=lambda kv: -kv[1]) if d >= 0.05]
        fmt = ", ".join(f"{n}={d:.2f}s" for n, d in shown)
        print(f"[timing] build_city (profile={profile}) total={total:.2f}s: {fmt}", flush=True)
        for name, dur in shown:
            if name == "districts":
                limit = 140.0 if profile == "full" else 25.0
            elif name == "street_detail":
                limit = 40.0 if profile == "full" else 12.0
            else:
                limit = 20.0 if profile == "full" else 8.0
            if dur > limit:
                print(
                    f"[timing][SLOW] build_city stage '{name}' took {dur:.2f}s (budget {limit:.1f}s for {profile})!",
                    flush=True,
                )


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Build modular Taipei City 3D scene from open data.")
    ap.add_argument("--profile", choices=("showcase", "full"), default="showcase")
    ap.add_argument("--out-dir", default="assets/taipei")
    ap.add_argument("--scene-out", default="assets/scenes/taipei_city.scene")
    ap.add_argument("--street-config", default="tools/taipei/street_config.json")
    ap.add_argument("--only-districts", default="", help="Comma-separated district slugs to rebuild (reuses existing others)")
    ap.add_argument("--reuse-static", action="store_true", help="Skip regenerating unchanged static materials/props/RTG/rivers/bridges/landmarks/arterials/rim")
    ap.add_argument("--skip-street-detail", action="store_true", help="Reuse existing street_instances.scene and street_detail.obj")
    args = ap.parse_args(argv)

    valid_slugs = {d.slug for d in DISTRICTS}
    only_slugs: set[str] | None = None
    if args.only_districts.strip():
        parsed = [s.strip().lower() for s in args.only_districts.split(",") if s.strip()]
        bad = [s for s in parsed if s not in valid_slugs]
        if bad:
            raise SystemExit(f"[taipei] Unknown district slug(s) in --only-districts: {', '.join(bad)}")
        only_slugs = set(parsed)

    timer = _StageTimer()
    out_dir = _ROOT / args.out_dir
    scene_out = _ROOT / args.scene_out
    street_cfg = _ROOT / args.street_config
    (out_dir / "districts").mkdir(parents=True, exist_ok=True)
    taipei_src_dir = _ROOT / "tools" / "taipei"

    terrain = TerrainSampler(DTM_DIR, DEM_DIR)
    timer.mark("terrain")
    print(f"[taipei] Terrain source: {terrain.mode}")
    if args.reuse_static and (out_dir / "taipei_city.mtl").exists():
        print("[taipei] Reusing existing materials (taipei_city.mtl)")
    else:
        generate_taipei_materials(out_dir, tex_size=256)
    timer.mark("materials")
    props_dir = _ROOT / "assets" / "props"
    if args.reuse_static and (props_dir / "prop_atlas.png").exists():
        print("[taipei] Reusing existing prop library (assets/props)")
    else:
        prop_stats = generate_prop_library(props_dir)
        print(f"[taipei] Prop library: {len(prop_stats)} reusable OBJ units ({sum(prop_stats.values())} unique tri)")
    timer.mark("props")

    # Cache parsed OSM roads, parks, water, cycleways, elevated structures, transit, brands & civic POIs.
    osm_vec_deps = [
        taipei_src_dir / "loaders.py",
        taipei_src_dir / "brands.py",
        taipei_src_dir / "coords.py",
        OSM_DIR / "taipei_parks.json",
        OSM_DIR / "taipei_water.json",
        OSM_DIR / "taipei_roads_major.json",
        *sorted(OSM_DIR.glob("roads_*.json")),
        *sorted(OSM_DIR.glob("*elevated*.json")),
        *sorted(OSM_DIR.glob("*skybridge*.json")),
        *sorted(OSM_DIR.glob("*floodwall*.json")),
        *sorted(OSM_DIR.glob("*transit*.json")),
        *sorted(OSM_DIR.glob("*underpass*.json")),
        *sorted(OSM_DIR.glob("*brand*.json")),
        *sorted(OSM_DIR.glob("*civic*.json")),
        *sorted(OSM_DIR.glob("*cycle*.json")),
    ]
    osm_vec = load_or_build_cache(
        "osm_vec_bundle",
        osm_vec_deps,
        lambda: {
            "park_polys": load_osm_polygons(OSM_DIR / "taipei_parks.json", lambda t: t.get("leisure") == "park")
            if (OSM_DIR / "taipei_parks.json").exists()
            else [],
            "water_polys_ctx": load_osm_polygons(
                OSM_DIR / "taipei_water.json",
                lambda t: t.get("natural") == "water" or t.get("water") == "river" or t.get("waterway") == "riverbank",
            )
            if (OSM_DIR / "taipei_water.json").exists()
            else [],
            "roads": load_detailed_osm_roads(OSM_DIR),
            "cycleways": load_osm_cycleways(OSM_DIR),
            "elevated_rails": load_osm_elevated_rail(OSM_DIR),
            "skybridges": load_osm_skybridges(OSM_DIR),
            "floodwalls": load_osm_floodwalls(OSM_DIR),
            "transit_data": load_osm_transit(OSM_DIR),
            "osm_brands": load_osm_brands(OSM_DIR),
            "civic_places": load_osm_civic_places(OSM_DIR),
            "building_passages": load_osm_building_passages(OSM_DIR),
        },
        version=4,
    )
    park_polys = osm_vec["park_polys"]
    water_polys_ctx = osm_vec["water_polys_ctx"]
    roads = osm_vec["roads"]
    cycleways = osm_vec["cycleways"]
    elevated_rails = osm_vec["elevated_rails"]
    skybridges = osm_vec["skybridges"]
    floodwalls = osm_vec["floodwalls"]
    transit_data = osm_vec["transit_data"]
    mrt_stations, mrt_entrances, bus_stops, bus_stations = transit_data
    underpass_portals = load_osm_underpasses(OSM_DIR, mrt_entrances=mrt_entrances)
    osm_brands = osm_vec["osm_brands"]
    civic_places = osm_vec["civic_places"]
    building_passages = osm_vec["building_passages"]
    road_topo = RoadTopologyGraph(roads)
    timer.mark("osm_roads_parks")

    rtg_path = out_dir / "taipei_ground.rtg"
    if args.reuse_static and rtg_path.exists():
        print("[taipei] Reusing existing taipei_ground.rtg")
    else:
        print(f"[taipei] Packing RTG1 vector ground map: {len(park_polys)} parks, {len(roads)} detailed roads ({len(road_topo.surface_pinned_nodes)} pinned OSM nodes), {len(cycleways)} cycleways...")
        write_rtg_ground_map(
            rtg_path,
            terrain,
            TERRAIN_X0, TERRAIN_X1, TERRAIN_Z0, TERRAIN_Z1,
            park_polys=park_polys,
            roads=roads,
            river_channels=MAJOR_RIVER_CHANNELS,
            dem_size=256,
            cycleways=cycleways,
            topo=road_topo,
        )
    timer.mark("rtg_pack")

    t_nx = 96 if args.profile == "showcase" else 160
    t_nz = 120 if args.profile == "showcase" else 200
    t_tris = t_nx * t_nz * 2
    mesh_y = _make_terrain_mesh_sampler(terrain, 255, 255, TERRAIN_X0, TERRAIN_X1, TERRAIN_Z0, TERRAIN_Z1)
    if args.reuse_static and (out_dir / "rivers.obj").exists():
        r_tris = 0
    else:
        r_tris = _build_rivers(out_dir, terrain, mesh_y, args.profile)
    timer.mark("rivers")
    if args.reuse_static and (out_dir / "bridges.obj").exists():
        b_tris = 0
    else:
        b_tris = build_bridges_obj(out_dir, terrain)
    timer.mark("bridges")
    if args.reuse_static and (out_dir / "landmarks.obj").exists():
        l_tris = 0
    else:
        l_tris = build_landmarks_obj(out_dir, terrain)
    timer.mark("landmarks")
    intersections = load_or_build_cache(
        f"road_graph_{args.profile}",
        [
            taipei_src_dir / "road_network.py",
            taipei_src_dir / "road_topology.py",
            taipei_src_dir / "loaders.py",
            OSM_DIR / "taipei_roads_major.json",
            *sorted(OSM_DIR.glob("roads_*.json")),
        ],
        lambda: build_road_graph(roads, min_hw_class=2),
        version=2,
    )
    timer.mark("road_graph")
    print(f"[taipei] Road graph: {len(intersections)} merged surface intersections across 12 districts")
    from tools.taipei.street_detail import load_street_config
    scfg = load_street_config(street_cfg)
    _, upgraded_aprons, _ = build_city_arterial_roads_obj(out_dir, roads, intersections, mesh_y, args.profile, scfg.get("rules"))
    timer.mark("arterials")

    # Cache parsed per-district raw buildings (also fork-shared into district workers so OSM JSONs parse ONCE).
    from tools.taipei.addresses import CSV_PATH as ADDR_CSV_PATH, load_building_calibration_priors
    dist_osm_files: list[pathlib.Path] = []
    for d_info in DISTRICTS:
        p_full = OSM_DIR / f"{d_info.slug}_full.json"
        p_sum = OSM_DIR / f"{d_info.slug}_summary.json"
        if p_full.exists() and (args.profile == "full" or not p_sum.exists()):
            dist_osm_files.append(p_full)
        elif p_sum.exists():
            dist_osm_files.append(p_sum)

    def _load_district_raw_blds() -> dict[str, list[BuildingFootprint]]:
        out_map: dict[str, list[BuildingFootprint]] = {}
        for d_info in DISTRICTS:
            p_full = OSM_DIR / f"{d_info.slug}_full.json"
            p_sum = OSM_DIR / f"{d_info.slug}_summary.json"
            if p_full.exists() and (args.profile == "full" or not p_sum.exists()):
                out_map[d_info.slug] = load_osm_buildings(p_full, d_info.default_height_m)
            elif p_sum.exists():
                out_map[d_info.slug] = load_osm_buildings(p_sum, d_info.default_height_m)
            else:
                out_map[d_info.slug] = []
        return out_map

    district_raw_blds: dict[str, list[BuildingFootprint]] = load_or_build_cache(
        f"district_raw_blds_{args.profile}",
        [taipei_src_dir / "loaders.py", taipei_src_dir / "districts.py", *dist_osm_files],
        _load_district_raw_blds,
        extra_key=args.profile,
        version=1,
    )
    timer.mark("osm_buildings")

    cal_priors = load_or_build_cache(
        f"cal_priors_{args.profile}",
        [
            taipei_src_dir / "addresses.py",
            taipei_src_dir / "brands.py",
            taipei_src_dir / "loaders.py",
            ADDR_CSV_PATH,
            *sorted(OSM_DIR.glob("*brand*.json")),
            *sorted(OSM_DIR.glob("*civic*.json")),
        ],
        lambda: load_building_calibration_priors(ADDR_CSV_PATH, osm_brands, civic_places),
        extra_key=args.profile,
        version=1,
    )

    def _build_resolved_all_blds() -> tuple[list[BuildingFootprint], dict, dict]:
        combined: list[BuildingFootprint] = []
        for d_info in DISTRICTS:
            # Shallow-copy dataclass fields so in-place calibration never mutates cached district_raw_blds.
            combined.extend(dataclasses.replace(b) for b in district_raw_blds.get(d_info.slug, ()))
        resolved, ov_st = resolve_building_overlaps(combined)
        cal_st = calibrate_buildings(resolved, cal_priors)
        return resolved, ov_st, cal_st

    all_osm_blds, ctx_ov_stats, ctx_cal_stats = load_or_build_cache(
        f"all_osm_blds_resolved_{args.profile}",
        [
            taipei_src_dir / "building_overlap.py",
            taipei_src_dir / "addresses.py",
            taipei_src_dir / "brands.py",
            taipei_src_dir / "loaders.py",
            taipei_src_dir / "districts.py",
            ADDR_CSV_PATH,
            *dist_osm_files,
            *sorted(OSM_DIR.glob("*brand*.json")),
            *sorted(OSM_DIR.glob("*civic*.json")),
        ],
        _build_resolved_all_blds,
        extra_key=args.profile,
        version=1,
    )
    print(f"[taipei] Chained-brand OSM POIs loaded: {len(osm_brands)} | civic_places={len(civic_places)} | ctx_ov={ctx_ov_stats} | ctx_cal={ctx_cal_stats}")

    docks_by_sb_end, docks_by_bldg = match_skybridge_docks(skybridges, all_osm_blds)
    print(f"[taipei] Phase 2 skybridge docks: {len(docks_by_sb_end)} endpoints docked to {len(docks_by_bldg)} host buildings")

    dem_dep_files = [
        *(sorted(p for p in DTM_DIR.rglob("*") if p.is_file()) if DTM_DIR.exists() else []),
        *(sorted(p for p in DEM_DIR.rglob("*") if p.is_file()) if DEM_DIR.exists() else []),
    ]
    concave_by_key, concave_by_oid, conc_plan_stats = load_or_build_cache(
        f"city_concave_map_{args.profile}",
        [
            taipei_src_dir / "concave_planes.py",
            taipei_src_dir / "loaders.py",
            taipei_src_dir / "building_overlap.py",
            taipei_src_dir / "addresses.py",
            taipei_src_dir / "brands.py",
            taipei_src_dir / "districts.py",
            ADDR_CSV_PATH,
            OSM_DIR / "taipei_roads_major.json",
            *dist_osm_files,
            *sorted(OSM_DIR.glob("roads_*.json")),
            *sorted(OSM_DIR.glob("*skybridge*.json")),
            *sorted(OSM_DIR.glob("*underpass*.json")),
            *sorted(OSM_DIR.glob("*cycle*.json")),
            *sorted(OSM_DIR.glob("*brand*.json")),
            *sorted(OSM_DIR.glob("*civic*.json")),
            *dem_dep_files,
        ],
        lambda: compute_city_concave_map(
            all_osm_blds,
            roads,
            docks_by_bldg,
            match_building_passages(building_passages, all_osm_blds),
            terrain.sample_y,
        ),
        extra_key=args.profile,
        version=2,
    )
    print(f"[taipei] Concave city plan (Phases 2–4): {conc_plan_stats}")
    timer.mark("building_ctx")

    # Precompute vehicular tunnel plans ONCE (SSOT for elevated_structures, street_detail, and building foundation clearance)
    tunnel_plans = extract_vehicular_tunnel_plans(road_topo, mesh_y)
    all_tunnel_cutouts = [tc for tp in tunnel_plans for tc in tp.cutouts]

    # Precompute likely median bus-island station coords so raised concrete medians leave clean cutouts
    bus_island_zones = [n.pos_xz for n in bus_stations]
    bus_island_zones.extend(n.pos_xz for n in bus_stops if n.has_shelter)
    elev_stats = build_elevated_structures_scene(
        out_dir, roads, elevated_rails, skybridges, floodwalls, upgraded_aprons, mesh_y, args.profile,
        mrt_stations=mrt_stations, bus_island_zones=bus_island_zones,
        skybridge_docks=docks_by_sb_end,
        topo=road_topo,
        tunnel_plans=tunnel_plans,
    )
    timer.mark("elevated")
    print(
        f"[taipei] Elevated & tunnel structures (proc_mesh): "
        f"expressways={elev_stats['expressway_sweeps']} (ramps={elev_stats['elevated_ramps']}), "
        f"tunnels={elev_stats['tunnel_tubes']} (troughs={elev_stats['underpass_troughs']}, cutouts={elev_stats['terrain_cutouts']}), "
        f"mrt={elev_stats['mrt_sweeps']} (stations={elev_stats['mrt_stations']}), "
        f"skybridges={elev_stats['skybridge_sweeps']} (docked={elev_stats.get('skybridges_docked', 0)}), floodwalls={elev_stats['floodwall_sweeps']}, "
        f"medians={elev_stats['median_sweeps']}, sidewalks_3d={elev_stats['sidewalk_sweeps']}, pillars={elev_stats['pillars']}"
    )
    print(f"[taipei] Transit OSM: mrt_stations={len(mrt_stations)}, entrances={len(mrt_entrances)}, bus_stops={len(bus_stops)}, bus_stations={len(bus_stations)}, underpass_portals={len(underpass_portals)}")

    if args.skip_street_detail and (out_dir / "street_instances.scene").exists() and (out_dir / "street_detail.obj").exists():
        print("[taipei] Skipping street_detail (--skip-street-detail; reusing existing files)")
        s_tris, s_inst, cam_hints = 0, 0, {}
    else:
        s_tris, s_inst, cam_hints = build_street_detail_obj(
            out_dir, _ROOT / "assets" / "props", terrain, 255, 255, TERRAIN_X0, TERRAIN_X1, TERRAIN_Z0, TERRAIN_Z1,
            roads=roads, aprons=upgraded_aprons, all_buildings=all_osm_blds, profile=args.profile, config_path=street_cfg,
            viaduct_piers=None, transit_data=transit_data,
            park_polys=park_polys, water_polys=water_polys_ctx, cycleways=cycleways,
            skybridge_terminals=elev_stats.get("skybridge_terminals"),
            underpass_portals=underpass_portals,
            brands=osm_brands,
            civic_places=civic_places,
            concave_by_key=concave_by_key,
            concave_by_oid=concave_by_oid,
            tunnel_cutouts=all_tunnel_cutouts,
        )
    timer.mark("street_detail")
    print(f"[taipei] Context: terrain={t_tris} tri, rivers={r_tris} tri, bridges={b_tris} tri, landmarks={l_tris} tri, intersections={len(upgraded_aprons)}, floodwalls_obj={s_tris} tri (+{s_inst} TLAS/BLAS prop instances)")
    rd_tris = 0
    for cid, cstr in cam_hints.items():
        print(f"[taipei] Street-view hint ({cid}): --cam {cstr}")

    # Export compact real-DEM preview grid for offline Web preview bundling
    dem_preview_path = out_dir / "dem_preview.json"
    if not (args.reuse_static and dem_preview_path.exists()):
        dem_preview = export_dem_grid(terrain, 32, 36, TERRAIN_X0, TERRAIN_X1, TERRAIN_Z0, TERRAIN_Z1)
        dem_preview_path.write_text(json.dumps(dem_preview, separators=(",", ":")), encoding="utf-8")
    timer.mark("dem_preview")

    # Build city-wide road, intersection & elevated-MRT exclusion grids & share bare-earth terrain,
    # calibration priors, park/water bbox polys, raw buildings, and Phase 2–4 concave plans via fork CoW.
    global _INFILL_BLOCKED_CELLS, _RAIL_CORRIDOR_GRID, _SHARED_TERRAIN, _SHARED_CAL_PRIORS
    global _SHARED_PARK_BBOX_POLYS, _SHARED_WATER_BBOX_POLYS, _SHARED_DISTRICT_RAW_BLDS
    global _SHARED_CONCAVE_BY_KEY, _SHARED_CONCAVE_BY_OID, _SHARED_TUNNEL_CLEAR_GRID
    _RAIL_CORRIDOR_GRID = _build_rail_corridor_grid(elevated_rails)
    _INFILL_BLOCKED_CELLS = _build_infill_exclusion_cells(roads, upgraded_aprons, elevated_rails=elevated_rails)
    _SHARED_TERRAIN = terrain
    _SHARED_CAL_PRIORS = cal_priors
    _SHARED_PARK_BBOX_POLYS = _with_bboxes(park_polys)
    _SHARED_WATER_BBOX_POLYS = _with_bboxes(water_polys_ctx)
    _SHARED_CONCAVE_BY_KEY = concave_by_key
    _SHARED_CONCAVE_BY_OID = concave_by_oid
    _SHARED_DISTRICT_RAW_BLDS = district_raw_blds
    _SHARED_TUNNEL_CLEAR_GRID = _build_tunnel_clear_grid(tunnel_plans)
    timer.mark("infill_grid")
    print(f"[taipei] Infill exclusion grid: {len(_INFILL_BLOCKED_CELLS)} blocked 20 m cells (all hw>=1 roads + {len(upgraded_aprons)} upgraded intersections + {len(elevated_rails)} elevated rail ways)")

    selected_districts = [d for d in DISTRICTS if only_slugs is None or d.slug in only_slugs]
    if only_slugs is not None:
        missing = [
            d.slug for d in DISTRICTS
            if d.slug not in only_slugs and not (out_dir / "districts" / f"{d.slug}.scene").exists()
        ]
        if missing:
            raise SystemExit(
                f"[taipei] --only-districts requires existing scenes for untouched districts; missing: {', '.join(missing)}"
            )
    tasks = [(d.slug, args.profile, str(out_dir)) for d in selected_districts]
    workers = min(len(tasks), os.cpu_count() or 4)
    total_blds = 0
    total_d_tris = 0
    total_tasks = len(tasks)
    t_b0 = time.monotonic()
    results_map: dict[str, tuple[str, int, int, int, dict[str, int]]] = {}
    try:
        with ProcessPoolExecutor(max_workers=workers) as pool:
            fut_map = {pool.submit(_build_district_worker, t): t[0] for t in tasks}
            done_n = 0
            for fut in as_completed(fut_map):
                slug, nb, nt, rd, cs = fut.result()
                results_map[slug] = (slug, nb, nt, rd, cs)
                done_n += 1
                el = time.monotonic() - t_b0
                eta = el * (total_tasks - done_n) / done_n if done_n > 0 else 0.0
                pct = 100.0 * done_n / total_tasks
                print(
                    f"[progress] stage=build_city done={done_n} total={total_tasks} pct={pct:.1f} "
                    f"elapsed_s={el:.1f} eta_s={eta:.1f} label=District {slug} ({done_n}/{total_tasks})",
                    flush=True,
                )
        results = [results_map[d.slug] for d in selected_districts]
    except (OSError, PermissionError):
        results = []
        for done_n, t in enumerate(tasks, start=1):
            res = _build_district_worker(t)
            results.append(res)
            el = time.monotonic() - t_b0
            eta = el * (total_tasks - done_n) / done_n
            pct = 100.0 * done_n / total_tasks
            print(
                f"[progress] stage=build_city done={done_n} total={total_tasks} pct={pct:.1f} "
                f"elapsed_s={el:.1f} eta_s={eta:.1f} label=District {res[0]} ({done_n}/{total_tasks})",
                flush=True,
            )

    timer.mark("districts")
    total_rail_dropped = 0
    total_cal: dict[str, int] = {
        "heights_calibrated": 0,
        "heights_boosted": 0,
        "to_commercial": 0,
        "to_tower": 0,
        "to_residential": 0,
        "churches": 0,
        "parkings": 0,
    }
    for slug, nb, nt, rd, cs in results:
        total_blds += nb
        total_d_tris += nt
        total_rail_dropped += rd
        for k, v in cs.items():
            total_cal[k] = total_cal.get(k, 0) + v
        rd_note = f" (rail_dropped={rd})" if rd > 0 else ""
        print(f"  - {slug:11s}: {nb:4d} buildings, {nt:5d} tri{rd_note}")
    print(f"[taipei] Elevated-MRT right-of-way exclusion: dropped {total_rail_dropped} track-blocking buildings across 12 districts")
    print(
        f"[taipei] Building calibration summary: "
        f"calibrated_heights={total_cal['heights_calibrated']}, boosted_levels={total_cal['heights_boosted']}, "
        f"upgraded_commercial={total_cal['to_commercial']}, upgraded_tower={total_cal['to_tower']}, "
        f"refined_residential={total_cal['to_residential']}, churches={total_cal['churches']}, parkings={total_cal['parkings']}"
    )
    print(
        f"[taipei] Concave buildings summary (Phases 1.5–4): "
        f"courtyard_buildings={total_cal.get('conc_hole_bldgs', 0)} (rings={total_cal.get('conc_hole_rings', 0)}), "
        f"colonnade2f={total_cal.get('conc_colonnade2f', 0)}, skybridge_doors={total_cal.get('conc_skybridge_doors', 0)}, "
        f"balcony={total_cal.get('conc_balcony', 0)}, arcade1f={total_cal.get('conc_arcade1f', 0)}, "
        f"passage_voids={total_cal.get('conc_passage_voids', 0)}, wind_voids={total_cal.get('conc_wind_voids', 0)}"
    )

    rim_scene = out_dir / "districts" / "new_taipei_rim.scene"
    if args.reuse_static and rim_scene.exists():
        rim_nb, rim_nt = 1, 0
        print("[taipei] Reusing existing new_taipei_rim.scene")
    else:
        rim_nb, rim_nt = _build_new_taipei_rim(out_dir, terrain, args.profile)
    timer.mark("new_taipei_rim")
    if rim_nb > 0 and not (args.reuse_static and rim_scene.exists() and rim_nt == 0):
        total_blds += rim_nb
        total_d_tris += rim_nt
        print(f"  - {'new_taipei':11s}: {rim_nb:4d} buildings, {rim_nt:5d} tri")

    _write_scene_manifest(scene_out, out_dir, args.profile, has_rim=(rim_nb > 0))
    timer.mark("manifest")
    total_tris = t_tris + r_tris + b_tris + l_tris + rd_tris + s_tris + total_d_tris
    print(f"[taipei] Wrote {scene_out.relative_to(_ROOT)} | {total_blds} buildings | {total_tris} total triangles")
    timer.summary(args.profile)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
