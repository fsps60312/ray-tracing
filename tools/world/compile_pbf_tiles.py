#!/usr/bin/env python3
"""Streaming zero-dependency .osm.pbf -> RTW1 + 2 km RTT1 world tile compiler.

Why: Compiles regional or island-scale OSM .pbf extracts directly into 2 km RTT1 tiles
     with Liang-Barsky boundary clipping and shared-border DEMs (Phase 4 of
     docs/LARGE_WORLD_ARCHITECTURE.md) using Python stdlib only.
Depends on: tools/world/geo_twd97.py, tools/world/osm_pbf.py, tools/world/pack_world.py.
Used by: CLI invocation, tools/world/test_world_pipeline.py.
"""

from __future__ import annotations

import argparse
import math
import sys
import time
from pathlib import Path
from typing import Callable

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent.parent))

from tools.world.geo_twd97 import (
    METERS_PER_UNIT,
    TILE_HALF_WORLD,
    TILE_SIZE_WORLD,
    wgs84_to_world_xz,
)
from tools.world.osm_pbf import iter_pbf_elements
from tools.world.pack_world import (
    TileBuildData,
    TileBuilding,
    TilePlace,
    TileRiver,
    TileRoad,
    TileRoadAnchor,
    clip_polyline_to_box,
    pack_blue_chunk,
    pack_gpu_material,
    pack_rdnm_json,
    pack_rtg1,
    pack_rtpl,
    write_rtt1,
    write_rtw1,
)

HIGHWAY_CLASS_WIDTH: dict[str, tuple[int, float]] = {
    "living_street": (0, 5.5),
    "service": (0, 5.0),
    "residential": (1, 7.5),
    "unclassified": (1, 8.0),
    "tertiary": (2, 10.5),
    "tertiary_link": (2, 8.5),
    "secondary": (3, 14.0),
    "secondary_link": (3, 10.0),
    "primary": (4, 18.0),
    "primary_link": (4, 12.0),
    "trunk": (5, 22.0),
    "trunk_link": (5, 13.0),
    "motorway": (6, 24.0),
    "motorway_link": (6, 13.0),
    "cycleway": (8, 3.6),
}


def default_world_materials() -> list[bytes]:
    """Compact default material palette for OSM-compiled tiles (ground + facades + roofs)."""
    return [
        # 0: Textured RTG1 ground (atlas slot [0..1]^2; re-rasterized on load from macro RTG1)
        pack_gpu_material((1.0, 1.0, 1.0), 0.0, 0.92, 1.5, 0.0, 1.0, (0.0, 0.0, 1.0, 1.0)),
        # 1: Warm Taipei concrete facade
        pack_gpu_material((0.76, 0.72, 0.66), 0.0, 0.85),
        # 2: Terracotta / brick residential facade
        pack_gpu_material((0.68, 0.44, 0.36), 0.0, 0.84),
        # 3: Modern glass curtain-wall office tower (coat)
        pack_gpu_material((0.28, 0.42, 0.54), 4.0, 0.12, 1.52),
        # 4: Light beige stucco
        pack_gpu_material((0.82, 0.79, 0.72), 0.0, 0.86),
        # 5: Concrete flat roof
        pack_gpu_material((0.48, 0.49, 0.51), 0.0, 0.90),
        # 6: Terracotta pitched roof
        pack_gpu_material((0.58, 0.28, 0.22), 0.0, 0.82),
    ]


def _parse_float_tag(raw: str | None) -> float | None:
    if not raw:
        return None
    s = raw.strip().lower().replace("m", "").replace(" ", "")
    try:
        v = float(s)
        return v if math.isfinite(v) and v > 0.0 else None
    except ValueError:
        return None


