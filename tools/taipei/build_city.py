#!/usr/bin/env python3
"""Build modular 3D Taipei City (.obj/.mtl/.png/.scene) from cached open data.

Reads:
  - data/taipei/osm/*.json  (OpenStreetMap ODbL v1.0, © OpenStreetMap contributors)
  - data/taipei/gov/*.geojson (optional Taipei City / data.gov.tw OGDL v1.0)
  - data/taipei/dtm/*.{grd,asc,xyz} (optional MOI/NLSC 20m DTM OGDL v1.0)

Usage:
  python3 tools/taipei/build_city.py --profile showcase --out-dir assets/taipei --scene-out assets/scenes/taipei_city.scene
  python3 tools/taipei/build_city.py --profile full --out-dir build/taipei --scene-out build/taipei/taipei_city.scene
"""

from __future__ import annotations

import argparse
from concurrent.futures import ProcessPoolExecutor
import math
import os
import pathlib
import sys

_ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.taipei.coords import meters_to_world, wgs84_to_world_xz
from tools.taipei.districts import DISTRICTS, DistrictInfo
from tools.taipei.geometry import ObjBuilder, signed_area_2d
from tools.taipei.landmarks import build_landmarks_obj, is_excluded_by_landmark
from tools.taipei.loaders import (
    BuildingFootprint,
    TerrainSampler,
    load_geojson_buildings,
    load_osm_buildings,
    load_osm_polygons,
)
from tools.taipei.materials import generate_taipei_materials

OSM_DIR = _ROOT / "data" / "taipei" / "osm"
GOV_DIR = _ROOT / "data" / "taipei" / "gov"
DTM_DIR = _ROOT / "data" / "taipei" / "dtm"

# Taipei City world bounds (1 unit = 100 m; Taipei Main Station = (0, 0))
TERRAIN_X0, TERRAIN_X1 = -72.0, 152.0
TERRAIN_Z0, TERRAIN_Z1 = -182.0, 102.0


def _build_terrain(out_dir: pathlib.Path, terrain: TerrainSampler, nx: int, nz: int) -> int:
    ob = ObjBuilder("taipei_city.mtl")
    dx = (TERRAIN_X1 - TERRAIN_X0) / nx
    dz = (TERRAIN_Z1 - TERRAIN_Z0) / nz
    heights = [[terrain.sample_y(TERRAIN_X0 + ix * dx, TERRAIN_Z0 + iz * dz) for ix in range(nx + 1)] for iz in range(nz + 1)]

    for iz in range(nz):
        z0 = TERRAIN_Z0 + iz * dz
        z1 = z0 + dz
        for ix in range(nx):
            x0 = TERRAIN_X0 + ix * dx
            x1 = x0 + dx
            y00 = heights[iz][ix]
            y10 = heights[iz][ix + 1]
            y11 = heights[iz + 1][ix + 1]
            y01 = heights[iz + 1][ix]
            avg_m = 0.25 * (y00 + y10 + y11 + y01) * 100.0
            if avg_m > 125.0:
                mat = "taipei_mountain"
            elif avg_m > 55.0:
                mat = "taipei_foothills"
            else:
                mat = "taipei_basin_ground"
            uv_s = 0.04
            ob.add_quad(
                mat,
                (x0, y01, z1),
                (x1, y11, z1),
                (x1, y10, z0),
                (x0, y00, z0),
                (x0 * uv_s, z1 * uv_s),
                (x1 * uv_s, z1 * uv_s),
                (x1 * uv_s, z0 * uv_s),
                (x0 * uv_s, z0 * uv_s),
            )
    return ob.write(out_dir / "terrain.obj", f"Taipei Basin & mountain terrain ({terrain.mode})")


