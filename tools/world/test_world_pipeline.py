#!/usr/bin/env python3
"""End-to-end programmatic + optional visual verification for tools/world/ (Phase 4).

Why: Proves TWD97/WGS84 parity, lossless stdlib .osm.pbf protobuf round-trip, 4-tile seam
     compilation into RTW1/RTT1, and optional C++ render_cli visual seam inspection without
     requiring the 200 MB whole-Taiwan OSM download.
Depends on: Python stdlib + tools/world/* (+ optional build/render_cli for --render-verify).
Used by: Makefile (`make check`), developer verification.
"""

from __future__ import annotations

import argparse
import math
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent.parent))

from tools.png_util import write_png_rgb
from tools.ppm_to_png import _read_ppm_p6
from tools.world.compile_pbf_tiles import compile_pbf_to_world
from tools.world.geo_twd97 import (
    TILE_HALF_WORLD,
    TILE_SIZE_WORLD,
    tile_local_to_wgs84,
    wgs84_to_tile_local,
    wgs84_to_world_xz,
)
from tools.world.osm_pbf import iter_pbf_elements, write_pbf
from tools.world.pack_world import (
    FMT_RTT_HEADER,
    FMT_RTW_HEADER,
    clip_polyline_to_box,
)


def _world_xz_to_latlon(wx: float, wz: float) -> tuple[float, float]:
    tx = math.floor((wx + TILE_HALF_WORLD) / TILE_SIZE_WORLD)
    tz = math.floor((wz + TILE_HALF_WORLD) / TILE_SIZE_WORLD)
    return tile_local_to_wgs84(tx, tz, wx - tx * TILE_SIZE_WORLD, wz - tz * TILE_SIZE_WORLD)


def _ppm_to_png(ppm_path: Path, png_path: Path) -> tuple[int, int, float]:
    """Converts P6 PPM -> PNG via SSOT tools/ppm_to_png + tools/png_util and returns (w, h, mean_luma)."""
    w, h, rgb = _read_ppm_p6(ppm_path)
    write_png_rgb(png_path, w, h, rgb)
    luma_sum = 0.0
    for i in range(0, len(rgb), 3):
        luma_sum += 0.2126 * rgb[i] + 0.7152 * rgb[i + 1] + 0.0722 * rgb[i + 2]
    return w, h, luma_sum / (w * h * 255.0)


