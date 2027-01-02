# `tools/world/`

Zero-dependency Python stdlib pipeline for compiling large-world tiled scenes (`RTW1` manifest + `2 km` `RTT1` tiles) from OpenStreetMap `.osm.pbf` extracts or existing `RTP1` blueprints (Phase 4 of [`docs/LARGE_WORLD_ARCHITECTURE.md`](../../docs/LARGE_WORLD_ARCHITECTURE.md)).

## Files
- `geo_twd97.py` — SSOT WGS84 ↔ TWD97/TM2 (`EPSG:3826`) ↔ `TileCoord(tx, tz) + local [-10, +10)` projection matching `src/math/world_pos.h` and `src/ui/nav_overlay.cpp`.
- `osm_pbf.py` — Pure stdlib (`struct`, `zlib`) OpenStreetMap `.osm.pbf` protobuf reader & writer (`OSMHeader`, `OSMData`, `DenseNodes`, `Nodes`, `Ways`, `Relations`).
- `pack_world.py` — Wire-checked (`assert struct.calcsize`) binary packer for `RTW1` manifests, `RTT1` `2 km` tiles (`BLUE`, `RTG1`, `RTPL`, `RDNM` chunks), Liang-Barsky tile-boundary clipping, and shared-border DEM baking.
- `compile_pbf_tiles.py` — Streaming 2-pass `.osm.pbf` → `RTW1` + `2 km` `RTT1` tile compiler CLI (`O(tile)` RAM).
- `test_world_pipeline.py` — Deterministic end-to-end verification test (TWD97 parity, `.osm.pbf` protobuf round-trip, 4-tile seam compilation, and optional `render_cli` visual verification).

## Invariants
- Strictly Python standard library only (enforced by `tools/check_docs.py`).
- Binary header wire sizes (`RtwHeader=64`, `RtwDefaults=72`, `RtwTileEntry=24`, `RttHeader=48`, `RttChunkHdr=12`, `RtpBlueprintCounts=32`, `RtgHeader=64`) must stay 1:1 with `src/io/world_tile.h`, `src/io/rtp_loader.h`, and `src/io/ground_gen.h`.