def _building_height_m(tags: dict[str, str]) -> float:
    h = _parse_float_tag(tags.get("height"))
    if h is not None:
        return max(3.5, min(520.0, h))
    lv = _parse_float_tag(tags.get("building:levels"))
    if lv is not None:
        return max(3.5, min(400.0, lv * 3.4 + 1.2))
    btype = tags.get("building", "yes")
    if btype in ("commercial", "office", "hotel"):
        return 28.0
    if btype in ("apartments", "residential"):
        return 18.0
    if btype in ("house", "detached"):
        return 9.5
    return 14.0


def _building_materials(wid: int, height_m: float, tags: dict[str, str]) -> tuple[int, int, int]:
    btype = tags.get("building", "yes")
    if height_m >= 38.0 or btype in ("office", "commercial", "hotel"):
        return 3, 5, 0
    roof_tag = tags.get("roof:shape", "")
    roof_shape = 1 if roof_tag in ("pyramidal", "gabled", "hipped") else 0
    wall_mat = (1, 2, 4)[wid % 3]
    roof_mat = 6 if roof_shape != 0 else 5
    return wall_mat, roof_mat, roof_shape


def _world_xz_to_tile(wx: float, wz: float) -> tuple[int, int]:
    tx = math.floor((wx + TILE_HALF_WORLD) / TILE_SIZE_WORLD)
    tz = math.floor((wz + TILE_HALF_WORLD) / TILE_SIZE_WORLD)
    return tx, tz