def build_four_tile_seam_pbf(pbf_path: Path) -> None:
    """Synthesizes a realistic 4-tile-corner .osm.pbf mini-district centered on seam (x=+10, z=+10)."""
    nodes: list[tuple[int, float, float, dict[str, str]]] = []
    ways: list[tuple[int, list[int], dict[str, str]]] = []
    next_nid = 1
    next_wid = 1

    def add_node(wx: float, wz: float, tags: dict[str, str] | None = None) -> int:
        nonlocal next_nid
        lat, lon = _world_xz_to_latlon(wx, wz)
        nid = next_nid
        next_nid += 1
        nodes.append((nid, lat, lon, tags or {}))
        return nid

    def add_poly_way(pts: list[tuple[float, float]], tags: dict[str, str]) -> None:
        nonlocal next_wid
        refs = [add_node(x, z) for x, z in pts]
        refs.append(refs[0])
        ways.append((next_wid, refs, tags))
        next_wid += 1

    def add_line_way(pts: list[tuple[float, float]], tags: dict[str, str]) -> None:
        nonlocal next_wid
        refs = [add_node(x, z) for x, z in pts]
        ways.append((next_wid, refs, tags))
        next_wid += 1

    # Primary 4-lane E-W boulevard crossing the tx=0 | tx=1 seam at x=10.0, right along z=10.0
    add_line_way(
        [(5.0, 10.0), (10.0, 10.0), (15.0, 10.0)],
        {"highway": "primary", "lanes": "4", "width": "16", "name": "Zhongxiao E Rd"},
    )
    # Secondary 4-lane N-S avenue crossing the tz=0 | tz=1 seam at z=10.0, right along x=10.0
    add_line_way(
        [(10.0, 5.0), (10.0, 10.0), (10.0, 15.0)],
        {"highway": "secondary", "lanes": "4", "width": "14", "name": "Dunhua S Rd"},
    )
    # Parallel residential streets in all 4 quadrants
    add_line_way([(6.5, 8.6), (13.5, 8.6)], {"highway": "residential", "name": "Lane 86"})
    add_line_way([(6.5, 11.4), (13.5, 11.4)], {"highway": "residential", "name": "Lane 114"})

    # Riverside park & river corridor along east edge crossing tz=0 | tz=1 seam
    add_line_way([(12.8, 6.0), (13.0, 10.0), (12.8, 14.0)], {"waterway": "river", "width": "40"})
    add_poly_way([(7.4, 10.35), (9.55, 10.35), (9.55, 11.2), (7.4, 11.2)], {"leisure": "park"})

    # 16 buildings distributed across ALL FOUR tiles ((0,0), (1,0), (0,1), (1,1)) around the corner (10, 10)
    bldg_specs = [
        # Tile (0,0) NW quadrant
        (8.9, 9.2, 0.35, 0.28, "34", "commercial", "NW Plaza Tower"),
        (8.1, 9.2, 0.30, 0.25, "18", "apartments", "NW Residence A"),
        (9.3, 8.1, 0.26, 0.26, "24", "office", "NW Office B"),
        (8.3, 8.1, 0.28, 0.22, "14", "residential", "NW Apt C"),
        # Tile (1,0) NE quadrant
        (11.1, 9.2, 0.38, 0.30, "46", "office", "NE Glass Tower"),
        (11.9, 9.2, 0.28, 0.24, "20", "apartments", "NE Residence D"),
        (10.7, 8.1, 0.30, 0.24, "16", "residential", "NE Apt E"),
        (11.6, 8.1, 0.26, 0.24, "28", "commercial", "NE Commerce F"),
        # Tile (0,1) SW quadrant
        (9.2, 10.7, 0.25, 0.22, "15", "residential", "SW Corner G"),
        (8.8, 11.9, 0.34, 0.28, "30", "commercial", "SW Mall H"),
        (9.5, 11.9, 0.24, 0.24, "22", "apartments", "SW Apt I"),
        (7.8, 11.9, 0.28, 0.24, "12", "house", "SW House J"),
        # Tile (1,1) SE quadrant
        (11.0, 10.8, 0.36, 0.32, "42", "office", "SE Landmark Tower"),
        (11.9, 10.8, 0.28, 0.26, "18", "apartments", "SE Apt K"),
        (10.8, 11.9, 0.32, 0.26, "26", "commercial", "SE Center L"),
        (11.7, 11.9, 0.26, 0.22, "14", "residential", "SE Apt M"),
    ]
    for cx, cz, hx, hz, h_m, btype, name in bldg_specs:
        poly = [(cx - hx, cz - hz), (cx + hx, cz - hz), (cx + hx, cz + hz), (cx - hx, cz + hz)]
        tags = {
            "building": btype,
            "height": h_m,
            "name": name,
            "addr:street": "Zhongxiao E Rd",
            "addr:housenumber": str(next_wid),
        }
        if btype == "house":
            tags["roof:shape"] = "pyramidal"
        add_poly_way(poly, tags)

    # Also add a POI node + a Relation to verify full PBF reader/writer coverage
    poi_id = add_node(9.8, 9.8, {"name": "Seam Corner Station", "addr:street": "Zhongxiao E Rd", "addr:housenumber": "100"})
    rels = [(1, [(0, poi_id, "stop"), (1, 1, "outer")], {"type": "route", "name": "Test Bus"})]
    write_pbf(pbf_path, nodes, ways, rels, compress=True)