def _build_ribbon_river(ob: ObjBuilder, pts_xz: list[tuple[float, float]], half_w: float, terrain: TerrainSampler) -> int:
    tris = 0
    for i in range(len(pts_xz) - 1):
        ax, az = pts_xz[i]
        bx, bz = pts_xz[i + 1]
        ex, ez = bx - ax, bz - az
        elen = math.hypot(ex, ez)
        if elen < 1e-4:
            continue
        nx, nz = -ez / elen * half_w, ex / elen * half_w
        y0l = min(terrain.sample_y(ax - nx, az - nz), 0.14) + 0.085
        y0r = min(terrain.sample_y(ax + nx, az + nz), 0.14) + 0.085
        y1r = min(terrain.sample_y(bx + nx, bz + nz), 0.14) + 0.085
        y1l = min(terrain.sample_y(bx - nx, bz - nz), 0.14) + 0.085
        p0 = (ax - nx, y0l, az - nz)
        p1 = (ax + nx, y0r, az + nz)
        p2 = (bx + nx, y1r, bz + nz)
        p3 = (bx - nx, y1l, bz - nz)
        ob.add_quad("taipei_river", p0, p1, p2, p3, (0, 0), (1, 0), (1, elen * 0.1), (0, elen * 0.1), (0, 1, 0))
        tris += 2
    return tris


def _build_rivers(out_dir: pathlib.Path, terrain: TerrainSampler, profile: str) -> int:
    ob = ObjBuilder("taipei_city.mtl")
    count = 0
    water_path = OSM_DIR / "taipei_water.json"
    if water_path.exists():
        polys = load_osm_polygons(water_path, lambda t: t.get("natural") == "water" or t.get("water") == "river" or t.get("waterway") == "riverbank")
        min_area = 0.25 if profile == "showcase" else 0.02
        kept = []
        for p in polys:
            area = abs(signed_area_2d(p))
            if area >= min_area:
                kept.append((area, p))
        kept.sort(key=lambda t: t[0], reverse=True)
        limit = 85 if profile == "showcase" else len(kept)
        for _, p in kept[:limit]:
            count += ob.add_flat_polygon(p, lambda x, z: min(terrain.sample_y(x, z), 0.14), "taipei_river", y_offset=0.075, uv_scale=0.06)

    # Ensure major named river channels remain visually continuous across the flat basin
    tamsui = [wgs84_to_world_xz(*ll) for ll in [(25.105, 121.472), (25.090, 121.486), (25.072, 121.500), (25.048, 121.500), (25.025, 121.487)]]
    keelung = [wgs84_to_world_xz(*ll) for ll in [(25.096, 121.500), (25.084, 121.515), (25.076, 121.535), (25.072, 121.564), (25.058, 121.584), (25.056, 121.622)]]
    xindian = [wgs84_to_world_xz(*ll) for ll in [(25.025, 121.487), (25.012, 121.512), (24.996, 121.532), (24.976, 121.535)]]
    count += _build_ribbon_river(ob, tamsui, 2.2, terrain)
    count += _build_ribbon_river(ob, keelung, 1.3, terrain)
    count += _build_ribbon_river(ob, xindian, 1.3, terrain)
    return ob.write(out_dir / "rivers.obj", "Taipei rivers (Tamsui, Keelung, Xindian) — © OpenStreetMap contributors")


def _build_parks(out_dir: pathlib.Path, terrain: TerrainSampler, profile: str) -> int:
    ob = ObjBuilder("taipei_city.mtl")
    count = 0
    park_path = OSM_DIR / "taipei_parks.json"
    if park_path.exists():
        polys = load_osm_polygons(park_path, lambda t: t.get("leisure") == "park")
        min_area = 0.25 if profile == "showcase" else 0.04
        kept = []
        for p in polys:
            area = abs(signed_area_2d(p))
            if area >= min_area:
                kept.append((area, p))
        kept.sort(key=lambda t: t[0], reverse=True)
        limit = 75 if profile == "showcase" else len(kept)
        for _, p in kept[:limit]:
            count += ob.add_flat_polygon(p, terrain.sample_y, "taipei_park", y_offset=0.065, uv_scale=0.12)
    return ob.write(out_dir / "parks.obj", "Taipei major parks — © OpenStreetMap contributors")


