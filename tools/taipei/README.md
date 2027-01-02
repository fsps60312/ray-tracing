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
| `ground_map.py` | Packs compact `RTG1` vector ground map (`taipei_ground.rtg`: DEM + parks + rivers + junction-pinned surface OSM roads, omitting bridges & lifted ramps) |
| `bridges.py` | Generates 9 real 3D Taipei bridges (incl. asymmetrical tilted crimson fishhook Dazhi Bridge + 22 fan stay cables) & `is_excluded_by_bridge()` |
| `materials.py` | Procedural zero-trademark facade, pixel-aligned `map_Ke` `*_emissive.png` window masks, weathered asphalt (`Coat`), sidewalk paver, granite curb, rooftop & river PNGs + MTL writer |
| `loaders.py` | OSM JSON (buildings/water/parks/roads/`tunnel=building_passage` ways), GeoJSON, MOI/NLSC 20m DTM, Mapzen Terrarium `z=12` PNG DEM & fallback |
| `landmarks.py` | 21 trademark-free skyline silhouettes (`HERO_BUILDERS` local-origin builders + `build_landmarks_obj`, deriving `LANDMARK_EXCLUSIONS` from SSOT `heroes/registry.py`) |
| `heroes/` | SSOT streamable hero building registry (`spec.py`, `registry.py`), authoring provenance & upgrade tracker (`provenance.py`), `RTH1` binary packer (`pack_rth.py`), per-hero `.obj`/`.rth`/`catalog.json` exporter (`export_heroes.py`), and CI validator (`validate.py`) |
| `brands.py` | Canonicalizes, deduplicates (`18 m`), analyzes (12-district, NN distance, co-location, MRT `≤300 m` affinity), and exports real OSM Taipei chained-brand POIs (`assets/taipei/brand_locations.json`, `5,584` branches) |
| `prop_textures.py` | Generates shared `1024×1280` zero-dep procedural `assets/props/prop_atlas.png` with `_validate_atlas_layout()` overlap/bounds guard (28 square tiles + 14 wide fascia/doorplate tiles + 5 TTF mall tiles + 3 tall pylon tiles in `y=1024..1280`) |
| `prop_library.py` | Generates 108 zero-trademark 1 cm-precision reusable `.obj` units (`17,218` unique tris, incl. validated `PylonSignSpec` tall standalone pole signs `pylon_sign_retail_tall.obj`, `pylon_sign_corporate_tall.obj`, `pylon_sign_fuel_tall.obj`, mall crown/vertical/directory signs, wide brand-archetype fascias, curved chrome convex mirror dome, MRT exits, civic/commercial facades & 4 composite assemblies) under `assets/props/` |
| `building_overlap.py` | Connected-tree search resolver (spatial overlap graph + containment forest + bottom-up tree DP & branch-and-bound sibling MWIS + parity-staggered micro-separation safety net) eliminating OSM `building` + `building:part` + relation z-fighting |
| `cache.py` | Mtime/size SHA-256 atomic pickle cache (`TAIPEI_CACHE_DIR=/tmp/rt-taipei-cache`, `TAIPEI_NO_CACHE=1` bypass) auto-invalidating on data or parser edits |
| `concave_planes.py` | SSOT for concave building edge canonicalization (1:1 parity with C++ `clean_poly_xz`), 3-plane `ConcaveAttachmentPlane` math (`-depth` inner wall, `0` outer line, `[-depth, 0]` covered floor, skybridge dock anchor, bay/column snapping), `match_skybridge_docks()`, `match_building_passages()`, and unified Phase 2–4 `compute_city_concave_map()` (`Colonnade2F`, `SkybridgeDoor`, `BalconyGrid`, `ThroughVoid` passages/dorm wind-holes, `Arcade1F`) |
| `road_topology.py` | SSOT for exact OSM shared-node road graph (`18,151` pinned junction nodes), Laplace elevated viaduct & `*_link` ramp height solver (`413` lifted ramps), and 3D vehicular tunnel extractor (`134` bores, `210` descending U-troughs, `456` portal DEM cutouts) |
| `road_network.py` | Extracts city-wide merged surface OSM road graph (`2,695` intersections across 12 districts) using exact OSM node IDs & apron records for prop placement |
| `elevated_structures.py` | Generates compact parametric `elevated_structures.scene` (`sweep`, `pillar`, `station`, `terrain_cutout` directives for C++ `proc_mesh.cpp`): exact-node-solved expressways & `*_link` ramps, dual-track MRT viaducts + stations, Xinyi skywalks, river floodwalls, medians, 3D `15 cm` raised sidewalks, and 3D underground vehicular `tunnel_tube` + `underpass_trough` ramps |
| `street_config.json` | Version-controlled JSON v4 generic city-wide Taiwanese streetscape rules (ZERO `focus_intersections` / ZERO hardcoded prop coordinates) + `camera_hint_seeds` & riverside promenades |
| `street_detail.py` | 100% generic city-wide TLAS/BLAS `instance` populator using `O(1)` spatial hashes grounded directly on the DEM across all 12 districts |
| `fetch_open_data.py` | Parallel mirror-locked Overpass API (`--elevated-only`, `--roads-only`, `--underpasses-only`, `--brands-only`, `--mode full`) + 8-thread Mapzen Terrarium `z=12` DEM downloader into `data/taipei/` (gitignored) |
| `qa_render_audit.py` | Close-up visual QA audit renderer (`--phase props|city|all`) outputting sign front/back lineups, transit prop galleries, top-down road markings, vehicle directions & transit live shots into `build/taipei/qa_audit/` |
| `find_verify_views.py` | Deterministic unobstructed in-city viewpoint locator generating `assets/scenes/taipei_verify_views.json` (92 views covering all 85 placed prop OBJ types incl. both road-name sign close-ups, 11 brand archetypes, underground parking, church facade & Taipei green doorplate + 11 MOTC road-marking views) & `--gallery-md` Markdown tables |
| `addresses.py` | Parses official Taipei doorplates (OGDL v1.0, `1,159,286` rows) + Chinese/Arabic floor counts (`parse_floor_info`, `load_building_calibration_priors`) for `build_city.py` height/type calibration and packs `assets/taipei/taipei_places.bin` (`RTPL` v1, `1.76 MB`, `69,431` records) |
| `build_city.py` | Parallel modular builder (`--profile showcase\|full`) calibrating missing/low OSM building heights, types, roofs & civic roles from doorplates + OSM brands/churches/parkings and generating `taipei_ground.rtg`, `elevated_structures.scene`, `street_instances.scene`, parametric `terrain_dem` directive & 12 compact `districts/*.scene` building blueprints |
| `gen_wenhu_script.py` | Chains all 26 real OSM Wenhu Line `u_guideway` sweeps (`BR01 Taipei Zoo → BR24 Nangang Exhibition Center`, `24.62 km`) with tunnel surface alignment, 3D station/terrain/building clearance audit (`0` collisions), and curvature `speed_scale` into `assets/scenes/taipei_wenhu_line.json` |
| `gen_fpv_tour.py` | Builds the downtown Taipei street-level FPV loop (`1.45 km`: Ren'ai Rd Sec. 4 → Shifu Rd → Xinyi Rd Sec. 5 → Songzhi Rd) from real OSM centerlines with circular corner fillets, building/prop/pier clearance audit (`0` hits), and curvature `speed_scale` into `assets/scenes/taipei_fpv_tour.json` |
| `build_road_labels.py` | Extracts compact spatially-deduplicated bilingual road & bridge label anchors (`assets/taipei/road_labels.json`) from cached OSM roads for Web & C++ navigation overlays |

## Usage
```bash
make taipei-fetch     # Download OSM data for all 12 districts -> data/taipei/osm/
make taipei-showcase  # Build compact showcase RTB -> assets/taipei/taipei_city.rtb (--tri-budget 550000)
make taipei-full      # Build full city RTP1 blueprint -> build/taipei/taipei_city.rtp (12.81 MB)
```