def run_tests(render_verify_dir: Path | None = None) -> None:
    # 1. TWD97 <-> WGS84 <-> TileCoord round-trip across all of Taiwan
    for label, lat, lon in (
        ("Taipei Main", 25.04780, 121.51700),
        ("Taipei 101", 25.03397, 121.56447),
        ("Kaohsiung 85", 22.61157, 120.30026),
        ("Kenting", 21.90220, 120.85200),
    ):
        tx, tz, lx, lz = wgs84_to_tile_local(lat, lon)
        assert -TILE_HALF_WORLD - 1e-6 <= lx <= TILE_HALF_WORLD + 1e-6
        assert -TILE_HALF_WORLD - 1e-6 <= lz <= TILE_HALF_WORLD + 1e-6
        lat2, lon2 = tile_local_to_wgs84(tx, tz, lx, lz)
        assert abs(lat2 - lat) < 1e-5 and abs(lon2 - lon) < 1e-5, f"{label} round-trip drift"
    wx0, wz0 = wgs84_to_world_xz(25.04780, 121.51700)
    assert math.hypot(wx0, wz0) < 1e-6

    # 2. Liang-Barsky tile-boundary clipper check
    runs = clip_polyline_to_box([(-15.0, 2.0), (15.0, 2.0)], -10.0, 10.0)
    assert len(runs) == 1 and abs(runs[0][0][0] - (-10.0)) < 1e-6 and abs(runs[0][-1][0] - 10.0) < 1e-6

    # 3. Real .osm.pbf write + stream-read round-trip + 4-tile RTW1/RTT1 compilation
    tmp = Path(tempfile.mkdtemp(prefix="rt_world_test_"))
    try:
        pbf_path = tmp / "seam_city.osm.pbf"
        build_four_tile_seam_pbf(pbf_path)

        n_nodes = n_ways = n_rels = 0
        for elem in iter_pbf_elements(pbf_path):
            if elem[0] == "node":
                n_nodes += 1
            elif elem[0] == "way":
                n_ways += 1
            elif elem[0] == "relation":
                n_rels += 1
        assert n_nodes >= 70 and n_ways == 22 and n_rels == 1, f"Unexpected PBF counts: {n_nodes}/{n_ways}/{n_rels}"

        out_world = tmp / "world"
        # Smooth gently sloped terrain continuous across all 4 tiles
        dem_fn = lambda gx, gz: 12.0 + 0.35 * gx + 0.25 * gz
        stats = compile_pbf_to_world(pbf_path, out_world, dem_fn_m=dem_fn, dem_res=33, verbose=False)
        assert stats["tiles"] == 4, f"Expected 4 tiles, got {stats['tiles']}"
        assert stats["buildings"] == 16, f"Expected 16 buildings, got {stats['buildings']}"
        assert stats["roads"] == 4, f"Expected 4 roads, got {stats['roads']}"

        rtw_bytes = (out_world / "world.rtw").read_bytes()
        magic, ver, _, tsz, tcnt = struct.unpack_from("<4sIIfI", rtw_bytes, 0)
        assert magic == b"RTW1" and ver == 1 and abs(tsz - 20.0) < 1e-5 and tcnt == 4

        for tx, tz in ((0, 0), (1, 0), (0, 1), (1, 1)):
            tpath = out_world / "tiles" / f"{tx}_{tz}.rtt"
            assert tpath.exists(), f"Missing {tpath}"
            tmagic, tver, _, rtx, rtz, ccnt = struct.unpack_from("<4sIIiiI", tpath.read_bytes(), 0)
            assert tmagic == b"RTT1" and tver == 1 and (rtx, rtz) == (tx, tz) and ccnt >= 3

        print(
            f"[test_world] OK pbf(nodes={n_nodes},ways={n_ways},rels={n_rels}) -> "
            f"4 RTT1 tiles + RTW1 ({stats['rtw_bytes']} B) in {stats['total_s']}s"
        )

        # 4. Optional headless visual verification via build/render_cli
        if render_verify_dir is not None:
            repo_root = Path(__file__).resolve().parent.parent.parent
            cli = repo_root / "build" / "render_cli"
            assert cli.exists(), f"Missing {cli} (run `make render-cli` first)"
            render_verify_dir.mkdir(parents=True, exist_ok=True)
            views = [
                # View A: Elevated 3/4 view looking directly at the 4-tile corner (10.0, 0.25, 10.0)
                ("pbf_seam_4tile_aerial", "10.0,0.22,10.0,0.68,0.48,4.6,45"),
                # View B: Street-level view straight along 4-lane Zhongxiao E Rd across tx=0|tx=1 seam
                ("pbf_seam_road_street", "10.0,0.24,10.0,1.57,0.16,2.1,48"),
            ]
            for name, cam in views:
                cmd = [
                    str(cli),
                    "--file", str(out_world / "world.rtw"),
                    "--out-dir", str(render_verify_dir),
                    "--out-name", name,
                    "--cam", cam,
                    "--width", "640",
                    "--height", "360",
                    "--spp", "32",
                    "--bounces", "4",
                    "--ground-res", "2048",
                ]
                res = subprocess.run(cmd, cwd=repo_root, capture_output=True, text=True, check=True)
                ppm = render_verify_dir / f"{name}.ppm"
                png = render_verify_dir / f"{name}.png"
                w, h, luma = _ppm_to_png(ppm, png)
                ppm.unlink(missing_ok=True)
                assert 0.08 < luma < 0.92, f"Abnormal rendered luminance {luma:.3f} for {name}"
                print(f"[test_world] Visual render OK: {png} ({w}x{h}, mean_luma={luma:.3f})")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main() -> int:
    ap = argparse.ArgumentParser(description="Verify tools/world/ PBF -> RTW1/RTT1 pipeline.")
    ap.add_argument("--render-verify", type=Path, default=None, help="Directory to render visual seam PNGs via build/render_cli")
    args = ap.parse_args()
    run_tests(args.render_verify)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