def _select_showcase_buildings(blds: list[BuildingFootprint], cap: int) -> list[BuildingFootprint]:
    """Select tallest & most spatially representative buildings across the district."""
    if len(blds) <= cap:
        return blds
    # Bucket into ~400m cells so every neighborhood has representation, plus global tallest towers
    blds_sorted = sorted(blds, key=lambda b: b.height_m, reverse=True)
    chosen: list[BuildingFootprint] = []
    seen_cells: dict[tuple[int, int], int] = {}
    # First pass: keep top 25% purely by skyline height
    top_n = max(12, cap // 3)
    for b in blds_sorted:
        if len(chosen) >= top_n:
            break
        cell = (int(math.floor(b.center_xz[0] / 3.0)), int(math.floor(b.center_xz[1] / 3.0)))
        if seen_cells.get(cell, 0) < 3:
            chosen.append(b)
            seen_cells[cell] = seen_cells.get(cell, 0) + 1
    # Second pass: spatial coverage across remaining cells
    used_ids = {id(b) for b in chosen}
    for b in blds_sorted:
        if len(chosen) >= cap:
            break
        if id(b) in used_ids:
            continue
        cell = (int(math.floor(b.center_xz[0] / 4.0)), int(math.floor(b.center_xz[1] / 4.0)))
        if seen_cells.get(cell, 0) < 2:
            chosen.append(b)
            used_ids.add(id(b))
            seen_cells[cell] = seen_cells.get(cell, 0) + 1
    # Fill remainder if still under cap
    for b in blds_sorted:
        if len(chosen) >= cap:
            break
        if id(b) not in used_ids:
            chosen.append(b)
            used_ids.add(id(b))
    return chosen


def _build_district_worker(args: tuple[str, str, str]) -> tuple[str, int, int]:
    slug, profile, out_dir_str = args
    out_dir = pathlib.Path(out_dir_str)
    d: DistrictInfo = next(x for x in DISTRICTS if x.slug == slug)
    terrain = TerrainSampler(DTM_DIR)

    blds: list[BuildingFootprint] = []
    # Prefer full OSM cache if available; otherwise summary cache
    full_osm = OSM_DIR / f"{slug}_full.json"
    sum_osm = OSM_DIR / f"{slug}_summary.json"
    if full_osm.exists() and (profile == "full" or not sum_osm.exists()):
        blds.extend(load_osm_buildings(full_osm, d.default_height_m))
    elif sum_osm.exists():
        blds.extend(load_osm_buildings(sum_osm, d.default_height_m))

    # Merge optional local OGDL v1.0 GeoJSON buildings (e.g. data.taipei / data.gov.tw)
    if GOV_DIR.exists():
        for gj in sorted(GOV_DIR.glob(f"{slug}*.geojson")):
            blds.extend(load_geojson_buildings(gj, d.default_height_m))

    # Filter footprints strictly inside district bbox and outside landmark exclusion radii
    s, w, n, e = d.bbox_wgs84
    bx0, bz1 = wgs84_to_world_xz(s, w)
    bx1, bz0 = wgs84_to_world_xz(n, e)
    filtered: list[BuildingFootprint] = []
    for b in blds:
        cx, cz = b.center_xz
        if not (bx0 <= cx <= bx1 and bz0 <= cz <= bz1):
            continue
        if is_excluded_by_landmark(cx, cz):
            continue
        filtered.append(b)

    if profile == "showcase":
        filtered = _select_showcase_buildings(filtered, d.showcase_cap)

    ob = ObjBuilder("../taipei_city.mtl")
    for b in filtered:
        ground_y = terrain.sample_y(b.center_xz[0], b.center_xz[1])
        y_base = ground_y - 0.14 + meters_to_world(b.min_height_m)
        y_top = ground_y + meters_to_world(b.height_m)
        if b.kind == "tower":
            mat = "taipei_glass_tower"
        elif b.kind == "commercial":
            mat = "taipei_commercial"
        else:
            mat = "taipei_residential"
        ob.add_extruded_polygon(
            b.poly_xz,
            y_base=y_base,
            y_top=y_top,
            wall_mat=mat,
            roof_mat="taipei_roof_concrete",
            roof_shape=b.roof_shape,
            uv_scale_u=0.35 if b.kind == "tower" else 0.28,
            uv_scale_v=0.40 if b.kind == "tower" else 0.30,
        )

    tris = ob.write(
        out_dir / "districts" / f"{slug}.obj",
        f"Taipei City — {d.en_name} District ({d.zh_name}) | {len(filtered)} buildings | © OpenStreetMap contributors",
    )
    return slug, len(filtered), tris


def _write_scene_manifest(scene_out: pathlib.Path, out_dir: pathlib.Path, profile: str) -> None:
    rel = os.path.relpath(out_dir, scene_out.parent).replace("\\", "/")
    lines = [
        f"# Taipei City 3D ({profile}) — open-data modular 12-district scene",
        "# Data: © OpenStreetMap contributors (ODbL v1.0). See docs/DATA_LICENSES.md.",
        "# World scale: 1 unit = 100 m | origin = Taipei Main Station | +X East, +Y Up, -Z North",
        "camera target 33.0 1.6 10.0 yaw 0.48 pitch 0.21 distance 40.0 fov 42.0",
        "sky 1.25",
        "metal_roughness 0.22",
        "",
        f"mesh {rel}/terrain.obj",
        f"mesh {rel}/rivers.obj",
        f"mesh {rel}/parks.obj",
        f"mesh {rel}/landmarks.obj",
    ]
    for d in DISTRICTS:
        lines.append(f"mesh {rel}/districts/{d.slug}.obj")
    scene_out.parent.mkdir(parents=True, exist_ok=True)
    scene_out.write_text("\n".join(lines) + "\n", encoding="utf-8")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Build modular Taipei City 3D scene from open data.")
    ap.add_argument("--profile", choices=("showcase", "full"), default="showcase")
    ap.add_argument("--out-dir", default="assets/taipei")
    ap.add_argument("--scene-out", default="assets/scenes/taipei_city.scene")
    args = ap.parse_args(argv)

    out_dir = _ROOT / args.out_dir
    scene_out = _ROOT / args.scene_out
    (out_dir / "districts").mkdir(parents=True, exist_ok=True)

    terrain = TerrainSampler(DTM_DIR)
    print(f"[taipei] Terrain source: {terrain.mode}")
    generate_taipei_materials(out_dir, tex_size=128)

    t_tris = _build_terrain(out_dir, terrain, nx=56 if args.profile == "showcase" else 140, nz=70 if args.profile == "showcase" else 180)
    r_tris = _build_rivers(out_dir, terrain, args.profile)
    p_tris = _build_parks(out_dir, terrain, args.profile)
    l_tris = build_landmarks_obj(out_dir, terrain)
    print(f"[taipei] Context: terrain={t_tris} tri, rivers={r_tris} tri, parks={p_tris} tri, landmarks={l_tris} tri")

    tasks = [(d.slug, args.profile, str(out_dir)) for d in DISTRICTS]
    workers = min(len(tasks), os.cpu_count() or 4)
    total_blds = 0
    total_d_tris = 0
    try:
        with ProcessPoolExecutor(max_workers=workers) as pool:
            results = list(pool.map(_build_district_worker, tasks))
    except (OSError, PermissionError):
        results = [_build_district_worker(t) for t in tasks]

    for slug, nb, nt in results:
        total_blds += nb
        total_d_tris += nt
        print(f"  - {slug:11s}: {nb:4d} buildings, {nt:5d} tri")

    _write_scene_manifest(scene_out, out_dir, args.profile)
    total_tris = t_tris + r_tris + p_tris + l_tris + total_d_tris
    print(f"[taipei] Wrote {scene_out.relative_to(_ROOT)} | {total_blds} buildings | {total_tris} total triangles")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