def compile_pbf_to_world(
    pbf_path: Path,
    out_dir: Path,
    dem_fn_m: Callable[[float, float], float] | None = None,
    dem_res: int = 33,
    macro_dem_res: int = 65,
    verbose: bool = True,
) -> dict[str, int | float]:
    """Compiles an .osm.pbf extract into out_dir/world.rtw + out_dir/tiles/{tx}_{tz}.rtt."""
    t0 = time.perf_counter()
    if dem_fn_m is None:
        dem_fn_m = lambda _wx, _wz: 10.0  # flat 10 m basin fallback

    # Pass 1: Node coordinate table + address/POI nodes
    node_xz: dict[int, tuple[float, float]] = {}
    poi_nodes: list[tuple[float, float, str, str]] = []
    for elem in iter_pbf_elements(pbf_path):
        if elem[0] != "node":
            continue
        _, nid, lat, lon, tags = elem
        wx, wz = wgs84_to_world_xz(lat, lon)
        node_xz[nid] = (wx, wz)
        if tags and ("addr:housenumber" in tags or "name" in tags):
            street = tags.get("addr:street", "")
            hnum = tags.get("addr:housenumber", "")
            addr = f"{street} {hnum}".strip()
            store = tags.get("name", "")
            if addr or store:
                poi_nodes.append((wx, wz, addr, store))

    t1 = time.perf_counter()

    # Pass 2: Stream ways into 2 km tile buckets + macro road/park/river summaries
    tiles: dict[tuple[int, int], TileBuildData] = {}
    macro_roads: list[TileRoad] = []
    macro_parks: list[list[tuple[float, float]]] = []
    macro_rivers: list[TileRiver] = []

    def get_tile(tx: int, tz: int) -> TileBuildData:
        td = tiles.get((tx, tz))
        if td is None:
            td = TileBuildData(tx=tx, tz=tz)
            tiles[(tx, tz)] = td
        return td

    # Assign POIs to tiles
    for wx, wz, addr, store in poi_nodes:
        tx, tz = _world_xz_to_tile(wx, wz)
        lx = wx - tx * TILE_SIZE_WORLD
        lz = wz - tz * TILE_SIZE_WORLD
        get_tile(tx, tz).places.append(
            TilePlace(lx - 0.12, lz - 0.12, lx + 0.12, lz + 0.12, addr, store, store or addr)
        )

    bld_total = 0
    road_total = 0
    for elem in iter_pbf_elements(pbf_path):
        if elem[0] != "way":
            continue
        _, wid, refs, tags = elem
        if not tags or len(refs) < 2:
            continue
        pts_w = [node_xz[r] for r in refs if r in node_xz]
        if len(pts_w) < 2:
            continue

        # 1. Buildings
        if "building" in tags and len(pts_w) >= 3:
            poly = pts_w[:-1] if pts_w[0] == pts_w[-1] else pts_w
            if len(poly) >= 3:
                cx = sum(p[0] for p in poly) / len(poly)
                cz = sum(p[1] for p in poly) / len(poly)
                tx, tz = _world_xz_to_tile(cx, cz)
                ox = tx * TILE_SIZE_WORLD
                oz = tz * TILE_SIZE_WORLD
                local_poly = [(p[0] - ox, p[1] - oz) for p in poly]
                h_m = _building_height_m(tags)
                y_base = dem_fn_m(cx, cz) / METERS_PER_UNIT - 0.004
                y_top = y_base + h_m / METERS_PER_UNIT + 0.004
                wmat, rmat, rshape = _building_materials(wid, h_m, tags)
                td = get_tile(tx, tz)
                td.buildings.append(TileBuilding(local_poly, y_base, y_top, wmat, rmat, rshape))
                bld_total += 1
                addr = f"{tags.get('addr:street', '')} {tags.get('addr:housenumber', '')}".strip()
                store = tags.get("name", "")
                if addr or store:
                    xs = [p[0] for p in local_poly]
                    zs = [p[1] for p in local_poly]
                    td.places.append(
                        TilePlace(min(xs), min(zs), max(xs), max(zs), addr, store, store or addr)
                    )
            continue

        # 2. Roads (Liang-Barsky clipped per overlapping 2 km tile for shared border vertices)
        hw = tags.get("highway")
        if hw in HIGHWAY_CLASS_WIDTH:
            cls, def_w = HIGHWAY_CLASS_WIDTH[hw]
            w_m = _parse_float_tag(tags.get("width"))
            if w_m is None:
                lanes = _parse_float_tag(tags.get("lanes"))
                w_m = max(4.5, min(36.0, lanes * 3.5)) if lanes is not None else def_w
            rflags = 0
            if tags.get("bridge") in ("yes", "viaduct"):
                rflags |= 1
            if tags.get("oneway") in ("yes", "1", "true"):
                rflags |= 2
            if cls >= 5 or w_m >= 21.0:
                rflags |= 4
            macro_roads.append(TileRoad(pts_w, cls, w_m, rflags))
            road_total += 1
            rname = tags.get("name:en") or tags.get("name") or ""

            min_x = min(p[0] for p in pts_w)
            max_x = max(p[0] for p in pts_w)
            min_z = min(p[1] for p in pts_w)
            max_z = max(p[1] for p in pts_w)
            tx0, tz0 = _world_xz_to_tile(min_x, min_z)
            tx1, tz1 = _world_xz_to_tile(max_x, max_z)
            for tz in range(tz0, tz1 + 1):
                for tx in range(tx0, tx1 + 1):
                    ox = tx * TILE_SIZE_WORLD
                    oz = tz * TILE_SIZE_WORLD
                    loc_pts = [(p[0] - ox, p[1] - oz) for p in pts_w]
                    for run in clip_polyline_to_box(loc_pts, -TILE_HALF_WORLD, TILE_HALF_WORLD):
                        td = get_tile(tx, tz)
                        td.roads.append(TileRoad(run, cls, w_m, rflags))
                        if rname and len(run) >= 2:
                            mid = len(run) // 2
                            ax, az = run[max(0, mid - 1)]
                            bx, bz = run[mid]
                            dx, dz = bx - ax, bz - az
                            dl = math.hypot(dx, dz)
                            tx_dir, tz_dir = (dx / dl, dz / dl) if dl > 1e-5 else (1.0, 0.0)
                            td.road_anchors.append(
                                TileRoadAnchor(rname, cls, 0.5 * (ax + bx), 0.5 * (az + bz), tx_dir, tz_dir)
                            )
            continue

        # 3. Parks
        if (
            tags.get("leisure") in ("park", "garden", "playground")
            or tags.get("landuse") in ("forest", "grass", "recreation_ground", "meadow")
        ) and len(pts_w) >= 3:
            poly = pts_w[:-1] if pts_w[0] == pts_w[-1] else pts_w
            if len(poly) >= 3:
                macro_parks.append(poly)
                min_x = min(p[0] for p in poly)
                max_x = max(p[0] for p in poly)
                min_z = min(p[1] for p in poly)
                max_z = max(p[1] for p in poly)
                tx0, tz0 = _world_xz_to_tile(min_x, min_z)
                tx1, tz1 = _world_xz_to_tile(max_x, max_z)
                for tz in range(tz0, tz1 + 1):
                    for tx in range(tx0, tx1 + 1):
                        ox = tx * TILE_SIZE_WORLD
                        oz = tz * TILE_SIZE_WORLD
                        get_tile(tx, tz).parks.append([(p[0] - ox, p[1] - oz) for p in poly])
            continue

        # 4. Rivers
        if tags.get("waterway") in ("river", "canal"):
            hw_w = (_parse_float_tag(tags.get("width")) or 36.0) * 0.5 / METERS_PER_UNIT
            macro_rivers.append(TileRiver(pts_w, hw_w))
            min_x = min(p[0] for p in pts_w)
            max_x = max(p[0] for p in pts_w)
            min_z = min(p[1] for p in pts_w)
            max_z = max(p[1] for p in pts_w)
            tx0, tz0 = _world_xz_to_tile(min_x, min_z)
            tx1, tz1 = _world_xz_to_tile(max_x, max_z)
            for tz in range(tz0, tz1 + 1):
                for tx in range(tx0, tx1 + 1):
                    ox = tx * TILE_SIZE_WORLD
                    oz = tz * TILE_SIZE_WORLD
                    loc_pts = [(p[0] - ox, p[1] - oz) for p in pts_w]
                    for run in clip_polyline_to_box(loc_pts, -TILE_HALF_WORLD, TILE_HALF_WORLD):
                        get_tile(tx, tz).rivers.append(TileRiver(run, hw_w))

    if not tiles:
        raise ValueError(f"No spatial elements found in {pbf_path}")

    # Pass 3: Pack each 2 km RTT1 tile with shared-border DEM + macro RTG1 + RTW1 manifest
    tiles_dir = out_dir / "tiles"
    tiles_dir.mkdir(parents=True, exist_ok=True)
    tile_entries: list[tuple[int, int, int, int, int]] = []

    min_tx = min(k[0] for k in tiles)
    max_tx = max(k[0] for k in tiles)
    min_tz = min(k[1] for k in tiles)
    max_tz = max(k[1] for k in tiles)

    for (tx, tz), td in sorted(tiles.items()):
        ox = tx * TILE_SIZE_WORLD
        oz = tz * TILE_SIZE_WORLD
        dem_dm: list[int] = []
        for j in range(dem_res):
            lz = -TILE_HALF_WORLD + TILE_SIZE_WORLD * (j / (dem_res - 1))
            for i in range(dem_res):
                lx = -TILE_HALF_WORLD + TILE_SIZE_WORLD * (i / (dem_res - 1))
                dem_dm.append(max(0, min(65535, round(dem_fn_m(ox + lx, oz + lz) * 10.0))))

        rtg_bytes = pack_rtg1(
            -TILE_HALF_WORLD,
            TILE_HALF_WORLD,
            -TILE_HALF_WORLD,
            TILE_HALF_WORLD,
            dem_res,
            dem_res,
            dem_dm,
            td.parks,
            td.rivers,
            td.roads,
            compress=True,
        )
        blue_bytes = pack_blue_chunk(td.buildings) if td.buildings else b""
        rtpl_bytes = pack_rtpl(td.places) if td.places else b""
        rdnm_bytes = pack_rdnm_json(td.road_anchors) if td.road_anchors else b""

        tpath = tiles_dir / f"{tx}_{tz}.rtt"
        tflags, fsz = write_rtt1(
            tpath, tx, tz, blue_bytes, rtg_bytes, rtpl_bytes, rdnm_bytes, len(td.buildings), compress=True
        )
        tile_entries.append((tx, tz, tflags, fsz, len(td.buildings)))

    # Macro RTG1 covering the compiled world bounding box
    mx0 = min_tx * TILE_SIZE_WORLD - TILE_HALF_WORLD
    mx1 = max_tx * TILE_SIZE_WORLD + TILE_HALF_WORLD
    mz0 = min_tz * TILE_SIZE_WORLD - TILE_HALF_WORLD
    mz1 = max_tz * TILE_SIZE_WORLD + TILE_HALF_WORLD
    macro_dem: list[int] = []
    for j in range(macro_dem_res):
        gz = mz0 + (mz1 - mz0) * (j / (macro_dem_res - 1))
        for i in range(macro_dem_res):
            gx = mx0 + (mx1 - mx0) * (i / (macro_dem_res - 1))
            macro_dem.append(max(0, min(65535, round(dem_fn_m(gx, gz) * 10.0))))
    macro_rtg_bytes = pack_rtg1(
        mx0, mx1, mz0, mz1, macro_dem_res, macro_dem_res, macro_dem, macro_parks, macro_rivers, macro_roads, compress=True
    )

    # Default origin = center tile of compiled bounds; 512x512 atlas slot populated on load from macro RTG1
    def_tx = (min_tx + max_tx) // 2
    def_tz = (min_tz + max_tz) // 2
    atlas_sz = 512
    atlas_rgba = bytes([160, 160, 160, 255]) * (atlas_sz * atlas_sz)
    sun_len = math.hypot(-0.45, 0.68, 0.55)
    defaults = (
        0.0, 0.25, 0.0,                         # cam_target
        0.65, 0.42, 4.5, 45.0,                  # yaw, pitch, distance, fov
        1.0, 0.08,                              # sky_intensity, metal_roughness
        -0.45 / sun_len, 0.68 / sun_len, 0.55 / sun_len,  # sun_dir
        0.0, 2.6,                               # haze_density, sun_direct
        mx0, mx1, mz0, mz1,                     # macro_bounds
    )
    rtw_path = out_dir / "world.rtw"
    rtw_bytes = write_rtw1(
        rtw_path,
        tile_entries,
        default_world_materials(),
        atlas_sz,
        atlas_sz,
        atlas_rgba,
        defaults,
        ground_mat_index=0,
        default_origin=(def_tx, def_tz),
        macro_rtg_bytes=macro_rtg_bytes,
    )
    t2 = time.perf_counter()
    stats = {
        "nodes": len(node_xz),
        "buildings": bld_total,
        "roads": road_total,
        "tiles": len(tile_entries),
        "rtw_bytes": rtw_bytes,
        "pass1_s": round(t1 - t0, 3),
        "total_s": round(t2 - t0, 3),
    }
    if verbose:
        print(
            f"[compile_pbf] {pbf_path.name} -> {out_dir} | "
            f"tiles={stats['tiles']} bld={stats['buildings']} roads={stats['roads']} "
            f"nodes={stats['nodes']} rtw={rtw_bytes} B ({stats['total_s']}s)"
        )
    return stats


def main() -> int:
    ap = argparse.ArgumentParser(description="Compile an OSM .osm.pbf extract into RTW1 + 2 km RTT1 tiles.")
    ap.add_argument("pbf", type=Path, help="Input .osm.pbf file")
    ap.add_argument("-o", "--out", type=Path, required=True, help="Output world directory")
    ap.add_argument("--dem-res", type=int, default=65, help="Per-tile DEM grid resolution (default: 65)")
    args = ap.parse_args()
    compile_pbf_to_world(args.pbf, args.out, dem_res=args.dem_res)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
