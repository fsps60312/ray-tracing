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
| `geometry.py` | Pure-Python ear-clipping triangulator, prism/roof extruder, OBJ writer |
| `materials.py` | Procedural zero-trademark facade/terrain PNG generator & MTL writer |
| `loaders.py` | OSM Overpass JSON, GeoJSON (`data.taipei`/`data.gov.tw`), MOI/NLSC 20m DTM & basin fallback |
| `landmarks.py` | Trademark-free skyline silhouettes (Taipei 101, Dome, CKS, Grand Hotel, etc.) |
| `fetch_open_data.py` | Polite Overpass API downloader into `data/taipei/osm/` (gitignored) |
| `build_city.py` | Parallel modular builder (`--profile showcase\|full`) |

## Usage
```bash
make taipei-fetch     # Download OSM data for all 12 districts -> data/taipei/osm/
make taipei-showcase  # Build compact showcase -> assets/taipei/ & assets/scenes/taipei_city.scene
make taipei-full      # Build uncapped full city -> build/taipei/
```
