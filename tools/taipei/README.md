# `tools/taipei/`

Zero-dependency Python 3 (stdlib-only) open-data pipeline for constructing a modular 3D model of **all 12 districts of Taipei City**.

See [docs/DATA_LICENSES.md](../../docs/DATA_LICENSES.md) for ODbL v1.0 / OGDL v1.0 attribution and prohibited data sources (no Google Maps/Earth 3D Tiles, no restricted 5m/1m LiDAR DEM).

## Coordinate System
* **Origin:** Taipei Main Station (`25.0478° N, 121.5170° E`)
* **Scale:** `1.0` world unit = `100.0` meters
* **Axes:** `+X` East, `+Y` Up, `-Z` North
* **Projections:** Exact WGS84 (`EPSG:4326`) ↔ TWD97 / TM2 (`EPSG:3826`, GRS80) ↔ local world units.

## Modules
| File | Responsibility |
| :--- | :--- |
| `coords.py` | WGS84 ↔ TWD97/TM2 ↔ local world coordinate math |
| `districts.py` | All 12 Taipei City district definitions & bboxes |
| `geometry.py` | Pure-Python ear-clipping triangulator, prism/crown extruder, minimum-area OBB simplifier, vertex/UV-deduped quad OBJ writer |
| `ground_map.py` | Packs compact `RTG1` vector ground map (`taipei_ground.rtg`: DEM + parks + rivers + simplified detailed OSM roads) |
| `bridges.py` | Generates 9 real 3D Taipei bridges (incl. asymmetrical tilted crimson fishhook Dazhi Bridge + 22 fan stay cables) & `is_excluded_by_bridge()` |
| `materials.py` | Procedural zero-trademark facade, weathered asphalt (`Coat`), sidewalk paver, granite curb, rooftop & river PNGs + MTL writer (incl. `taipei_window_lit`, `taipei_landmark_glow`, `taipei_landmark_beacon`) |
| `loaders.py` | OSM JSON (buildings/water/parks/roads), GeoJSON, MOI/NLSC 20m DTM, Mapzen Terrarium `z=12` PNG DEM & fallback |
| `landmarks.py` | 15 trademark-free skyline silhouettes (Taipei 101 uplights/beacon, folded Nan Shan Plaza, Taipei Sky Tower, Fubon A25, Cathay Landmark, tiered Grand Hotel, Dome, CKS, etc.) with pure-data `taipei_window_lit` strips |
| `prop_library.py` | Generates 34 zero-trademark 1 cm-precision reusable `.obj` units & sub-units under `assets/props/` (signals, lamps, bus shelter, vehicles, *qilou* arcades, framed vertical signs, AC units, balconies, overhead gantry, MRT canopy, YouBike 2.0, 18-tuft organic trees, water tank) |
| `street_config.json` | Version-controlled JSON configuration for intersection dimensions, pedestrian camera, lamps, trees, shelters, vehicles, overhead gantry, MRT entrance, signs, scooters, water tanks, and Dazhi promenade |
| `street_detail.py` | Emits Xinyi & Keelung site roadway slabs + floodwall berm (`street_detail.obj`) + modular prop instances & hero-zone facade relief (`street_instances.scene`) from `street_config.json` |
| `fetch_open_data.py` | Polite Overpass API + Mapzen Terrarium `z=12` DEM downloader into `data/taipei/` (gitignored) |
| `build_city.py` | Parallel modular builder (`--profile showcase\|full`) with smooth-normal rippled rivers, tall-building lit windows, bridge exclusion & deterministic urban basin infill |

## Usage
```bash
make taipei-fetch     # Download OSM data for all 12 districts -> data/taipei/osm/
make taipei-showcase  # Build compact showcase -> assets/taipei/ & assets/scenes/taipei_city.scene
make taipei-full      # Build uncapped full city -> build/taipei/
```
