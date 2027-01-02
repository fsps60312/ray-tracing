# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.51.4] - 2027-01-02

### Fixed
- **Windows C++ finger-lift detection (`src/platform/platform_win32.cpp`, `src/platform/touch_gesture.h`, `tests/test_cpu_tracer.cpp`):** Handled all `PT_TOUCH` `WM_POINTERDOWN`/`WM_POINTERUPDATE`/`WM_POINTERUP`/`WM_POINTERLEAVE`/`WM_POINTERCAPTURECHANGED` events directly (returning `0` instead of mixing `DefWindowProcA` legacy mouse/gesture promotion with `return 0`, which caused Windows to drop `WM_POINTERUP` and leave fingers permanently stuck in `TwoFingerTracker`), checked `POINTER_MESSAGE_FLAG_INCONTACT` (`0x0004`) on updates, and added `TwoFingerTracker::has_finger()` + boolean `on_up()` so pointer lifts are always tracked even if `GetPointerType` fails during pointer teardown.
- **Web single-tap building/road highlighting (`web/src/controls.js`):** Invoked `rtPickRoadAtClientPos(e.clientX, e.clientY)` on single touch tap (`pointerup` within `10 px` touch tap slop, when overlay is enabled and not a multi-touch gesture) and ignored touch-synthesized `pointerleave` events so the tapped object highlight and info card remain visible after finger lift.

## [0.51.3] - 2027-01-02

### Changed
- **FOV-matched 1-finger touch rotation & uniform free-fly 2-finger pan/pinch across Web & C++ Desktop (`src/scene/scene.{h,cpp}`, `src/platform/{touch_gesture.h,platform.h,platform_win32.cpp,platform_linux.cpp}`, `src/main.cpp`, `web/src/controls.js`, `tests/test_cpu_tracer.cpp`):**
  - Matched 1-finger touch rotation (`touch_look` / `touch_orbit` on C++ and `lookCameraAngles` / `orbitCameraAngles` on Web) 1:1 to screen-center pinhole projection (`rad_per_px = 2 * tan(fov / 2) / H`, with `1 / max(cos(pitch), 0.25)` horizontal compensation) and inverted C++ 1-finger touch rotation to match Web's natural grab-the-scene direction (Win32 `MI_WP_SIGNATURE` + `WM_POINTER*`, Linux XInput2 1-finger routing + `FocusOut` clear).
  - Eliminated uneven 2-finger movement sensitivity in free-fly (`Look`) mode: replaced hidden orbit-`distance` exponential scaling (and its `0.2`/`0.25` cliff & forward/back asymmetry) with linear, viewport-height-normalized `pan_screen` (`move_speed * 1.5 * rad_per_px`) and symmetric `dolly_free` (`(pinch_px / H) * move_speed * 2.0`), normalized Orbit-mode pan/pinch by `clientHeight`/`fb_height`, and removed the per-event `|d_dist| > 0.25` deadband that swallowed slow pinches on 120/240 Hz touchscreens.
  - Added 1F→2F pre-rotation reset & post-multi-touch suppression latch (`TwoFingerTracker::single_finger_suppressed()` / `consume_entered_multi()` in C++ and `touchHadMulti` / `touch1fSnap` in Web) so landing a 2nd finger undoes accidental initial 1-finger rotation and blocks further 1-finger rotation until all fingers leave the touchscreen (plus `lostpointercapture`/`blur` cleanup).
  - Extended unit test `#37` (`two_finger_touch_gestures`) to cover lossless sub-0.25 px high-Hz pinch accumulation, FOV/oblique-pitch 1-finger rotation parity, distance-invariant symmetric `dolly_free`, and the 1F→2F reset & suppression latch.

## [0.51.2] - 2027-01-02

### Added
- **Two-finger rotation speed dial across Web & C++ Desktop (`src/platform/touch_gesture.h`, `src/platform/{platform.h,platform_win32.cpp,platform_linux.cpp}`, `src/main.cpp`, `web/src/{controls.js,markup.html}`, `tests/test_cpu_tracer.cpp`):**
  - Added a pure C++23 SSOT `TwoFingerTracker` (`src/platform/touch_gesture.h`, `#ifdef __wasm__ #error` guarded) and matching Web touch tracker (`web/src/controls.js`) that detect two-finger twist rotation (clockwise = faster, counter-clockwise = slower) with a `0.22 rad (~12.6°)` dead-zone, `28 px` minimum finger separation, smooth excess-beyond-deadzone engagement, and `±π` seam wrapping (`exp(rot * 0.85)`, `90° ≈ 3.8×`).
  - While an official camera motion is playing, twisting adjusts `script_speed` without pausing or cancelling the motion (2-finger pan/pinch are skipped during playback so touch acts as a dedicated speed dial); during free-roam, twisting smoothly adjusts `move_speed`.
  - Added zero-dependency native multi-touch capture on Windows (`WM_POINTERDOWN`/`UPDATE`/`UP`/`CAPTURECHANGED` via dynamic `GetPointerType` in `user32.dll`, passing 1-finger touches through to native mouse emulation) and Linux (optional runtime `dlopen("libXi.so.6")` XInput2 `XI_TouchBegin`/`Update`/`End` with zero new link flags), plus desktop 2-finger pan and uniform per-pixel exponential pinch zoom (`exp(-dDist * 0.0055)`).
  - Added unit test `#37` (`two_finger_touch_gestures`) in `tests/test_cpu_tracer.cpp` covering dead-zone rejection, uniform pinch delta, `±π` seam crossing, smooth excess engagement, and reverse CCW twist.

## [0.51.1] - 2027-01-02

### Added
- **Adjustable official motion playback speed sharing free-roam speed controls (`src/main.cpp`, `src/scene/console_cmd.{h,cpp}`, `web/src/{app,controls,boot,camera_script,markup}.*`, `tests/test_cpu_tracer.cpp`):**
  - While an official camera motion or tour is playing on Desktop or Web, the existing free-roam speed controls (`[` / `]` ÷1.5 / ×1.5 with clean snap back to `1.00×`, `Shift` 2× hold boost, Web viewport `-`/`+`/preset HUD pill cycling `0.25×`–`4.0×`, and console `speed <val>`) adjust `script_speed` (`0.0625×`..`16.0×`, default `1.00×`) without pausing playback or altering free-roam `move_speed`.
  - Added a live `Motion Speed ([/])` slider & speed readout (`Script: <name> (1.50x)`) to the Desktop script panel, pruned the OS-intercepted 3-finger touch speed gesture on Windows (replaced cleanly by the viewport HUD `-`/`×`/`+` pill), and added unit test coverage in `tests/test_cpu_tracer.cpp` (`console_cmd`).

### Fixed
- **Uniform touchscreen two-finger pinch sensitivity (`web/src/controls.js`):** Replaced ratio-based pinch zoom (`prevPinchDist / dist`, whose `1/dist` derivative made zoom overly sensitive when fingers started close together and sluggish once spread far apart) with uniform per-pixel exponential zoom (`exp(-dDist * 0.0055)`).

## [0.51.0] - 2027-01-02

### Added
- **Large-World Tiled Streaming — Phase 4 Zero-Dep `.osm.pbf` Compiler & Visual Seam Verification (`tools/world/`, `tools/render_cli.cpp`, `src/io/world_tile.{h,cpp}`, `src/io/scene_loader.cpp`, `Makefile`):**
  - Added pure Python stdlib OpenStreetMap `.osm.pbf` protobuf reader & writer (`tools/world/osm_pbf.py`: `OSMHeader`, `OSMData`, `DenseNodes`, `Nodes`, `Ways`, `Relations`, raw & zlib `Blob`s), SSOT TWD97/TM2 ↔ `TileCoord` projector (`tools/world/geo_twd97.py`), wire-checked (`assert struct.calcsize`) `RTW1`/`RTT1`/`RTG1`/`RTPL`/`RDNM` packer with Liang-Barsky tile-boundary clipping (`tools/world/pack_world.py`), and 2-pass streaming `.osm.pbf` → `RTW1` + `2 km` `RTT1` tile compiler (`tools/world/compile_pbf_tiles.py`).
  - Added automated verification suite `tools/world/test_world_pipeline.py` wired into `make check` (`test-world` target) plus `--render-verify` headless visual seam checks via `build/render_cli` (reusing SSOT `tools/ppm_to_png.py` / `tools/png_util.py`).
  - Updated `tools/render_cli.cpp` to rebase `Scene::origin_tile`, stream active `5×5` tiles, and refresh multi-tile ground detail rings (`T2 → T1 → T0` at canonical `{2048, 1536, 1024}` resolutions for full `street_mode` crosswalk/lane parity across tile boundaries) after `--cam` overrides.

### Fixed
- Filtered degenerate zero-length boundary segments in `clip_polyline_to_box()` (`tools/world/pack_world.py`) caught during visual seam inspection of a 4-tile corner river crossing, and raised `update_world_ground_detail()` ring defaults from `1024` to `{2048, 1536, 1024}` (`src/io/world_tile.{h,cpp}`, `src/io/scene_loader.cpp`) so `T1` reaches `1.28 px/m` (`street_mode`) and renders full MOTC crosswalks/curbs across 4-tile intersections.

## [0.50.0] - 2027-01-02

### Added
- **Large-World Tiled Streaming Architecture — Phases 1–3 (`docs/LARGE_WORLD_ARCHITECTURE.md`, `src/math/world_pos.h`, `src/scene/obj_id.h`, `src/io/{bin_io,lru_cache}.h`, `src/io/world_tile.{h,cpp}`, `src/io/ground_gen.{h,cpp}`, `src/scene/scene.{h,cpp}`, `src/ui/nav_overlay.{h,cpp}`, `src/io/scene_loader.cpp`, `tests/test_cpu_tracer.cpp`):**
  - **Phase 1 — Floating-Origin `(int32_t, float32)` Coordinates:** Added strongly-typed `TileCoord` (`2 km` TWD97/TM2 grid) and `WorldPos` (`local ∈ [-10, +10)` = **55 bits of uniform precision**, `< 0.1 mm` across `±4.29 trillion km`, zero `double` shader/Wasm math, compile-time non-convertible to/from raw `Vec3`), `Scene::origin_tile` & `Scene::rebase_floating_origin()`, `OrbitCamera::world_target()`/`world_position()`, and exact integer-tile `world_pos_to_wgs84()`/`wgs84_to_world_pos()`.
  - **Phase 2 — `RTW1` Manifest, `RTT1` `2 km` Tiles, Per-Tile Cached BLAS & Instant TLAS:** Added SSOT `BinReader`/`BinWriter` (`bin_io.h`), `BoundedLruCache` (`lru_cache.h`, shared by `HeroStreamCache` & `WorldTileCache`), `obj_id.h` 23-bit bit-packing (`< 2^23` so `uint(mat_p.y + 0.5)` never rounds odd IDs up in GLSL/WGSL/C++; slots `1..25` for active `5×5` tiles, slot `30` for heroes), graded `5×5` active window planner (`<= 4` `Lod0`, rest `3×3` `Lod1`, outer `5×5` `Lod2`), strictly 1 cached BLAS/tile with `0`-BLAS-rebuild intra-tile TLAS refit, and pure-TLAS empty-root sentinel guard across CPU, GLSL, WGSL, and `raycast_primary`.
  - **Phase 3 — Unified Multi-Tile `RTG1` Stitching & Tiled Nav/HUD:** Added `RtgTileSlice`, `sample_rtg_tiles_dem_m()`, and `rasterize_rtg_decoded_multi()` (feeding `1..4` overlapping `2 km` tiles into one shared `pre_juncs` / `strip_owner` / `compute_road_lane_layout()` pass with `0.02/255` mean diff vs monolithic `RTG1` across tile seams), `NavGroundSampler::rtg_tiles`, `WorldTileCache` cross-tile road/place/OBB queries, `.rtw` scene loading in `load_scene_from_file()`, and unit tests `#34`–`#36`.

## [0.49.2] - 2027-01-02

### Changed
- **Largest-ring-first ground detail priority (`T2 → T1 → T0`) & idle multi-core batch rasterization (`src/scene/scene.{h,cpp}`, `src/scene/async_updater.{h,cpp}`, `src/io/ground_gen.{h,cpp}`, `src/main.cpp`, `tests/test_cpu_tracer.cpp`):**
  - Reordered `Scene::plan_ground_detail_update()` (via new SSOT `Scene::plan_ground_detail_updates()`) to prioritize the largest stale/missing ring first (`T2 2.2 km → T1 600 m → T0 150 m`) across both Desktop and Web/Wasm so fast camera flight or high-speed driving never starves `T2`/`T1` behind `T0` rebuilds or drops all ground details.
  - Added `AsyncSceneUpdater::submit_ground_detail_batch()` + optional `max_threads` budget in `rasterize_rtg_decoded()`: when `hardware_concurrency() >= 4` and `!adaptive_lod_busy()` (idle CPU cores available), multiple stale rings rasterize concurrently with RAII `JoinGuard` and stream into a `done_gd_` deque as each finishes; under busy/constrained CPUs or single-threaded Wasm, strictly prioritizes the largest stale ring first.

## [0.49.1] - 2027-01-02

### Fixed
- **Ground LOD lane-count & road marking parity across all ground detail tiers (`src/io/ground_gen.{h,cpp}`, `tests/test_cpu_tracer.cpp`):**
  - Added single-source-of-truth `rt::compute_road_lane_layout()` (`RoadLaneLayout`, `RoadCenterKind`) shared across all ground detail rings (T0 Fine `6.83 px/m`, T0 Draft `1.71 px/m`, T1 Fine `1.28 px/m`, T1 Draft `0.43 px/m`, T2 `0.23 px/m`, and Global) plus intersection solid approach lines & centered directional lane arrows (supporting 1/2/3/4-lane one-way and 2/4/6-lane two-way/median roads).
  - Lowered `med_street_mode` and `min_road_cls` thresholds to `0.90 px/m` so Ring T1 Fine (`1.28 px/m`) matches T0 in smooth Catmull-Rom curves, road classes, crosswalks, double-yellow/median centerlines, red curbs, and exact lane counts — eliminating the T0/T1 seam where 3-lane one-way roads snapped to 2 lanes and 4-/6-lane arterials collapsed to 2 lanes.
  - Faded all intra-direction dashed white lane dividers uniformly together below `2.2 px/lane` (and kept coarse `DoubleYellow` solid yellow rather than fake dashed), aligned T0 urban ground base tone (`136 -> 141`) with T1/T2, and added pixel-level unit test `#33` (`ground_lod_lane_parity`).

## [0.49.0] - 2027-01-02

### Added
- **On-Demand Hero Building Streaming (`docs/HERO_BUILDINGS.md`, `src/io/hero_loader.{h,cpp}`, `src/io/{proc_mesh,rtp_loader,scene_loader}.cpp`, `src/scene/{scene,async_updater}.{h,cpp}`, `src/ui/nav_overlay.cpp`, `src/main.cpp`, `src/wasm/wasm_api.cpp`, `web/src/{wasm_bridge,app,boot}.js`):**
  - Added compact quantized indexed **`RTH1` v1** binary hero format (`48 B` header, `16 B` vertices, `8/16 B` triangles, optional prebuilt local BLAS BVH, zlib payload) + thread-safe bounded LRU **`HeroStreamCache`** (`<= 16 MB` Wasm / `<= 48 MB` Desktop) compiled into both Desktop and `rt_core.wasm`.
  - Added backward-compatible **`RTP1` trailing `"HERO"` chunk** (`144 B` `RtpHeader` unchanged), `.scene` `hero` directive, resident LOD2 proxy fallback, `kHeroObjIdBase = 1000000u` instanced hover-picking parity (`Scene::raycast_primary()` + `get_blueprint_building_obb()`), and SSOT `plan_next_missing_hero()` streaming across Desktop (`AsyncSceneUpdater`) and standalone Web Preview (`wasmPollHeroStream()`, offline-safe in Blogspot `embed` mode).
- **C++23 Wavefront `.OBJ` Parser SSOT (`src/io/obj_parse.{h,cpp}`, `src/io/obj_loader.cpp`, `src/wasm/wasm_api.cpp`, `web/src/obj_loader.js`):**
  - Extracted pure, zero-filesystem `rt::parse_obj_text()` compiled into both Desktop (`obj_loader.cpp` delegates to it) and `rt_core.wasm` (`rt_obj_parse` + pointer/bbox/material exports), eliminating the duplicate JS `.obj` parser in `web/src/obj_loader.js`.
- **Pluggable SSOT Hero Registry, Provenance Catalog & Live 3D Viewer (`tools/taipei/heroes/`, `assets/taipei/heroes/`, `web/src/heroes.html` → `web/heroes.html`, `tools/build_web.py`, `tools/check_docs.py`):**
  - Consolidated duplicated `LANDMARK_EXCLUSIONS` (`landmarks.py`) and `HERO_LANDMARKS` (`addresses.py`) into one SSOT `HERO_REGISTRY` (all 21 Taipei landmarks), exported standalone local-origin `.obj` models (`151.8 KB`), quantized `.rth` streaming files (`48.6 KB`), and `assets/taipei/heroes/catalog.json` documenting implementation/update dates, git history, authoring method, ordered steps, quality tier, and upgrade notes (guarded automatically in `tools/check_docs.py`).
  - Added zero-CDN **`web/heroes.html`** interactive provenance catalog & live WebGL2 3D `.obj` viewer powered by the C++23 Wasm SSOT `rt_obj_parse` loader (with search/filter/sort by upgrade priority, texture/wireframe/normals toggles, local `.obj` drag-and-drop, and deep links into `web/index.html#cam=...`).
  - Added unit test `#32` (`hero_streaming`) in `tests/test_cpu_tracer.cpp` and Wasm test `#6` (`HEROES`) in `tools/test_wasm.mjs`.

## [0.48.2] - 2027-01-02

### Changed
- **4×–5× faster C++ adaptive LOD & BVH rebuilds while moving (`src/scene/bvh.cpp`, `src/scene/scene.{h,cpp}`, `src/io/{rtp_loader,scene_loader,proc_mesh}.cpp`, `src/scene/async_updater.{h,cpp}`, `src/main.cpp`, `tests/test_cpu_tracer.cpp`):**
  - Overhauled `rt::build_bvh()` with trivially-default-constructible 28 B `TriPrim` AABB-center binning (`make_unique_for_overwrite`, 10× less per-level memory bandwidth), single-pass 3-axis `SahBin[3][8]` (4 bins for leaves `<= 64`), fused 2-pointer partition with child bounds propagation, RAII-safe `ScopedPool` across parallel top-tree ping-pong (`>= 65,536` tris), dynamic work-stealing 256-node atomic slabs (exact `2^24 - 2` float32 node cap, zero pinned 2×N excess capacity), uninitialized parallel gather on Desktop, and zero-extra-copy in-place cycle permutation on Wasm (`build_bvh` at Street 1.22M tris: **`1,153 ms → 225 ms` (5.1× faster)**; total Street LOD: **`1,294 ms → 319 ms` (4.1× faster)**; Wasm `RTP load`: **`4,235 ms → ~3,000 ms`**, Wasm `lod`: **`1,924 ms → ~1,073 ms`**).
  - Cached immutable prop BLAS BVHs once via `Scene::prebuild_blas_bvhs()` in both `rtp_loader.cpp` and `scene_loader.cpp` (`~27 ms` saved per LOD pass) and fast-pathed `Scene::ground_rtg_decoded` inside `generate_proc_terrain_dem()` (eliminating redundant per-LOD `RTG1` zlib inflate).
  - Split `AsyncSceneUpdater` into two dedicated threads (`gd_worker_` + `lod_worker_`) with parallel `tri_geom`/`tri_shade` splitting, livelock-free `invalidate()` running-state tracking, faster desktop LOD settle debounce (`220 ms → 80 ms`) + long-flight moving LOD trigger, and `async_updater.invalidate()` before synchronous jumps; added unit test #31 (`bvh_parallel_async`).

## [0.48.1] - 2027-01-02

### Added
- **5th persistent read-only steward subagent (`practice-guardian`):** added Blueprint 5 in `.agents/skills/codebase-steward/SKILL.md` (and updated `AGENTS.md` & `.agents/skills/README.md`) to audit plans, diffs, and releases against all Standing Principles, Invariants, Environment Constraints, and Skill checklists out-of-band.
- **Compliance & parity fixes from `practice-guardian`:** added `src/scene/console_cmd.h` to `tools/check_docs.py` Wasm `#error` guard audit (`14` desktop-only headers), validated both standalone & Blogspot embed bundles in `tools/build_web.py`, awaited `rtPopulateOfficialSelectors()` before URL `?view=`/`?motion=` jumps in `web/src/boot.js`, shifted desktop `Official Angles & Motions` panel below `draw_nav_overlay()` when Nav Overlay (`O`) is active, and cleared active angle/motion highlights on `N`/`R`/console `reset`.

## [0.48.0] - 2027-01-02

### Added
- **Official Camera Angles & Motions jump pickers across Web Preview & C++ Desktop UI (`assets/scenes/official_motions.json`, `tools/build_web.py`, `web/src/{markup.html,styles.css,app.js,camera_script.js,controls.js,obj_loader.js,boot.js}`, `src/scene/{camera_script,console_cmd}.{h,cpp}`, `src/ui/ui.{h,cpp}`, `src/main.cpp`, `tests/test_cpu_tracer.cpp`):**
  - **SSOT catalog & build-time guard:** added `assets/scenes/official_motions.json` listing all 5 official motion scripts (`taipei_tour`, `taipei_fpv_tour`, `taipei_wenhu_line`, `taipei_elevated_route`, `showcase_tour`), validated alongside `assets/scenes/taipei_views.json` (`45` official angles) in `tools/build_web.py` (duplicate ID, `camera.mode`, preset, missing-file, and path-traversal checks; empty motion manifest in offline Blogspot `embed` mode).
  - **Web Preview UI:** added native touchscreen- & desktop-friendly **Official Angle** dropdown (`<optgroup>`s for Official Taipei Angles, Built-in Scenes, and 92-view Verification Catalog) with `‹`/`›` stepper buttons, **Official Motion** dropdown (`Built-in Orbit Tour` + all 5 official motion scripts) with `▶` play/replay button, `?motion=<id>` / `#motion=<id>` shareable URL support, `view <id>` / `views` / `motion <id>` / `motions` console commands, Blogspot embed chip hiding (`data-rt-standalone="1"`), and safe async Taipei load queueing (`pendingReplayScript` cleanup with zero Wasm handle leaks).
  - **C++ Desktop UI:** added `#ifndef __wasm__` `OfficialCameraView` & `OfficialCameraMotion` JSON loaders reusing `camera_script.cpp`'s zero-dep `JsonParser` (0 bytes Wasm overhead), `ui_button_pair()` in `src/ui/ui.{h,cpp}`, a collapsible top-right **Official Angles & Motions** panel in `src/main.cpp` (paged 1-click jump across all 45 official angles + 1-click launch for all 5 official motions with automatic Taipei/preset scene switching and non-overlapping command bar layout), `view` / `views` / `motion` / `motions` & bare view-ID commands in `console_cmd.cpp`, and unit test #30 (`official_catalog`) with positive and negative parser/command assertions.

## [0.47.0] - 2027-01-02

### Added
- **Exact OSM shared-node road topology & smooth elevated ramp solver (`tools/taipei/{road_topology,loaders,ground_map,road_network,elevated_structures}.py`, `src/io/ground_gen.cpp`):**
  - Preserved exact OSM `osm_id`, `node_ids`, `is_link`, `tunnel_kind`, and `name` on all `20,004` highway ways in `tools/taipei/loaders.py` (`oneway=-1` reverses `pts_xz` & `node_ids` in lockstep).
  - Created SSOT `tools/taipei/road_topology.py` (`RoadTopologyGraph`, `simplify_dp_pinned()`, `find_lifted_ramp_indices()`, `solve_elevated_way_plans()`, `extract_vehicular_tunnel_plans()`):
    - Pinned **`18,151`** shared OSM surface junction nodes during `RTG1` simplification so side streets and ramps never drift off mainlines, and omitted elevated bridges/viaducts and lifted ramps from flat `RTG1` ground paint (`taipei_ground.rtg` `606 KB → 580 KB`).
    - Upgraded `road_network.py` to group intersections by exact OSM node ID (merging dual-carriageway boxes only when graph-connected) and tightened `ground_gen.cpp` junction bucketing (`5 m → 1.2 m`) & merge radii (`34 m → 22 m` arterial / `10 m` minor).
    - Replaced `touches_surface()` `36×36 m` spatial heuristics in `elevated_structures.py` with Laplace-solved per-node deck heights across **`2,083`** elevated structures including **`413`** newly lifted `layer=0` `*_link` ramps (eliminating fake viaduct dives, floating ramp ends, and `6.5 m` layer cliffs).
- **Real 3D driveable underground vehicular tunnels & 2D DEM portal cutouts (`src/io/{proc_mesh.h,proc_mesh.cpp,scene_loader.cpp,rtp_loader.cpp}`, `tools/taipei/{road_topology,elevated_structures,build_city,street_detail}.py`, `tests/test_cpu_tracer.cpp`):**
  - Added `ProcSweepDesc::Profile::TunnelTube` (asphalt deck, tiled walls, ceiling, raised emergency walkways, warm emissive overhead LED strips, outward-facing portal headwalls) and `UnderpassTrough` (open-top descending concrete U-ramps with watertight coping), plus `parse_sweep_profile()` SSOT parser and LOD gating (`TunnelTube <= max(2.0, 3.5*q)`, `UnderpassTrough <= 16.0*q`).
  - Added exact 2D OBB DEM quad clipping (`TerrainCutoutDesc`, 4-band exterior polygon splitting with bilinear corner-height interpolation to prevent T-junction cracks) inside `generate_proc_terrain_dem()` and backward-compatible trailing `"TCUT"` chunk (`14.3 KB` raw, `456` cutouts `<= 512` cap) alongside `"CONC"` in `RTP1` (keeping `RtpHeader == 144 B` & `DiskSweepHdr == 60 B` unchanged).
  - Extracted all **`134`** real Taipei vehicular tunnel bores (`29` hillside bores incl. Fude/Xiangshan/Muzha/Nangang/Wenshan + `105` flat-basin vehicular underpasses incl. Keelung Rd/Zhongxiao W./Songjiang-Minsheng/Gongguan/Xinhai, `208` U-troughs, `456` portal cutouts), added `_SHARED_TUNNEL_CLEAR_GRID` building foundation ceiling clearance (preventing `-16 m` basement skirts from punching through tunnel roofs), and excluded tunnel portal cutouts from raised medians, 3D sidewalks, and street props/taxis.
  - Added unit test #29 (`tunnels`) verifying DEM cutout pass-through, depressed trough floor, interior tunnel floor & overhead emissive light strip, `RTP1` `"TCUT"` round-trip, and distant LOD culling.
  - Rebuilt `assets/taipei/taipei_city.rtp` (**`15.45 MiB`**, `CONC=558.1 KB`, `TCUT=14.3 KB`, `test_wasm.mjs` `peakMem=726.6 MB`) and added 4 visually verified official gallery renders in `docs/GALLERY.md` & `assets/scenes/taipei_views.json` (`140` replayable views).

## [0.46.1] - 2027-01-02

### Fixed
- **Clipboard paste in Command Console (C++ Desktop & Web Preview):**
  - **C++ Desktop (`src/platform/platform.{h,_win32.cpp,_linux.cpp}`, `src/main.cpp`):** added `Key::Ctrl`, `Key::Insert`, and zero-dep `platform_get_clipboard_text()` (Win32 `CF_UNICODETEXT`/`CF_TEXT` via `OpenClipboard`, Linux X11 `CLIPBOARD` `UTF8_STRING`/`XA_STRING` selection). Wired `Ctrl+V`, `Shift+Insert`, and a `Paste Cmd (Ctrl+V)` panel button into the desktop command console, raised `cmd_buf` capacity (`256 → 512` chars) for long gallery `--cam` lines, and guarded `V`/`G` shortcuts against `Ctrl` chords.
  - **Web Preview (`web/src/controls.js`):** fixed `isInsideCmdBar()` Text-node (`nodeType === 3`) bug where `selectstart` called `preventDefault()` during mobile long-press paste, ignored `Ctrl`/`Meta`/`Alt` key chords on `root` hotkeys so `Ctrl+V` no longer triggers `toggleDriveMode()`, added a `window` `paste` fallback when the command bar is open (capturing `Ctrl+V`/`⌘V` even when focus is on a button/chip), added `document.execCommand("paste")` fallback on the `Paste` button for non-HTTPS/`file://`/Firefox/iOS contexts, and normalized multi-line pastes cleanly.

## [0.46.0] - 2027-01-02

### Added
- **Concave Buildings Phases 1.5–4 city-wide across all 12 Taipei districts (`docs/CONCAVE_BUILDINGS.md`, `src/io/proc_building_concave.{h,cpp}`, `tools/taipei/{concave_planes,loaders,elevated_structures,build_city,street_detail}.py`):**
  - **Modularized C++ LOD0 concave engine (`src/io/proc_building_concave.{h,cpp}`):** extracted concave primitives out of `proc_mesh.cpp`, added `ConcaveLodMask` distance tiers (`1.6 * q` for courtyards/colonnades/portals/voids, `1.2 * q` for `BalconyGrid`), reusable per-worker `ConcaveScratch` buffers, exact carved-grid triangle estimation, and solid concrete spandrel UVs (`v ∈ [0.005, 0.035]`) on arcade/colonnade columns and soffits.
  - **Phase 1.5 (`AtriumHole` courtyards):** exempted courtyard/recess/void buildings from OBB simplification (`182` Taipei buildings, `262` inner rings; `296` total holes with rim).
  - **Phase 2 (`Colonnade2F` & flush `SkybridgeDoor` docking):** shared `tools/taipei/concave_planes.py` (`ConcaveAttachmentPlane` 3-plane SSOT + `canonicalize_building_poly_xz()` 1:1 with C++ `clean_poly_xz`), Xinyi/mall 2F open-air colonnades (`41`), and flush overpass docking (`107` doors, `115` skybridge endpoints docked without embedded end pillars or freestanding stair towers).
  - **Phase 3 (`BalconyGrid`, OSM `tunnel=building_passage`, & dorm `ThroughVoid` wind-holes):** added `load_osm_building_passages()` (`layer >= 0`) and unified `compute_city_concave_map()` under locked Balanced budgets (`CONC <= 1,000 KB` raw): `11,925` residential `BalconyGrid` loggia edges (`6,039` buildings), `2` midpoint-inside guarded building passages, and `110` inward-aligned student-dorm mid-tower ventilation wind-holes (`flags=1` guardrails).
  - **Phase 4 (`Arcade1F` `騎樓` + 3-Plane Prop Mounting):** carved `2,982` arterial `Arcade1F` edges (`2,654` buildings) and unified `_mount_arcade_bay()` across Sections 1, 2d, and 2e in `tools/taipei/street_detail.py` with bay deduplication (`1,548` flush `4 cm` inner awnings on Plane 1, `1,548` outer hanging fascias + column-snapped green doorplates via `nearest_column_t()` on Plane 2, `1,321` scooters/plants seated on `pl.y0_world` on Plane 3, `596` protruding arcade props replaced, `693` duplicate balcony props skipped).
  - **Official Replayable Gallery Evidence (`assets/scenes/taipei_views.json`, `docs/GALLERY.md`, `render/current-images/taipei_concave_*.png`):** added 6 visually verified `800×450` (48–64 SPP) replayable gallery views showcasing Phases 1.5–4 (`136` total replayable views). Rebuilt `assets/taipei/taipei_city.rtp` (`15.27 MiB`, trailing `"CONC"` chunk **`558.1 KB` raw / `71.0 KB` zlib** — 44% under budget; `test_wasm.mjs` `peakMem=727.1 MB`).
- **Development-cycle speedups & hierarchical steward tools (`Makefile`, `tests/test_cpu_tracer.cpp`, `tools/taipei/cache.py`, `tools/gen_module_index.py`, `tools/audit_arch.py`, `.agents/skills/codebase-steward/SKILL.md`):**
  - Relocated build object files onto Linux ext4 (`OBJ_ROOT=/tmp/rt-obj`), added `make check-fast`, `WASM_LTO=0/1`, `TEST_FILTER` (`test_cpu_tracer --list/--only`), atomic SHA-256 mtime/size pickle caching (`tools/taipei/cache.py`), `make taipei-fast`, and `make qa-render`.
  - Added deterministic `--shards`, `--domain`, `--query`, `--dedup` to `tools/gen_module_index.py` and `--shards`, `--domain`, `--diff`, `--top` to `tools/audit_arch.py`; formalized the 4-agent steward protocol (`module-librarian`, `architecture-auditor`, `budget-strategist`, `code-optimizer` on `inherit`).

### Fixed
- **C++/Python polygon canonicalization & cache invalidation (`src/io/proc_mesh.cpp`, `tools/taipei/{concave_planes,build_city}.py`):** matched `while` closing-vertex pruning across C++ `clean_poly_xz()` and Python `canonicalize_building_poly_xz()`, guarded `conc_by_oid` fallback against elevated buildings and height changes, fixed cold-cache dataclass mutation aliasing via `dataclasses.replace()`, and completed `osm_vec_bundle` / `city_concave_map` dependency lists.

## [0.45.0] - 2027-01-02

### Added
- **Live touchscreen-first Command Console / Hack Commands (Web Preview & C++ Desktop):**
  - **Web Preview (`web/src/{markup.html,styles.css,app.js,camera_script.js,controls.js,overlay.js}`):** added 1-thumb **`CMD`** button in `.rt-speed-hud` (works in mobile & fullscreen), `Cmd (G)` panel button, `G` / `/` / `` ` `` keyboard shortcuts, translucent top-center docked console bar (`.rt-app .rt-cmd-bar`, `z-index: 30`), horizontal scrollable quick-jump & prefix chip strip (`101 Street`, `Pylon`, `Mall`, `Ximending`, `STOP Sign`, `Sunset`, `tp …`, `gps …`, `fov …`, `sky …`, `Copy Cmd`, `Help`), `Paste` / `Run` / `✕` touch buttons, `16 px` input on touch (prevents iOS auto-zoom), native mobile long-press Paste allowed inside `.rt-cmd-bar`, `↑↓` history, and `rtRunCommand()` (`window.rtCmd`) with TWD97 `gps` projection and clipboard `copy`.
  - **C++ Desktop (`src/scene/console_cmd.{h,cpp}`, `src/platform/platform*.{h,cpp}`, `src/main.cpp`):** added desktop-only `#error`-guarded command executor supporting pasted CLI `--cam`/`--sun`/`--sky`/`--sun-direct`/`--haze`/`--exposure`/`--bounces` lines, `tp`, `gps`, `fov`, `speed`, `bounces`, `sky`, `exposure`/`exp`, `haze`, `sun`, `sun_direct`, `drive`, `overlay`, `reset`, and `help`; added `Key::G`/`Grave`/`Slash`/`Enter`/`Backspace` + `InputState::typed_chars` (X11 `XLookupString` / Win32 `WM_CHAR`); added `Cmd / Jump (G)` button and blinking-cursor HUD input bar; added unit test #28 in `tests/test_cpu_tracer.cpp`.

### Changed
- **SSOT & `O(N^2)` complexity fixes (`web/src/wasm_bridge.js`, `tools/`):**
  - Unified `rtWasmWorkerMain` and `execLocalWasmScene` into one shared `rtWasmExecSceneCmd()` factory serialized into the Blob Worker (**`-201` lines net**; fixes missing `driveInit`/`driveReset`/`driveStep` in the main-thread fallback).
  - Extracted canonical `point_in_poly_2d()` in `tools/taipei/geometry.py` (reused by `street_detail.py`, `loaders.py`, `sample_taipei_view.py`, `find_verify_views.py`), reused `camera_dict_to_orbit` in `tools/render_views.py` and `extract_marked_raw_string`/`parse_scene_manifest` in `tools/goto_view.py`.
  - Spatial-hashed `pylon_grid`/`mega_vert_grid` (`tools/taipei/street_detail.py`) and `bus_grid` (`tools/taipei/elevated_structures.py`) to eliminate `O(N^2)` city-scale linear scans.
  - Refactored `src/io/scene_loader.cpp` with `ensure_default_material()` and `parse_optional_u32()`; pruned dead code in `tools/taipei/build_city.py`, `tools/taipei/street_detail.py`, and `web/src/app.js`.
- **Keep-alive subagents & complexity discipline (`AGENTS.md`, `.agents/skills/{maintain-docs-and-skills,codebase-steward}/SKILL.md`, `docs/MODULE_INDEX.md`):** codified keeping `module-librarian` and `architecture-auditor` alive on demand (with optional model upgrades for deep audits) and actively watching time/memory complexity and resource bounds per module (`AGENTS.md <= 4096 B`).

### Fixed
- **P0 concave & audit guards (`src/io/`, `src/main.cpp`, `src/platform/platform.h`, `src/scene/console_cmd.cpp`, `web/src/styles.css`):**
  - Sealed `BalconyGrid` `28 cm` horizontal floor-slab slits with outward fascia quads (`src/io/proc_mesh.cpp`) and added LOD0 concave triangle estimates to `est_bld_tris`.
  - Added `RecessKind::Count`, `parse_recess_kind()`, `errno`/range-checked `parse_optional_u32()` & `parse_int()`, and `std::isfinite` + strict enum rejection on `RTP1` `"CONC"` records (`src/io/rtp_loader.cpp`), extended unit test #27.
  - Fixed live-auditor catches: `Esc` closing console instead of quitting app, `Key::P` suppression while typing, missing `#include <string>` in `platform.h`, `reset` inside `drive_mode`, case-insensitive `help` keep-open + `cmd_hist_idx` reset, `struct Scene;` `-Wmismatched-tags`, and `.rt-cmd-bar` `z-index: 30`.

## [0.44.0] - 2027-01-02

### Added
- **Phase 1 CSG-free 2.5D concave building engine & `RTP1` `"CONC"` chunk (`docs/CONCAVE_BUILDINGS.md`, `src/io/proc_mesh.{h,cpp}`, `src/io/scene_loader.cpp`, `src/io/rtp_loader.cpp`, `tools/taipei/{loaders,build_city}.py`, `tests/test_cpu_tracer.cpp`):**
  - Added four LOD0-only 2.5D concave building primitives (`AtriumHole` via Eberly bridge-cut roof triangulation + inward walls/floor/parapet/skylight, `ColonnadeTier` `Arcade1F`/`Colonnade2F` with outer perimeter columns & optional guardrail, `WallOpening` `ParkingPortal`/`SkybridgeDoor`/`PassagePortal`/`BalconyGrid`, and `ThroughVoid` wind-holes/through-passages); `LOD1–3` collapse to compact solid extrusions with zero extra distant triangles and full parent `obj_id` inheritance.
  - Added repeatable `.scene` manifest tokens (`hole`, `hole_y0`, `hole_skylight`, `hole_parapet`, `recess`, `void`) and a backward-compatible trailing `"CONC"` chunk in `RTP1` (preserving the `144 B` `RtpHeader`).
  - Added OSM `role="inner"` courtyard/atrium ring extraction (`>= 25 m²`) in `tools/taipei/loaders.py` + `build_city.py` (**`526`** real Taipei buildings across 13 district JSONs, incl. student dormitories `大倫館(男宿)`, `大雅館(女宿)`, `研究生第一宿舍 (男)`, NTU `舊總圖書館`/`文學院`, and Neihu `醫療大樓`).
  - Added unit test #27 verifying `AtriumHole` open sky & inward wall `obj_id`, `Arcade1F` clear opening & perimeter column blocking, `ParkingPortal` cavity entry, `ThroughVoid` pass-through & solid facade above, `LOD2` collapse, and `RTP1` `"CONC"` round-trip (Release + ASan+UBSan).
- **Gallery location metadata & replayable switch-camera commands (`src/main.cpp`, `web/src/`, `assets/scenes/taipei_views.json`, `tools/goto_view.py`, `tools/sync_gallery_views.py`, `tools/taipei/find_verify_views.py`, `docs/GALLERY.md`):**
  - Unified desktop CLI flags in `src/main.cpp`: comma-separated `--cam tx,ty,tz,yaw,pitch,dist[,fov]` (retaining legacy 6-arg form) plus `--sun`, `--sky`, `--sun-direct`, `--haze`, `--exposure`, and `--bounces`.
  - Added live WebGPU switch-camera support (`web/src/camera_script.js`, `controls.js`, `overlay.js`, `boot.js`, `markup.html`, `app.js`): cached gallery view catalog, `?view=` / `#view=` / `#cam=` URL auto-jump & `hashchange`, **Go To** button (`G` hotkey), `window.rtGoto()`, and `Enter` jump in the nav search bar — routing through C++23 Wasm `CameraScript` SSOT with zero `.rtp` reload when Taipei is already loaded.
  - Canonicalized the 6 recent pylon/mall showcase views in `assets/scenes/taipei_views.json` (`29 → 35` views).
  - Created zero-dep `tools/goto_view.py` (CLI `--list`, `--print-only`, `--export-json`, desktop launch) and `tools/sync_gallery_views.py` (`--check` idempotent syncer) and reused the shared formatter in `tools/taipei/find_verify_views.py`; synced **211/211** eligible gallery entries across **130 replayable views** in `docs/GALLERY.md` (WGS84 + world XZ, 1-click Web Preview `?view=` links, and desktop `--cam` commands).

### Changed
- **Documented recursive modularization + Single Source of Truth (`AGENTS.md`, `.agents/skills/maintain-docs-and-skills/SKILL.md`, `docs/ARCHITECTURE.md`):** codified pairing modularization at every level (from helpers/structs to subsystems and tools) with strict SSOT for effortless, sustainable logic reorganization under unpredictable feature requests (`AGENTS.md=4036/4096 B`).

### Fixed
- **Eberly bridge-twin ear-clip check & unused-variable warning (`src/io/proc_mesh.cpp`, `src/ui/nav_overlay.cpp`):** skipped coincident bridge-endpoint twins in `triangulate_ccw_xz()`, deduplicated `signed_area_xz` (`double` accumulation), fixed `BufReader::src` in `rtp_loader.cpp`, and removed unused `fb_height` in `draw_nav_overlay()` (**0 warnings** across GCC 11, Zig Win32, and Zig Wasm).

## [0.43.0] - 2027-01-02

### Added
- **High-rise standalone pylon pole signs (`高立柱招牌`) for big-box retail, corporate HQ campuses & fuel stations (`tools/taipei/prop_textures.py`, `tools/taipei/prop_library.py`, `tools/taipei/street_detail.py`):**
  - Expanded `assets/props/prop_atlas.png` to `1024×1280` with 3 crisp TTF Traditional Chinese + English tiles (`pylon_sign_retail`: `大型賣場 · 購物中心 / HYPERMARKET & PLAZA / P 免費停車 · 24H`; `pylon_sign_corporate`: `企業總部 / 科技園區 / CORPORATE HQ · PLAZA · PARKING`; `pylon_sign_fuel`: `加油站 / FUEL · 98 / 95 / 92 / 柴油 · 24H 自助加油`).
  - Added architectural guard `_validate_atlas_layout()` failing atlas generation immediately on any tile bounds overflow or overlap.
  - Added validated `@dataclass(frozen=True) class PylonSignSpec` + shared `_gen_pylon_pole_sign()` producing 3 reusable props (`105 → 108` OBJ units, `16,840 → 17,218` unique tris): `pylon_sign_retail_tall.obj` (`14.2 m`), `pylon_sign_corporate_tall.obj` (`15.8 m`), and `pylon_sign_fuel_tall.obj` (`9.6 m`) atop stepped concrete plinths, bolted flange collars, and 8-sided steel monopoles with mid-height collars and crosshead yokes.
  - Placed city-wide via `try_place_tall_pylon()` (`full`: **`391`** pylons — `56` retail, `260` corporate, `75` fuel; `showcase`: `124` pylons — `31` retail, `80` corporate, `13` fuel; `assets/taipei/taipei_city.rtp` **`15.20 MB`** compressed, `atlas 4096×2567`).
  - Added and visually verified 3 sunlit `96 SPP` renders (`render/current-images/taipei_pylon_{retail,corporate,fuel}.png`) in `docs/GALLERY.md`; archived v1 overlap renders under `render/deprecated-images/2027-01-02/`.

### Changed
- **Pylon clearance & road-edge helper deduplication (`tools/taipei/street_detail.py`):**
  - Hoisted shared `_best_road_edge()` above `2b. mega_commercial` and reused it in `2c. tall_pylons` (eliminating ~29 lines of duplicated geometry code).
  - Tracked `mega_vert_positions` with a `6.5 m` clearance check inside `try_place_tall_pylon()` and ordered pylon candidates `p1 → midpoint → p0` so standalone poles never overlap projecting `mall_vertical_sign_mega.obj` blades.

### Fixed
- **Wasm LOD rebuild peak memory (`src/io/proc_mesh.cpp`):** when single-threaded (`workers == 1`, always true under `__wasm__`), `rebuild_scene_from_blueprint()` now emits buildings directly into pre-reserved `scene.triangles` instead of buffering into a redundant `~100 MB` `buckets[0]` copy.

## [0.42.0] - 2027-01-02

### Added
- **Codebase-wide compile-time architectural guards (`src/`, `Makefile`):**
  - Added `#ifdef __wasm__` → `#error` boundary guards to all 11 remaining desktop-only headers (`gfx.h`, `gl_defs.h`, `gl_loader.h`, `platform.h`, `async_updater.h`, `shader_sources.h`, `tracer.h`, `obj_loader.h`, `scene_loader.h`, `ui.h`, `font8x8.h`; **13/13** total).
  - Enforced move-only ownership (`= delete` copy ctor/assignment) on `Scene`, `SceneBlueprint`, `ObjAssetCache`, `CpuTracer`, `RoadLabelIndex`, `PlaceIndex`, `Vehicle3D`, and non-copyable `SceneCollider3D`.
  - Added `static_assert` invariants for `alignof`/trivially-copyable/standard-layout GPU structs + `Scene::kDetailRingCount == 3`, RTP1 wire-format enums (`ProcSweepDesc::Profile`, `ProcPillarDesc::Style`), `VehicleCameraMode::Count` + `consteval` `VehicleSpec` sanity checks, `InputState` bounds checks (`Key`/`MouseButton`), `BuildingObb`, and `std::array<float, 32>` Wasm drive telemetry.
  - Enabled `-Werror=unused-result -Werror=format -Werror=non-virtual-dtor` across `COMMON_FLAGS`, `SAN_FLAGS`, and `WASM_FLAGS`.
- **Automated build-time architectural gates (`tools/check_docs.py`, `tools/build_web.py`):**
  - `check_docs.py`: added C++↔GLSL↔WGSL GPU struct layout parity (7 structs), Python stdlib-only AST import check (37 scripts), GCC 11 missing header & local non-`static` `constexpr std::array` ASan hang check (66 C++ files), and desktop-only Wasm `#error` header check (13 headers).
  - `build_web.py`: upgraded `validate_css_scoped()` to a brace-depth, comment-stripping CSS parser enforcing strict `.rt-app` scoping; added WebGPU `<= 8` storage-buffer-per-shader check (`max 8/8`) and zero-CDN check.

### Changed
- **Proactive simplification & typed interface descriptors (`src/gfx/`, `src/tracer/`, `src/ui/`, `src/scene/`, `src/main.cpp`, `tests/test_cpu_tracer.cpp`):**
  - Replaced high-arity / adjacent-boolean positional signatures with designated-initializer structs: `GfxSceneBindings`, `ComputeDispatchDesc`, `SparseScatterDesc`, `SparseReprojectDesc`, `SparseBlitDesc`, `DenseRenderOptions`, `SparseRenderOptions`, `SparsePresentTarget`, `NavOverlayDesc`, `AdaptiveLodRequest`, and bounds-safe `TtfBlitTarget`/`TtfBlitStyle`.
  - Extracted shared `bind_scene_and_camera_uniforms()` / `scene_bindings_valid()` in `src/gfx/gfx_gl.cpp` and `GpuTracer::Impl::make_scene_bindings()` / `prepare_sparse_frame()` in `src/tracer/gpu_tracer.cpp` (eliminating ~120 lines of duplicated binding & ping-pong boilerplate; `rt_core.wasm` shrank `446 → 444.5 KB` raw).
  - Changed local `constexpr std::array` declarations in `src/main.cpp` and `tests/test_cpu_tracer.cpp` to `static constexpr`.
- **Codified engineering principles (`AGENTS.md`, `.agents/skills/maintain-docs-and-skills/SKILL.md`, folder READMEs):**
  - Codified **multi-scale modularization** (Standing Principle **8** — modular at small & large scales for easy reorganization) and **refactor architecture first** (Standing Principle **11** — prioritize lowering complexity & regression risk by refactoring spotted improvements before adding features). `AGENTS.md` stays lean at `4052/4096 B`.

### Fixed
- **Blogspot CSS scoping (`web/src/styles.css`):** prefixed all 27 remaining unscoped legacy `.rt-*` rule blocks with `.rt-app ` so embedded styles cannot leak into host pages.
- **WebGPU Drive Mode benchmark wait (`tools/bench_web.mjs`):** raised hardcoded inner `drvDl` wait from `30s` to `60s` so full 3-ring `2048px` ground detail finishes reliably under WSL2 load without relaxing assertions.

## [0.41.0] - 2027-01-02

### Added
- **Embedded Traditional Chinese TrueType font & zero-dep C++23 parser/rasterizer (`tools/build_cjk_font.py`, `src/ui/embedded_cjk_ttf.h`, `src/ui/ttf_font.{h,cpp}`):**
  - Subsetted **2,113 Taipei codepoints / 4,217 glyphs** (`370.8 KB` raw, **`201.4 KB` zlib**; Droid Sans Fallback Apache-2.0 + DejaVu Sans rescaled to UPEM=256) into `src/ui/embedded_cjk_ttf.h` covering 100% of `taipei_places.bin` & `road_labels.json` plus ASCII/punctuation and commercial signage characters.
  - Built a pure C++23 TrueType SFNT parser (`cmap` format 4/12, 16/32-bit `loca`, simple & recursive compound `glyf`), UTF-8 decoder/width truncator, and 4×-supersampled scanline rasterizer (excluded from `WASM_SRCS` → **0 B** Web/Wasm overhead).
  - Added unit test #26 in `tests/test_cpu_tracer.cpp` and documented font attributions in `docs/DATA_LICENSES.md`.
- **Dynamic UTF-8 desktop HUD & unified cross-platform 3D street signs (`src/gfx/gfx.{h}`, `src/gfx/gfx_gl.cpp`, `src/ui/ui.{h,cpp}`, `src/ui/nav_overlay.cpp`):**
  - Upgraded the desktop UI texture to a `1024×1024` R8 `GL_LINEAR` atlas with padded `8×8` ASCII cells and a dynamic CJK shelf cache (`gfx_update_ui_font_region()`).
  - `draw_nav_overlay()` now renders real Traditional Chinese UTF-8 (`Cur:`, `Hover Loc:`, `Hover Name:`, `Near:`), eliminating all `3,231` blank Chinese-only buildings and `507` blank pure-Chinese roads (and `2,577` bare-digit alleys) on desktop.
  - Replaced Win32 GDI & Linux 8×8 ASCII street-sign rasterizers with one unified cross-platform `draw_sign_tile_ttf()` path (`#include <windows.h>` pruned from `nav_overlay.cpp`).
- **Connected-tree search building overlap resolver (`tools/taipei/building_overlap.py`, `tools/taipei/loaders.py`, `tools/taipei/build_city.py`, `src/io/proc_mesh.cpp`):**
  - Propagates OSM `building` relation `outline`/`part` roles, `name`, and `shop_tag` metadata.
  - Builds a spatial overlap graph & containment forest per connected component, runs bottom-up tree DP with exact branch-and-bound sibling MWIS, propagates parent metadata to kept parts, stacks taller sub-towers above podiums (`min_height_m`), and applies parity-staggered `4/9 cm` wall insets + `6 cm` roof staggers as a safety net.
  - Reduced full 12-district Taipei RTP1 overlaps dramatically: `shared_wall_same_dir` **`44,383 → 118` (-99.73%)**, `overlap_center` **`13,435 → 1,141` (-91.51%)**, `same_roof_y` **`889 → 32` (-96.40%)**.
  - Added collinearity retry in `triangulate_ccw_xz()` and trimmed LOD0 cornice/spandrel projections (`kProj=0.0010f`, `kMProj=0.0009f`) in `src/io/proc_mesh.cpp`.
- **Gigantic commercial mall signage & backlit entrance directory boards (`tools/taipei/prop_textures.py`, `tools/taipei/prop_library.py`, `tools/taipei/street_detail.py`):**
  - Expanded `assets/props/prop_atlas.png` to `1024×1024` with 5 crisp TTF Traditional Chinese + English tiles (`百貨商場 · 旗艦館`, `時尚百貨廣場`, vertical LED blade `百/貨/廣/場/影/城/美/食`, `商場導覽 FLOOR DIRECTORY`, `大樓導覽 TENANT DIRECTORY`).
  - Added `prop_atlas_lightbox` and 5 low-poly props (`100 → 105` units, `16,840` unique tris): `mall_crown_sign_gold.obj`, `mall_crown_sign_red.obj`, `mall_vertical_sign_mega.obj`, `mall_directory_totem.obj`, and `commercial_directory_board.obj`.
  - Placed city-wide (`full`: **`1,395` sites**, `1,327` crown signs, `1,293` vertical LED blades, `565` directory boards; `assets/taipei/taipei_city.rtp` **`14.95 MB`** compressed, `assets/taipei/taipei_city.rtb` **`19.48 MB`**).

### Changed
- **Compile-time architectural guards (`AGENTS.md`, `maintain-docs-and-skills/SKILL.md`, `Makefile`, `src/scene/scene.h`, `src/ui/*`, `src/main.cpp`, `src/wasm/wasm_api.cpp`, `tools/build_cjk_font.py`):**
  - Codified Standing Principle **10. Guard by architecture** (fail compile on rule violations).
  - Added `#ifdef __wasm__` → `#error` boundary guards in `src/ui/ttf_font.h`, `src/ui/embedded_cjk_ttf.h`, and `tools/build_cjk_font.py` so desktop-only font data can never link into `rt_core.wasm`.
  - Added `offsetof` & split-size `static_assert` parity checks across `GpuTriangle`, `GpuTriGeom`, and `GpuTriShade` in `src/scene/scene.h`.
  - Replaced adjacent-boolean hover-pick parameters with typed `BuildingObb` (`std::array<float, 8>`) and `HoverPickInput` designated-initializer structs (`[[nodiscard]]`), and restricted temporary query buffers in `draw_nav_overlay()` via IIFE lambdas.
  - Deleted copy ctor/assignment on `TtfFont` and `UiContext`, encapsulated glyph-atlas shelf invariants inside private-member `class UiGlyphAtlas`, and added `-Werror=switch` to `COMMON_FLAGS`, `SAN_FLAGS`, and `WASM_FLAGS`.

### Fixed
- **Web hover-card unhover sync (`web/src/overlay.js`):** called `updateNavOverlay(true)` inside `rtClearHoveredRoad()` so hover text clears immediately on unhover.

## [0.40.4] - 2027-01-02

### Fixed
- **Landmark sky ghost-box bug (`web/src/backend_webgpu.js`, `src/tracer/shader_sources.h`):**
  - Hero landmarks (e.g., National Concert Hall `國家音樂廳` in `landmarks.obj`) have `obj_id == 0` and use Mode B with unconstrained Y (`y_hi = 6.0` = 600 m). Previously, untraced sparse sky pixels tested `ray_hover_obb` against the 600 m column and returned `true`, drawing a semi-transparent golden ghost box up into the sky.
  - Unified Mode A and Mode B inside a single `is_traced_in_hover()` predicate and the same 12-line signed-score `[-2..2]` neighbor vote in `in_hover_bld()` (traced sky pixels always vote negative, eliminating the sky ghost box and removing ~40 lines of duplicated occlusion code per shader).

### Changed
- **Bidirectional rationale docs, automated Wasm-export liveness gate, and dead-code pruning:**
  - Recorded the `Why:` / `Depends on:` / `Used by:` + prune-on-obsolescence rule in `AGENTS.md` (`3988/4096 B`) and `.agents/skills/maintain-docs-and-skills/SKILL.md`.
  - Added `check_wasm_exports()` to `tools/check_docs.py` (`93/93` Wasm exports referenced in `web/src/*.js`) so orphaned `RT_EXPORT(...)` functions fail `make check` automatically.
  - Pruned 12 orphaned Wasm exports (`rt_nav_line_count`, `rt_nav_project_labels`/`_ptr`, `rt_nav_project_highlight`/`_ptr`, `rt_nav_pick_road_xz`, `rt_nav_pick_road`, `rt_nav_tile_labels`/`_ptr`, `rt_nav_place_count`, `rt_scene_pick_building_obb`, `rt_nav_place_obb`), their dead C++ implementations (`project_road_labels`, `project_road_highlight`, `pick_road_at_screen_pos`, `query_tile_road_labels`, `find_blueprint_building_obb`, `resolve_hover_building_obb`, `ProjectedRoadLabel`, `NavViewport`, `TileRoadLabel`), and unused DOM/CSS/JS nodes (`road-hl`, `road-labels`, `.rt-road-pin*`, non-Wasm pick fallback). `rt_core.wasm` shrank `479 → 446 KB` raw (`181 → 170 KB` zlib); `web/index.html` shrank `531.7 → 514.2 KB`.
  - Added concise `Why:` / `Depends on:` / `Used by:` comments across the hover/nav/Wasm/shader graph and updated `src/ui/README.md`, `src/wasm/README.md`, `tests/test_cpu_tracer.cpp`, and `tools/test_wasm.mjs`.

## [0.40.3] - 2027-01-02

### Fixed
- **Exact per-building `obj_id` hover highlighting (zero spillover onto props or neighbors):**
  - Stamped each procedural building's standalone ID (`i + 1`) into the already-unused `GpuTriangle::mat_pad.y` slot (`src/io/proc_mesh.{h,cpp}`, **0 B** GPU struct growth; terrain, viaducts, and all instanced props stay `0`).
  - Returned `is_inst` and `obj_id` from `Scene::raycast_primary()` (`src/scene/scene.{h,cpp}`) across both interleaved and split BVH caches, forcing instanced BLAS props to `obj_id = 0`.
  - Stored per-pixel `obj_id` alongside depth with 100% reprojection retention: interleaved `[depth_bits, obj_id]` inside the existing WebGPU `depthBuf` (`totalPx * 8 B`, staying at the 8-storage-buffer baseline limit) and `R32UI` `obj_id_tex` on OpenGL 4.3 (`src/gfx/gfx.{h}`, `src/gfx/gfx_gl.cpp`, `src/tracer/gpu_tracer.cpp`, `src/tracer/shader_sources.h`).
  - Switched display-shader `in_hover_bld()` to exact `oid == target_oid` membership for procedural buildings with a minimal signed-score `[-2..2]` neighbor fill for untraced sparse pixels (eliminating spillover onto overlapping tree crowns, shrubs, streetlights, cars, courtyards, and neighboring buildings), plus a tight landmark-only fallback that never bleeds onto ground or procedural buildings.
  - Fixed GLSL `ray_hover_obb()` typo (`rd.y * sa` -> `rd.z * sa`).

### Changed
- **KISS / Wasm SSOT hover-picking deduplication:**
  - Added single-source-of-truth `resolve_hover_pick()` (`src/ui/nav_overlay.{h,cpp}`, exported as `rt_nav_resolve_hover_pick` in `src/wasm/wasm_api.cpp`) and O(1) `get_blueprint_building_obb()` (`rt_scene_building_obb_by_id`), removing duplicated picking decision trees from `src/main.cpp` and `web/src/overlay.js` and the redundant non-ID fallback from `web/src/wasm_bridge.js`.
  - Recorded the KISS/modular/consistent standing principle in `AGENTS.md` and `.agents/skills/maintain-docs-and-skills/SKILL.md`.
  - Extended Test 25 in `tests/test_cpu_tracer.cpp` and added `hoverBldObjId > 0` assertion in `tools/bench_web.mjs`.

## [0.40.2] - 2027-01-02

### Fixed
- **Flicker-free, hole-free building & road hover highlighting (OpenGL & WebGPU parity):**
  - Kept **100%** of reprojected depth in `WGSL_SPARSE_REPROJECT` (`web/src/backend_webgpu.js`) and `build_compute_sparse_reproject_shader()` (`src/tracer/shader_sources.h`) while continuing to age out 25% of color history.
  - Added analytic ray–3D-OBB slab fallback (`ray_hover_obb`) with `[y_base, y_top]` vertical bounds and closer-occluder guard on untraced sparse pixels so building highlights and 2 px silhouette rims have **zero holes and zero sparkle/flicker** at any SPP (`DU` uniform `176 → 192 B`).
  - Added perspective-accurate 2-ring ground-plane intersection fallback (`t_plane` + closer non-ground occluder guard) for untraced road pixels.
  - Fixed main-thread vs worker Wasm split by exporting `rt_scene_pick_building_obb()` (`src/wasm/wasm_api.cpp`, `web/src/wasm_bridge.js`) returning exact rotated `SceneBlueprint` 8-float OBBs `[cx, cz, hx, hz, cos_a, sin_a, y_base, y_top]`.
  - Made `PlaceIndex::pick_at_world_xz()` (`src/ui/nav_overlay.cpp`) strictly deterministic: exact-inside hits always beat outside hits, removing the `-0.0020f` store bonus that let nearby POIs override the hovered building.
  - Enforced strict single-owner mutual exclusion between road hover and building hover.

### Changed
- **Separated HUD card fields (`web/src/markup.html`, `web/src/styles.css`, `web/src/app.js`, `web/src/overlay.js`, `src/ui/nav_overlay.cpp`):**
  - Split the hover card into distinct labeled fields for **Current** (`nav-current`, never overwritten by hover), **Hover Loc** (`nav-hover-loc`, hovered road or building street address), and **Hover Name** (`nav-hover-name`, shown only when a building/store/landmark name is available). Updated `bench_web.mjs` assertions accordingly.

## [0.40.1] - 2027-01-02

### Added
- **Zero-accumulation-reset 3D building hover highlight & unified golden hover card (`src/ui/nav_overlay.{h,cpp}`, `src/wasm/wasm_api.cpp`, `src/scene/scene.h`, `src/tracer/shader_sources.h`, `src/gfx/gfx.{h}`, `src/gfx/gfx_gl.cpp`, `src/tracer/gpu_tracer.cpp`, `src/main.cpp`, `web/src/*`):**
  - Added shared C++23 & Wasm SSOT `resolve_hover_building_obb()` (`rt_nav_place_obb`) resolving oriented building footprints (`obb_xz`) from `SceneBlueprint` with `PlaceEntry` AABB fallback.
  - Added 3D-occlusion-aware display-shader building highlight (warm translucent golden interior wash + crisp 2 px bright-gold silhouette rim, skipping sky & `(db & 1u)` ground/road pixels) in both OpenGL and WebGPU (`DU` uniform extended `144 → 176 B`) with **zero path-tracer accumulation reset**.
  - Unified Web & C++ desktop hover cards to display golden **`Hover: <name>`** + **`📍 <address>`** on building hover (matching road hover), hiding the duplicate passive `nav-place` line while actively hovering, and tightened building pick snap (`0.16 → 0.06`).
- **Enriched `assets/taipei/taipei_places.bin` (`tools/taipei/addresses.py` — now `1.94 MB`, `72,663` records):**
  - Joined **`7,798`** real OSM building names (prepended ahead of ground-floor chain stores, preserving `name:en` for ASCII desktop HUD) and all **`21`** Taipei hero landmarks (Taipei 101, Taipei Dome, Taipei Main Station, CKS Memorial Hall, Presidential Office, Grand Hotel, Longshan Temple, etc.).

### Fixed
- **Deterministic `bench_web.mjs` readiness checks (`web/src/boot.js`, `tools/bench_web.mjs`):** Exposed `window.__rtRoadTexStats.wasmBusy`, waited for idle Wasm LOD/ground refinement before zero-reset hover assertions, raised Drive Mode initial LOD wait (`15 s → 30 s`), and added `exp_building_hover.png` capture + `hoverBldEnabled` assertions.

## [0.40.0] - 2027-01-02

### Added
- **Official Taipei doorplate & OSM civic-places data pipeline (`tools/taipei/fetch_open_data.py`, `tools/taipei/addresses.py`, `tools/taipei/loaders.py`, `Makefile` `taipei-places`):**
  - Fetched official Taipei City doorplates (`data/taipei/gov/taipei_addresses.csv`, `data.gov.tw` #155472, OGDL v1.0, **`1,159,286`** rows, `124.8 MB`) and real OSM churches + underground/multi-storey parkings (`data/taipei/osm/taipei_civic_places.json`, `1,985` raw → `1,734` deduplicated places).
  - Packed **`assets/taipei/taipei_places.bin`** (`RTPL` v1 zlib, **`1.76 MB`**, **`69,431`** records: **`66,644`** buildings with official addresses from `255,361` unique base addresses / `207,445` matched, `5,028` matched + `556` standalone OSM brands, `347` matched + `1,579` standalone churches & parkings).
- **Building height & model-type calibration from doorplates + OSM POIs (`tools/taipei/loaders.py`, `tools/taipei/addresses.py`, `tools/taipei/build_city.py`):**
  - Tracked explicit OSM height/level/kind provenance (`has_explicit_height`, `has_explicit_levels`, `has_explicit_kind`, `floor_count`, `has_basement`) and added Chinese/Arabic floor parsing (`parse_floor_info()` + fork-shared `load_building_calibration_priors()`).
  - Calibrated all 12 districts (`full`): **`42,206`** calibrated heights, **`1,148`** boosted levels, **`512`** commercial upgrades, **`836`** tower promotions, **`178`** residential refinements, **`256`** churches (hipped roofs + warm brick/cream civic facades), and **`38`** multi-storey parkings (modern/slate concrete facades), while restricting `taipei_roof_green` to low/mid-rise residential/mixed buildings `< 32 m`.
- **3 new zero-trademark props & 92-view verification catalog (`tools/taipei/prop_textures.py`, `tools/taipei/prop_library.py`, `tools/taipei/street_detail.py`, `docs/GALLERY.md`):**
  - Reached **`100` reusable prop units** (`16,674` unique tris; atlas stays `1024×768` / packed `2048×2829`): `underground_parking_entry.obj` (`1,322`), `civic_church_facade.obj` (`313`), and `doorplate_taipei_green.obj` (`4,000`).
  - Expanded baseline catalog (`89 → 92` views) and visually verified `verify_prop_underground_parking.png`, `verify_prop_church_facade.png`, and `verify_prop_doorplate_tw.png` (`showcase` `19.78 MB`, `full` `15.19 MB`, `356,641` prop_inst).
- **Shared C++23 & Web Wasm SSOT `PlaceIndex` overlay (`src/ui/nav_overlay.{h,cpp}`, `src/main.cpp`, `src/wasm/wasm_api.cpp`, `web/src/*`):**
  - Added binary `"RTPL"` v1 loader (`rt::inflate_zlib`), `50 m` spatial hash lookup, live bilingual address/store/church/parking display on hover/nearby with zero accumulation reset, and live search + click-to-teleport dropdown.
  - Added `PlaceIndex` unit tests in `tests/test_cpu_tracer.cpp`, Wasm checks in `tools/test_wasm.mjs`, and building-hover logging in `tools/bench_web.mjs`.

### Fixed
- **Church footing & doorplate shadow-bias / framing (`tools/taipei/prop_library.py`, `tools/taipei/street_detail.py`, `tools/taipei/find_verify_views.py`):**
  - Extended `civic_church_facade.obj` pilasters `-20 cm` and removed `+0.002` spawn lift so churches sit flush on sloped sidewalks; separated `doorplate_taipei_green.obj` enamel face (`z = -0.00095`) from its dark backing (`-0.0002..+0.0004`) to eliminate float32 shadow-bias stippling and nudged `dp_off` `0.0368 → 0.0372`.
  - Added `civic_church_facade.obj` and `doorplate_taipei_green.obj` to `is_wall_mounted`, excluded shaded qilou arcades for doorplate QA, excluded adjacent parking ramps for church QA, and added 3-ray left/center/right facade LOS checks (`skip_last_m=1.2`). Archived retry renders under `render/deprecated-images/2027-01-02/`.

## [0.39.0] - 2027-01-02

### Added
- **Taipei chained-brand OSM survey & spatial analysis (`tools/taipei/fetch_open_data.py --brands-only`, `tools/taipei/brands.py`, `assets/taipei/brand_locations.json`, `docs/TAIPEI_CHAIN_BRANDS.md`):**
  - Fetched real OpenStreetMap Taipei chained-brand POIs (`data/taipei/osm/taipei_brands.json`, `17,541` raw elements, ODbL v1.0) and exported **`5,584`** deduplicated branches (`18 m` dedup) across 42 canonical chain groups in 11 categories (`891 KB`).
  - Documented 12-district counts, median nearest-neighbor distances (banks `67.2 m`), competitor co-location (`50.2%` FamilyMart within `100 m` of 7-ELEVEN, `37.8%` Watsons within `150 m` of COSMED), and MRT `<= 300 m` affinity.
- **11 zero-trademark chain-brand storefront & fuel props (`tools/taipei/prop_textures.py`, `tools/taipei/prop_library.py` — now 97 units, `16,500` unique tris):**
  - Expanded `assets/props/prop_atlas.png` (`1024×512 → 1024×768`) with 11 wide `256×64` zero-trademark fascia tiles (`PROP_RECT_TILES`, matching ~4.7:1 Taipei fascias without stretching).
  - Added `storefront_cvs_bluegreen.obj`, `storefront_cvs_redwhite.obj`, `storefront_supermarket.obj`, `storefront_drugstore_coral.obj`, `storefront_cafe_green.obj`, `storefront_cafe_amber.obj`, `storefront_tea_shop.obj`, `storefront_fastfood.obj`, `storefront_eatery_chain.obj`, `storefront_telecom_3c.obj`, and `fuel_canopy_tw.obj` (twin pump islands + canopy lights).
- **Ground-truth OSM brand placement Pass `2d` (`tools/taipei/street_detail.py`, `tools/taipei/build_city.py`):** Runs before procedural zoning Pass `2e`, snaps storefronts to road-facing building edges, searches `0–16 m` forecourt rings for fuel canopies, adds curbside `postbox_taipei.obj` at `中華郵政`, and syncs quotas (`showcase`: `2,600` placed, `13` fuel canopies, `19.74 MB`; `full`: **`5,219`** placed / `93.5%`, **`80`** fuel canopies, `fuel_skipped=0`, `15.15 MB`, `352,176` prop_inst, atlas `2048×2829`).
- **Expanded verification catalog (`78 → 89` views, `docs/GALLERY.md`):** Added Section `I.` with 11 visually verified `verify_brand_*.png` GPU renders covering all 11 new brand props.

### Changed
- **Reorganized `render/` asset directories & updated all referrers:** Moved `docs/renders/` → `render/current-images/` (`109` active PNGs + `README.md`), `web/videos/` → `render/current-videos/` (`5` MP4s + `5` JPG posters + `README.md`), and renamed `render/deprecated/` → `render/deprecated-images/` (reserving `render/deprecated-videos/` for future videos). Updated `Makefile`, `tools/render_cli.cpp`, `tests/test_cpu_tracer.cpp`, `tools/dev_dashboard.py`, `tools/taipei/find_verify_views.py`, `assets/scenes/taipei_views.json`, `web/videos.html`, `README.md`, `docs/GALLERY.md`, `docs/ARCHITECTURE.md`, `docs/README.md`, `web/README.md`, `AGENTS.md`, `render/**/README.md`, and `.agents/skills/*/SKILL.md`.

### Fixed
- **Pass `2d` `bld_grid` / `b_cell` closure shadowing & low-rise vertical-sign clearance (`tools/taipei/street_detail.py`):** Renamed Pass `2d` spatial index to `brand_bld_grid` / `brand_b_cell`, raised minimum vertical-sign height (`0.044 → 0.058` in Passes `2d` & `2e`) so `vertical_sign_unit.obj` (`[-0.0133, +0.0133]`) clears horizontal fascias, fixed `storefront_telecom_3c` orange-stripe clipping in `prop_textures.py`, and archived superseded renders under `render/deprecated-images/2027-01-02/`.
- **Dev dashboard (`tools/dev_dashboard.py`):** Added `ReusableThreadingHTTPServer` (`allow_reuse_address`, `daemon_threads`), silent `BrokenPipeError`/`ConnectionResetError` handling, `.rtp` MIME type and HTTP `Range` (`206 Partial Content`) streaming for `/render/current-videos/*.mp4`, `render_cli.exe` / `full_rtp` status reporting, a **Demo Videos** header link, and updated `taipei-full (126k)` button label.
- **Live preview (`tools/live_preview.py`, `tools/dev_dashboard.py`, `tools/render_cli.cpp`):** Added `.muted` CSS rule, lossless string cache keys (`encodeURIComponent`), stale-active clearing, latest-PNG fallback in `/api/live-preview`, `ReusableThreadingHTTPServer` in standalone mode, and Windows `MoveFileExW` atomic replace retries (`5×`, `10 ms`) in `write_ppm_rgb_atomic()` / `write_live_meta_atomic()`.

## [0.38.0] - 2027-01-02

### Added
- **Zero-dep procedural prop texture atlas (`tools/taipei/prop_textures.py` → `assets/props/prop_atlas.png`, `1024×512`, `43 KB`):** 28 anti-aliased SDF/vector tiles shared by `prop_atlas_sign`, `prop_atlas_matte`, and `prop_atlas_lit` via `tex_cache` (zero atlas height increase — `taipei_city.rtp` & `taipei_city.rtb` remain `2048×2573`). Covers all 11 MOTC traffic signs (incl. crisp **`停`**, **`讓`**, **`50`**, **`⛔`**, **`↑`**, flat diagonal-X **`禁止臨時停車`**, two-stage hook turn, pedestrian warning + **`注意行人`** yellow plate, signal warning, crossing guide, diagonal yellow/black hazard chevrons) plus flat-panel street/civic/storefront/ground props (`utility_box_taipei`, `signal_controller_box`, `ac_unit_taipei`, `speed_camera_tw`, `trash_bin_taipei`, `postbox_taipei`, `bus_stop_pole`, `overhead_gantry_sign`, `storefront_convenience`, `storefront_pharmacy`, `storefront_sign_horiz`, `civic_hospital_sign`, `civic_fire_bay`, `drain_grate_unit`, `tactile_tile_unit`).
- **Deprecated render archive (`render/deprecated/2027-01-02/`):** Preserved all 25 pre-fix `verify_*.png` renders and 9 intermediate `_retry1.png` renders with `README.md` documentation in `render/`, `render/deprecated/`, and `render/deprecated/2027-01-02/`.

### Fixed
- **Reflective blind-corner convex safety mirror (`convex_mirror_tw.obj`, `src/scene/scene.cpp`, `web/src/app.js`):** Replaced the flat rough `prop_steel_bright` disc and emissive yellow hood with a true smooth 20×5 spherical chrome cap dome (`prop_mirror_chrome`, `Pr 0.004`, exact radial outward normals, `0` winding errors) framed by a seamless 180° non-emissive `prop_safety_orange` housing & rain hood, and guarded `Scene::sync_material_params()` / `packRoughness()` so mirror-grade metals (`roughness <= 0.02`) are never overwritten by the global `metal_roughness` slider.
- **Texture-first flat-graphic prop conversion (`tools/taipei/prop_library.py`):** Eliminated stacked 3D boxes/discs/slats and protruding red X tubes on `sign_no_parking_tw.obj` plus all 10 other MOTC signs and 15 flat-panel street/civic/storefront/ground props — cutting unique prop triangles **`17,184 → 16,024`** even with the higher-res curved mirror dome (`92 → 386` tris). Offset single-layer `-Z` sign faces to `z = -0.00062` (backs `+0.00050`) clear of the galvanized post (`r = 0.00045`).
- **Non-overlapping delineator bands (`delineator_post_tw.obj`):** Switched to 5 flush stacked non-overlapping cylinder bands using non-emissive `prop_safety_orange`.
- **Drive Mode LOD starvation (`web/src/boot.js`):** Guarded fine ground-detail refinement behind `(!state.hasBlueprint || !!state._drvLodCenter)` so entering Drive Mode finishes the 3D LOD rebuild around the car before refining `2048/1536/1024 px` ground rings.
- **Rebuilt & visually verified:** Re-packed `assets/taipei/taipei_city.rtb` (`19.73 MB`), `build/taipei/taipei_city.rtp` (synced to `assets/taipei/taipei_city.rtp`, `14.97 MB`), and visually inspected all 25 refreshed `docs/renders/verify_*.png` catalog renders.

## [0.37.0] - 2027-01-02

### Added
- **Deterministic in-city baseline/verification locator & 78-view catalog (`tools/taipei/find_verify_views.py`, `assets/scenes/taipei_verify_views.json`, `docs/GALLERY.md`):**
  - Added zero-dep `find_verify_views.py` decoding `taipei_ground.rtg`, `build/taipei/street_instances.scene`, `build/taipei/districts/*.scene`, and `build/taipei/elevated_structures.scene` to find unobstructed, sunlit real in-city locations with WGS84 + world coordinates and per-view `--gallery-md` Markdown table output.
  - Published **78 visually verified PNGs** (`docs/renders/verify_*.png`) across 8 categories covering **71/71 placed prop OBJ types (`67` views, incl. dedicated close-ups of `中山南路` cantilever & `襄陽路` street-lamp bilingual road-name signs)** and **11 MOTC road-marking & ground-detail views** (balanced verification profile: props `480×270`, 32 SPP, 3 bounces, `--ground-res 2048`; markings & road-name signs `640×360`, 48 SPP, 3 bounces), accounting for all 86 `.obj` files in `assets/props/` (`71` placed + `10` composite sub-parts + `5` RTG1 ground details).
- **Zero-dep CJK vector-stroke pavement stencils (`src/io/cjk_stencils.h`, `src/io/ground_gen.cpp`):** Original geometric sans-serif (`黑體`) stroke tables rendering crisp AA **`慢`**, **`禁行機車`**, and Art. 177 bus-stop bay **`公車停靠區`** (replacing crude rectangles & 5 placeholder squares).
- **QA documentation updates (`docs/QA_CLOSED.md`, `docs/QA_OPEN.md`, `tools/taipei/README.md`, `assets/scenes/README.md`):** Recorded `C-25` (zero-instance fixes + 78-view baseline) and `C-26` (CJK stencils, `讓` yield sign & `ANTIALIASED_QUALITY` road-name signs), and logged follow-up placement observations `M-11` (`sign_warn_ped_tw.obj` downstream of school gate) and `M-12` (concave-building rooftop centroid).

### Fixed
- **3D MOTC `讓` yield sign, `停` stop sign & Win32 road-name sign AA (`tools/taipei/prop_library.py`, `src/ui/nav_overlay.cpp`):** Replaced placeholder `≡` bars on `sign_yield_tw.obj` with crisp geometric **`讓`** strokes, sharpened the hollow `口` inside **`停`** on `sign_stop_tw.obj`, and switched Win32 GDI road-name sign rendering from `CLEARTYPE_QUALITY` to `ANTIALIASED_QUALITY` (eliminating RGB sub-pixel fringes on emerald-green 3D sign textures).
- **Three zero-instance prop self-collision bugs in `tools/taipei/street_detail.py`:**
  - `signal_controller_box.obj` (`0 → 478`): tested at `0.022` ahead of the signal mast **before** calling `add_solid(px, pz, 0.016)` (previously `0.013 < 0.026` rejected 100% of cabinets).
  - `sign_no_entry_tw.obj` (`0 → 823`) & `sign_oneway_tw.obj` (`349 → 627`): shifted intersection one-way signs clear of corner signal/ped-signal posts (`s_xw1 + 0.048` outgoing, `0.070` `ONE WAY`, `0.056` `NO ENTRY`).
  - `civic_ambulance_taipei.obj` (`0 → 164`): offset along facade `±0.060` (`n_off ∈ (0.034, 0.044)`) clear of the entrance solid radius (`0.028 + 0.024 = 0.052`), enabling both real and backfilled hospitals/fire stations.
  - Rebuilt `assets/taipei/taipei_city.rtb` (`19.68 MB`, `55,132` inst) and `build/taipei/taipei_city.rtp` (synced to `assets/taipei/taipei_city.rtp`, `14.92 MB`, `335,207` inst).

## [0.36.0] - 2027-01-02

### Added
- **Real OSM Taipei pedestrian underpasses & varied MRT exit styles (`tools/taipei/fetch_open_data.py`, `tools/taipei/loaders.py`, `tools/taipei/prop_library.py` — now 86 units, `16,984` unique tris):**
  - Added `fetch_underpasses()` (`--underpasses-only`) fetching `data/taipei/osm/taipei_underpasses.json` (`661` elements, `272 KB`), plus `load_osm_underpasses()` filtering noise corridors (`544` portals).
  - Enriched `TransitNode` with `ref`, `wheelchair`, `is_elevator`, and official Taipei Metro `line_color` (`brown`, `red`, `green`, `orange`, `yellow`, `blue` — propagated within `250 m` to entrances).
  - Added 5 new reusable transit & pedestrian props: `mrt_exit_box_canopy.obj`, `mrt_exit_open_stair.obj`, `mrt_exit_elevator.obj`, `overpass_stair_tower.obj`, and `ped_underpass_entry.obj`, plus refined `mrt_entrance_canopy.obj` (recessed stair throat, center stainless handrail, arched barrel-vault glass roof) and 5 Metro line accent materials in `props.mtl` / `taipei_city.mtl`.
- **Line-colored elevated MRT stations & grounded overpass stair towers (`src/io/proc_mesh.cpp`, `tools/taipei/elevated_structures.py`, `tools/taipei/street_detail.py`):**
  - Enhanced `generate_proc_station()` with a raised clerestory glass skylight ridge and ground-level entrance canopy visors/totems; mapped `57` deduplicated elevated stations to official Taipei Metro line colors.
  - Emitted free `layer=1` skybridge terminal endpoints to place grounded `overpass_stair_tower.obj` units (`1,121` full / `811` showcase), varied MRT exits (`vault`/`box`/`open`/`elevator` + adjacent accessible elevator kiosks), and `ped_underpass_entry.obj` portals (`293` full / `349` showcase).
- **Texture-first curbside storm-drain grates & manhole covers (`src/io/ground_gen.cpp`):**
  - Added anti-aliased `draw_drain_grate_aa()` (`1.20 m × 0.42 m` slotted cast-iron grates every `28 m` + crosswalk flanks) and `draw_manhole_cover_aa()` (`0.78 m` circular cast-iron covers every `44 m` + junction arms) in `fine_street_mode` (SSOT across C++ & Wasm/WebGPU).
- **Close-up visual QA audit script (`tools/taipei/qa_render_audit.py`):**
  - Zero-dep renderer generating sign front/back close-up lineups, transit prop galleries, top-down road marking intersections, one-way/two-way vehicle checks, overpass stair towers, and MRT/underpass shots under `build/taipei/qa_audit/`.
- **Open & closed modeling/rendering Q&A docs (`docs/QA_OPEN.md`, `docs/QA_CLOSED.md`):** Tracked active open questions (`M-01`–`M-10`, `R-01`–`R-08`) and 24 resolved engineering decisions (`C-01`–`C-24`), linked from `docs/README.md`.

### Changed
- **Removed all redundant flat ground 3D props (`tools/taipei/street_detail.py`):** Deleted 3D placements of `lane_arrow_unit.obj`, `tactile_tile_unit.obj`, `drain_grate_unit.obj`, `manhole_cover_unit.obj`, and `zebra_stripe_unit.obj` (`0` instances verified), reducing total scene instances (`showcase`: `59,499 → 54,614`, `19.67 MB`; `full`: `348,835 → 333,721`, `14.89 MB`).

### Fixed
- **Mirrored road markings & outgoing one-way exit markings (`src/io/ground_gen.cpp`, `tools/taipei/road_network.py`):**
  - Fixed `draw_lane_arrow_aa()` left/right turn branches (`kind==1` left → `-t`, `kind==2` right → `+t`), flipped upside-down yield triangles (`讓路線`) so flat base sits toward the intersection and apex faces approaching drivers, and centered 3-lane oneway `禁行機車` (`0.33 → 0.60 * hpx`).
  - Added signed `oneway_dir` (`0`/`+1`/`-1`) on `RoadArm` & `LocalArm` so strictly outgoing one-way legs skip approach markings and stop-line waiting vehicles.
- **Road sign `-Z` mirror bugs, missing back plates & backwards facing vectors (`tools/taipei/prop_library.py`, `tools/taipei/street_detail.py`):**
  - Fixed `-Z` front-face handedness on `sign_speed_50_tw.obj` (`"05" → "50"`), `sign_hook_turn_tw.obj` (`↱`), `sign_oneway_tw.obj` (vertical blue `↑`), and `sign_stop_tw.obj` (crisp `停` glyph), and added galvanized back plates to every MOTC road sign.
  - Fixed Section 1 (`rot_face_oncoming = _rot_neg_z(ux, uz)`), Section 2 (`(-ux,-uz)` for one-way / `side>0`), and Section 2f (`sign_warn_ped_tw`) facing vectors so signs face approaching drivers.
- **Wrong-way vehicles on one-way roads & lane placement (`tools/taipei/loaders.py`, `tools/taipei/street_detail.py`):**
  - Reversed OSM `oneway=-1` polylines (`flags |= 2`) so `pts[0] -> pts[-1]` always matches true travel direction.
  - Fixed Section 2 one-way vehicles and Section 2c alley scooters to always travel along `rot_dir`, enforced outer right lanes for buses/scooters (`0.72 * hw` two-way / `0.60 * hw` one-way), and aligned hospital/fire ambulances with right-hand curb flow (`-nz_e, +nx_e`).

## [0.35.0] - 2027-01-02

### Added
- **Comprehensive Taipei urban rules, civic coverage & commercial zoning specification (`docs/TAIPEI_URBAN_RULES.md`):**
  - Consolidated official Taiwan/Taipei traffic marking & 4-category sign specs (§1–§1.2), building/infrastructure standards (§2–§3), statutory civic lower-bounds (§4), empirical commercial zoning (§5), and realized stats (§6).
  - Added §7 recommending 12 OGDL v1.0 / public-regulation sources + §7.2 micro-infrastructure open-data matrix (trees, manholes, parking, playgrounds, floodgates, trash bins, M&E, antennas, vents), §8 documenting 10 known real-world Taipei violations / rule-vs-reality gaps, §9 surveying 6 "lostland" zones, and §10 cataloging forensic street-photo causal rules.
- **25 new zero-trademark reusable Taipei 3D props (`tools/taipei/prop_library.py`, `assets/props/` — now 81 units, `15,378` unique tris):**
  - Civic (6): `civic_police_totem.obj`, `civic_fire_bay.obj`, `civic_hospital_sign.obj`, `civic_school_gate.obj`, `civic_elder_care_canopy.obj`, `civic_ambulance_taipei.obj`.
  - Commercial (3): `storefront_convenience.obj`, `storefront_pharmacy.obj`, `storefront_bank_fascia.obj`.
  - MOTC road signs (11, all 4 statutory categories): `sign_stop_tw.obj`, `sign_yield_tw.obj`, `sign_speed_50_tw.obj`, `sign_no_entry_tw.obj`, `sign_oneway_tw.obj`, `sign_no_parking_tw.obj`, `sign_hook_turn_tw.obj`, `sign_warn_ped_tw.obj`, `sign_warn_signal_tw.obj`, `sign_guide_crossing_tw.obj`, `sign_chevron_hazard_tw.obj`.
  - Forensic street-photo causal props (5): `convex_mirror_tw.obj`, `signal_controller_box.obj`, `delineator_post_tw.obj`, `speed_camera_tw.obj`, `potted_plants_tw.obj`.
- **Complete MOTC road-marking suite (`src/io/ground_gen.cpp`, SSOT across C++ & Wasm/WebGPU):**
  - Added crosswalk setback, Art. 185 `40 cm` zebra stripes, Art. 170 `40 cm` stop lines, Art. 174-2 scooter waiting boxes, Art. 191 two-stage hook-turn boxes, Art. 167 no-lane-change lines, Taipei pedestrian refuge islands w/ chevrons, Art. 173 yellow crisscross boxes, Art. 168/169 & Art. 111 `10 m` corner red vs. mid-block yellow curbs, `15 cm` edge lines, `4 m / 6 m / 10 cm` lane dividers, continuous green marked walkways, and `4.0 m` riverside bikeway widening.
  - Added Art. 165 dashed yellow centerlines, Art. 177 `15 m × 3.0 m` bus-stop bays, Art. 190 parallel car & scooter parking bays, Art. 171 yellow V-nose channelizing chevrons, Art. 159 `6 × 10 cm` transverse speed-reduction bars, Art. 159-1 paired `45°` visual speed-reduction bars (`視覺化減速標線`), Art. 172 yield triangles, Art. 188 lane arrows (`指向線`), Art. 163 white `慢` stencils, and Art. 178 yellow `禁行機車` stencils.
- **Random Taipei viewpoint sampler (`tools/sample_taipei_view.py` + `make sample-taipei-view`):**
  - Zero-dep `RTG1` + `districts/*.scene` sampler with building LOS culling, stratified `street`/`alley`/`intersection`/`riverside`/`park`/`aerial` modes, deterministic `--seed`, optional `--free-angle`, `samples.json` export, and headless `render_cli` PNG rendering.
- **2-pass statutory civic lower-bound backfill, O(1) commercial zoning & building/infrastructure codes (`src/io/proc_mesh.cpp`, `tools/taipei/loaders.py`, `tools/taipei/street_config.json`, `tools/taipei/street_detail.py`):**
  - Art. 38 rooftop parapet + `26 cm` coping cap, Art. 7 `4.05 m` `騎樓` belt cornice, Art. 243 high-rise (`>= 16F`) mid-tower refuge band, `BoxDeck` crash parapets & acoustic coping, `UGuideway` acoustic trough & evacuation walkway, `Skybridge` kickplates/headroom/balustrades, `Wall` median curbs & floodwall coping, `Sidewalk` `1.5%` cross-slope, viaduct pier `1.15 m` visible anti-collision collars + elastomeric bearings, and MRT station `5.1 m` clearance & `1.45 m` half-height glass PSDs.
  - Added `civic_role` classification (`classify_civic_role(tags)`) and `street_config.json` v5 (`lamp_spacing_m.full=32.0`, `hydrant_spacing_m=90.0/140.0`, `civic_lower_bounds`, 9-archetype `commercial_zoning`).
  - Added Art. 111 `no_park_zones` (`5 m` hydrant / `10 m` bus stop), dedicated `hydrant_step` arterial loop, hoisted `corridor_grid`, 2-pass civic placement/backfill (`2f`), O(1) commercial zoning scorer (`2e`, proud `0.0370` fascia offset, `sy >= by0 + 0.044`), and systematic placement of all 11 road signs (`road_signs=6,852` full / `2,470` showcase) & 5 causal street-photo props.

### Changed
- **Rebuilt Taipei scenes with updated rules & stats:**
  - `assets/taipei/taipei_city.rtb` (`showcase`): `592,824` tris, `59,499` instances, **`19.63 MB`** (`street_detail=8.64 s`, `total=39.62 s`).
  - `build/taipei/taipei_city.rtp` (`full`, synced to `assets/taipei/taipei_city.rtp`): `125,952` buildings, `13,775` sweeps, `18,702` pillars, `61` stations, **`348,835`** prop instances, **`15.06 MB`** (`street_detail=38.93 s`, `total=119.41 s`).
  - Realized `full` civic: `police(84+85→122 props)`, `fire_station(62+23→51)`, `hospital(310+141→196)`, `school(4,016+88→522)`, `elder_care(77+51→88)`, `post_library(427+37→154)`.
  - Realized `full` commercial (`n=17,782`): `eatery 54.1% (9,627)`, `cafe 22.3% (3,961)`, `convenience 8.5% (1,516)`, `education 4.5% (796)`, `pharmacy 4.1% (736)`, `retail 2.2% (397)`, `scooter_svc 1.6% (276)`, `bank 1.5% (262)`, `supermarket 1.2% (211)`.

### Fixed
- **Drive Mode launch corridor clearance & synced WebGPU RTP asset (`tools/taipei/street_config.json`, `tools/taipei/street_detail.py`, `assets/taipei/taipei_city.rtp`):** Added declarative `drive_spawn_clearances` keeping static lane vehicles, scooters, and parked ambulances clear of the Ren'ai Blvd Drive Mode launch corridor (`x=44.20, z=11.20`), and synced `assets/taipei/taipei_city.rtp` from `build/taipei/taipei_city.rtp`.

## [0.34.0] - 2027-01-02

### Added
- **12 new reusable Taipei 3D street-prop units (`tools/taipei/prop_library.py`, `assets/props/` — now 56 units, 12,610 unique tris):**
  - `tree_palm_taipei.obj` (7.8 m Royal Palm with 10 arched fronds), `tree_camphor_tall.obj` (8.2 m upright boulevard Camphor), `scooter_row_taipei.obj` (lean 4-scooter curb bay, `3.2 × 1.5 m`, nose `+Z`, taillights `-Z`), `shop_awning_unit.obj` (4.8 m striped retractable storefront awning), `storefront_sign_horiz.obj` (4.2 × 0.85 m framed fascia signboard), `postbox_taipei.obj` (red/green twin Chunghwa Post mailbox), `park_bench_taipei.obj` (1.8 m wood-slat & cast-iron bench), `park_pavilion_unit.obj` (5.2 m octagonal Taiwanese park gazebo), `street_barrier_rail.obj` (3.0 m pedestrian sidewalk guardrail), `suv_van_taipei.obj` (4.6 m compact SUV/van), `rooftop_hvac_unit.obj` (3.6 × 2.4 m chiller & twin cooling fans), and `park_lamp_globe.obj` (3.8 m dual-globe park/riverside lamp).
- **4 new iconic Taipei viewpoints (`assets/scenes/taipei_views.json` — now 29 official views):**
  - `taipei_renai_roundabout` (Ren'ai Rd Sec. 4 & Dunhua S Rd Grand Boulevard), `taipei_zhongxiao_east` (Zhongxiao E Rd Sec. 4 shopping corridor), `taipei_minsheng_fujin` (Minsheng Community / Fujin St leafy residential street & park gazebo), and `taipei_civic_blvd` (Civic Boulevard elevated expressway viaduct canyon).
- **Authentic Taipei road markings & architectural details (`src/io/ground_gen.cpp`, `src/io/proc_mesh.cpp`):**
  - Added Taipei white rectangular scooter waiting boxes (`機車停等區`) ahead of crosswalks, green marked residential pedestrian walkways (`標線型人行道`) along `cls == 1` alleys, and 2F architectural belt cornices on LOD 0 buildings (`h >= 7.5 m`).

### Changed
- **Upgraded daytime facade materials & botanical/vehicle prop geometry (`tools/taipei/materials.py`, `tools/taipei/prop_library.py`):**
  - Upgraded `_gen_window_grid()` to realistic daytime sky-reflecting blue-slate glass (`lit_prob = 0.015`, preserving `map_Ke` twilight/night masks) and added clearcoat `Ks`/`Pr` on `taipei_modern_white` and `taipei_commercial`.
  - Replaced smooth radial ellipsoid foliage normals with flat-faceted jittered icosahedron clumps (`_add_foliage_clump`) across `tree_canopy_unit.obj` (13 clusters), `tree_camphor_tall.obj` (9 clusters), and `planter_hedge_unit.obj` — eliminating smooth "balloon/snowman" shading while cutting tree BLAS tris ~3×.
  - Added `_add_trapezoid_x()` sloped hoods and raked-windshield cabins to `sedan_taxi_taipei.obj`, `sedan_car_taipei.obj`, and `suv_van_taipei.obj`; replaced the 1,116-face merged `scooter_row_taipei.obj` with a lean ~320-face generator.
- **Asset stats & performance recovery (`tools/taipei/street_detail.py`, `tools/taipei/street_config.json`, `src/io/proc_mesh.cpp`):**
  - Precomputed river AABBs & segment vectors (`_RIVER_CACHE`) and replaced `math.hypot()` hot-path calls with squared-distance comparisons in `inside_building`, `in_any_apron`, `in_any_carriageway`, and `corridor_grid` (`street_detail`: **`42.51 s → 35.40 s`**).
  - Tightened angular/distance prop culling (`ang_thresh = 0.0072f / q_inst`, `diag < 0.040 && d > 2.2`, `d > 9.5 && diag < 0.12`, leaving dynamic bilingual street sign rules unchanged) — cutting `taipei_dome` from **`62.05 s → 37.98 s`** (`-39%`, `inst=8,071`).
  - Rebuilt `build/taipei/taipei_city.rtp` & `assets/taipei/taipei_city.rtp` (`43.78 MB → 14.76 MB`, `125,952` bld, `326,889` prop_inst) and `assets/taipei/taipei_city.rtb` (`67.32 MB → 19.24 MB`, `577,968` tri, `9,115` inst).

### Fixed
- **Sidewalk Moiré, inner-median red curb stripes & crosswalk curb overlap (`src/io/ground_gen.cpp`):**
  - Upgraded sidewalks to anti-aliased `0.60 m` Taipei granite slabs (`j_fade` attenuation), skipped inner-median red curbs on divided `oneway && cls >= 3` carriageways, toned urban lot stone (`142 → 136` with subtle paver variation), and masked `PreJunc` crosswalk discs into `strip_owner = 0xFFFFu` before Layer `3C` so red/white curbs stop crisply outside crosswalks.
- **Boulevard storefronts, narrow-alley awnings & solid-footprint collision clearance (`tools/taipei/street_detail.py`):**
  - Fixed `corridor_grid` clearance measurement from road centerline to curb edge (`hw_r + 0.18`), widened edge length range (`0.035..0.60`) with dual samples on long blocks, and added flush wall-mounted `shop_awning_unit.obj` / `storefront_sign_horiz.obj` fallback for narrow streets (e.g., Dihua St).
  - Added metric `solid_grid` (`cell=0.12`, exact `(x, z, r)` check) preventing trees inside storefront arcades and buses clipping corner utility boxes or crosswalks (shifting stop-line buses behind stop bars).
  - Moved `scooter_row_taipei.obj` outside carriageway curbs with street-facing taillights, tightened park camera clearance (`0.20 → 0.06`), and tuned `tree_spacing_m.full` (`26 → 30 m`).

## [0.33.1] - 2027-01-02

### Fixed
- **Disable mobile long-press haptic vibration on Web preview buttons (`web/src/styles.css`, `web/src/controls.js`, `tools/bench_web.mjs`):**
  - Added non-passive `touchstart`/`touchmove`/`touchend`/`touchcancel` `preventDefault()` + `contextmenu` suppression + pointer capture (`lostpointercapture` / `blur` cleanup) and multi-touch active-ID tracking with `.rt-dt-active` feedback on `[data-drv-hold]` touch driving buttons.
  - Added `-webkit-touch-callout: none`, `user-select: none`, and `-webkit-tap-highlight-color: transparent` across `.rt-drive-hud`, `.rt-drive-chip`, and `.rt-dt-btn`.
  - On coarse-pointer/touch devices, moved native `title` attributes on stage buttons to `aria-label` so Android Chrome never triggers vibrating long-press native tooltips while preserving normal tap clicks and desktop hover tooltips.
- **Fixed-width Drive Mode dashboard preventing horizontal jitter (`web/src/styles.css`, `web/src/app.js`, `tools/bench_web.mjs`):**
  - Locked `.rt-drive-hud` to `356px` (`316px` on `<= 520px` screens) with `tabular-nums`, fixed-width `3ch` speedometer, `30px` gear badge, `48px`/`44px` camera chip, `12ch`/`11.5ch` G-force readout, and `flex-shrink: 0` wheel/pedal bars.
  - Formatted signed G-force with fixed-width signs (`G +0.0/+0.0` vs `G -1.2/+0.4`, clamping `-0.0` to `+0.0`).
  - Added Chrome WebGPU E2E assertions verifying `touchstart` `defaultPrevented === true` on `[data-drv-hold="gas"]` and constant Drive HUD width (`< 0.5 px` variance) across idle, forward, and reverse states.

## [0.33.0] - 2027-01-02

### Added
- **Flip Car upright recovery button & `U` hotkey (`src/physics/vehicle_3d.{h,cpp}`, `src/wasm/wasm_api.cpp`, `src/platform/`, `src/main.cpp`, `web/src/`):**
  - Added `Vehicle3D::flip_upright()` (SSOT across desktop C++ & Wasm `rt_drive_flip`): preserves horizontal position & heading, probes directly beneath the car (safe under viaducts/overpasses), drops gently onto all 4 wheels, and zeroes velocities/steering/wheel spin.
  - Added `Flip Car (U)` button in desktop UI panel + `U` hotkey (`Key::U` on Linux/Win32) and `Flip` chip button + `U` hotkey inside the WebGPU Drive Mode HUD.
- **Automatic low-latency Drive Mode render defaults (`src/main.cpp`, `web/src/{markup.html,backend_webgpu.js,app.js,boot.js,controls.js}`):**
  - Entering Drive Mode automatically saves the current settings and switches to **`Max Bounces = 1`** and **`Temporal Reproject = Off`** (no ghosting/trails while driving), restoring the previous settings cleanly when exiting Drive Mode.
  - Added a `Reproject` toggle checkbox next to `60 FPS` in the WebGPU toolbar for full parity with desktop `Temporal Reproject`.

### Fixed
- **Adaptive blueprint LOD & 3-ring Ground-Detail clipmap updates in Drive Mode (`src/main.cpp`, `src/wasm/wasm_api.cpp`, `web/src/{app.js,boot.js,wasm_bridge.js,backend_webgpu.js}`):**
  - Desktop (`src/main.cpp`): stop forcing `cam_changed = true` every frame when parked in Drive Mode, keep background Ground-Detail draft/fine upgrades running while driving, and allow background Adaptive Blueprint LOD rebuilds during Drive Mode (`1.2 u` moving / `0.6 u` street-settled threshold).
  - Web (`web/src/boot.js`, `app.js`, `wasm_bridge.js`): fixed three compounding bugs that kept LOD and Ground-Detail frozen in Drive Mode — removed the `!state.driveInFlight` gate that blocked every tick, stopped passing `navigating = true` to `wasmStepLod()`, and cleared `_drvLodCenter` on Drive entry/reset instead of initializing `_drvLodPos` to the spawn point. Added draft-first/fine-when-slow 3-ring scheduling, map-edge no-op guard (`_drvGndNoopXZ`), and `syncDriveDebugStats()`.
  - Wasm SSOT (`src/wasm/wasm_api.cpp`): added street-altitude XZ threshold (`0.75 u` when `eye.y < 1.5`) and vertical delta check (`dy >= 0.45`) to `rt_scene_step_lod`.
  - WebGPU (`web/src/backend_webgpu.js`): cached `lastDyn` and re-uploaded the dynamic vehicle mini-BVH inside `rebuildGeo()` so the car mesh never flickers or disappears during city LOD rebuilds.
- **Regression tests (`tests/test_cpu_tracer.cpp`, `tools/test_wasm.mjs`, `tools/bench_web.mjs`):**
  - Added Test 23h (`flip_upright` from upside-down orientation), Wasm Test 5 (`rt_scene_step_lod`, `rt_scene_step_ground_detail`, `rt_drive_flip`), and Chrome WebGPU E2E checks for Drive Mode LOD (`lodReady && detailLodTier === 0 && r0CoversCar && lodRebuilds >= 1`), Flip Car in-place check, and auto `bounces=1`/`reproject=false` + restore on exit.

## [0.32.1] - 2027-01-01

### Fixed
- **Automatic reverse gear engagement in 3D car driving physics (`src/physics/vehicle_3d.cpp`, `src/main.cpp`):**
  - Fixed a drivetrain ping-pong bug where `Vehicle3D::compute_forces()` swapped `drive_cmd = eff_brake` in Reverse and passed `drive_cmd` into `update_drivetrain()`, immediately triggering the Reverse → Gear 1 shift every substep. `update_drivetrain()` now evaluates gear selection from raw user pedals (`eff_throttle` / `eff_brake`) before mapping effective drive/brake commands and sets `last_throttle_`/`last_brake_` to the mapped commands so brake lights turn off and white reverse lamps glow while backing up.
  - Enabled direct transitions from any forward gear (`>= 1`) into Reverse once nearly stopped (`fwd_speed < 0.15 m/s`, `!handbrake`, `raw_brake > 0.25`, `raw_throttle < 0.05`) and added a soft redline rev limiter for Reverse & 6th gear.
  - Changed `Vehicle3D::spawn_on_ground()` warm-settle to use `handbrake` instead of `brake` and explicitly reset gear, cooldown, RPM, pedals, and wheel spin after settling so the car always spawns stationary in Gear 1.
  - Guarded desktop arrow-key camera look and `+/-` zoom in `src/main.cpp` with `if (!drive_mode)` so holding Down Arrow to reverse does not fight the Drive Mode camera.
- **Reverse regression tests (`tests/test_cpu_tracer.cpp`, `tools/test_wasm.mjs`, `tools/bench_web.mjs`):**
  - Added Test 23g verifying spawn in Gear 1, reverse engagement & movement, reverse rev limiter, Reverse → Forward recovery, and Gear 2+ → stop → Reverse transition.
  - Added reverse checks in Wasm Test 5 (`tools/test_wasm.mjs`) and Chrome WebGPU Drive Mode E2E (`tools/bench_web.mjs`).

## [0.32.0] - 2027-01-01

### Added
- **Double-precision 6-DOF 3D car physics engine & starter Taipei driving gameplay (`src/physics/`, `src/wasm/wasm_api.cpp`, `src/main.cpp`, `web/src/`):**
  - Created zero-dependency `src/physics/` (`rigid_body_3d`, `collision_world_3d`, `scene_collider`, `vehicle_3d`, `vehicle_mesh`) modeled after `Digging-Game-4`'s 4-phase adaptive double-precision rigid-body loop (`ResetForces -> ComputeForces -> GetMaxSafeDt -> UpdateVelocity -> UpdatePosition -> ResolveHullCollisions`) with body-frame Euler gyroscopic coupling and unit-quaternion orientation.
  - Calibrated to real 2024 2.0L Turbo AWD sport-sedan specs (BMW 330i xDrive / Genesis G70 class): `1540 kg`, inertia `{2450, 2680, 560}` kg·m², `52.2% / 47.8%` weight distribution, `380 N·m / 256 hp` turbo torque plateau, 6-speed auto (`35/65` AWD), `225/45R18` UHP Pacejka combined-slip tires with friction ellipse & low-speed regularization, `1.45/1.55 Hz` flat-ride suspension with `1:2.1` bump/rebound damping & anti-roll bars, Ackermann speed-sensitive steering, `Cd·A = 0.60`, `65/35` brakes with **4-channel ABS**, and 12-probe 3D hull collision solver.
  - **Measured Test 23 benchmarks:** `front = 52.2%`, **`0–100 km/h = 6.27 s`**, **`100–0 km/h ABS = 39.1 m`**, braking dive `-3.16°`, cornering roll `2.16°`, `454` tris / `293` BVH nodes.
  - Added **zero-extra-binding dynamic mini-BVH rendering** across CPU (`cpu_tracer.cpp`), OpenGL 4.3 (`gfx_gl.cpp`, `shader_sources.h`, `gpu_tracer.cpp`), and WebGPU (`backend_webgpu.js`) using a reserved tail slice of existing `tri_geom`/`tri_shade`/`bvh`/`mats` buffers (strictly `8` storage buffers, `< 0.05 ms` partial upload, zero city re-upload).
  - Exposed `rt_drive_*` Wasm SSOT exports (`initMem=2MB`, strictly `3` WASI imports, `exports=91`), desktop Drive Mode (`V` toggle, `WASD/Arrows`, `Space` drift, `Tab` `Chase/Hood/FPV/Orbit` cameras, `R` reset, bottom-center telemetry HUD), and WebGPU Drive Mode (`DRV` button, `.rt-drive-hud`, mobile touch pedals, smart `250 m` LOD deferral keeping `59.9 FPS` smooth physics in Taipei City).
  - Added Test 23 (`tests/test_cpu_tracer.cpp`), Wasm Test 5 (`tools/test_wasm.mjs`: `19 km/h`, gear 2, 4 wheels grounded), and Chrome WebGPU Drive Mode E2E test (`tools/bench_web.mjs`: `34.1 km/h`, `59.9 FPS`, `CLEANUP_REMAINING=0`).

## [0.31.0] - 2027-01-01

### Added
- **Taipei Downtown First-Person View (FPV) city tour (`tools/taipei/gen_fpv_tour.py`, `assets/scenes/taipei_fpv_tour.json`):**
  - Deterministic stdlib-only generator building a continuous `1.45 km` street-level loop along real OSM centerlines: Ren'ai Rd Sec. 4 → Shifu Rd past Taipei City Hall & Taipei 101 → Xinyi Rd Sec. 5 (featuring `v0.30.0` dynamic bilingual cantilever street signs) → Songzhi Rd skyscraper canyon under the skybridge.
  - Uses smooth circular corner fillets (`14 m` radius), per-leg right-hand travel-lane offsets (`+5.5 m` Ren'ai Blvd, `+4.5 m` Shifu/Xinyi/Songzhi), triangulated terrain height sampling (`2.2 m` eye height), curvature-based braking/acceleration `speed_scale`, and an iterative Catmull-Rom 3D obstacle audit covering buildings, street props, and elevated skybridge piers (`final_bld_hits=0`, `final_prop_hits=0`, `final_pier_hits=0`).
  - Rendered to a smooth 32 s / 20 fps / `640×360` / 16 SPP / 6-bounce MP4 (`build/videos/taipei_fpv_tour.mp4`, `23.66 MB` master; `8.4 MB` web stream) on Intel Iris Xe OpenGL 4.3 compute.
- **GitHub Pages Demo Videos gallery (`web/videos.html`, `web/videos/`, `web/src/markup.html`, `web/src/styles.css`):**
  - Added a zero-CDN, self-contained HTML5 theater player page showcasing all 5 path-traced tours (`taipei_fpv_tour`, `taipei_wenhu_line`, `taipei_elevated_route`, `taipei_tour`, `showcase_tour`) with fast-start H.264 MP4s (`24 MB` total), poster thumbnails, playback speed (`0.5×–2×`), loop toggle, `←`/`→` prev/next controls, URL hash deep-linking, MP4 downloads, and camera script JSON links.
  - Added a standalone-only **Demo Videos** pill link in `web/index.html` (hidden when `data-rt-mode="embed"` so `web/blogspot-embed.html` stays self-contained).

## [0.30.0] - 2027-01-01

### Added
- **Zero-reset deferred world-space hover-only road highlight (`src/tracer/shader_sources.h`, `src/tracer/gpu_tracer.cpp`, `web/src/backend_webgpu.js`, `src/gfx/gfx*.{h,cpp}`, `src/main.cpp`, `web/src/controls.js`, `web/src/overlay.js`):**
  - OpenGL 4.3 (`build_sparse_present_frag_shader`) and WebGPU (`WGSL_DISP`) pack an `is_decal` LSB into `depth_buf` and composite hovered road highlights directly in the display/present pass with 3D shadow/occlusion modulation and Ring 0/1/2 `w_rem *= (1.0 - fade)` masking parity.
  - Highlights appear only when hovering a road (no road names painted on asphalt) with zero progressive path-tracing accumulation resets.
- **Exact 3D BVH+TLAS primary-ray occlusion for road hover picking (`src/scene/scene.{h,cpp}`, `src/ui/nav_overlay.{h,cpp}`, `src/wasm/wasm_api.cpp`, `web/src/wasm_bridge.js`, `web/src/overlay.js`, `tests/test_cpu_tracer.cpp`, `tools/bench_web.mjs`):**
  - Added shared C++23/Wasm `Scene::raycast_primary` (supporting interleaved triangles and Wasm split `tri_geom_cache`/`tri_shade_cache`) plus per-`hw_class` half-width matching in `RoadLabelIndex::pick_road_at_world_xz` and coalesced async `wasmPickRay` (`rtPickSeq`).
  - Roads highlight only when directly hovered without obstruction by buildings, viaducts, 3D sidewalks, trees, vehicles, poles, or sky.
- **Refined real-life Taipei 3D street-name signs with dynamic bilingual atlas (`tools/taipei/prop_library.py`, `tools/taipei/street_detail.py`, `assets/props/*.obj`, `assets/taipei/taipei_city.{rtp,rtb}`, `src/io/proc_mesh.cpp`, `src/ui/nav_overlay.{h,cpp}`, `src/tracer/gpu_tracer.cpp`, `web/src/backend_webgpu.js`):**
  - Upgraded traffic-signal cantilever arm with double-sided LED backlit aluminum lightbox (`street_sign_blade.obj` + `street_sign_face.obj`, `1.90 m × 0.50 m` at `5.00 m` clearance, cross street) and sidewalk street-light poles with projecting double-sided reflective sign (`street_lamp_sign_frame.obj` + `street_lamp_sign_face.obj`, `1.00 m × 0.36 m` at `3.15 m` height on twin stainless collars, current street).
  - Driven by a shared C++23/Wasm 64-slot `256×64` dynamic bilingual sign atlas (`ensure_street_sign_atlas`, `find_road_for_sign`, `assign_street_sign_instances`, `abbreviate_taipei_road_en`), rasterized via Win32 GDI on Windows, `font8x8` on Linux, and Canvas2D + partial `writeTexture` on WebGPU, with matched sign-face culling parity in `src/io/proc_mesh.cpp`.

## [0.29.1] - 2027-01-01

### Fixed
- **Prevent long-touch browser context menus & text selection on Web preview (`web/src/styles.css`, `web/src/controls.js`, `tools/bench_web.mjs`):**
  - Added `-webkit-touch-callout: none`, `-webkit-user-select: none`, `user-select: none`, and `-webkit-tap-highlight-color: transparent` (scoped under `.rt-app`) on `.rt-stage`, `.rt-canvas`, `.rt-speed-hud`, and `.rt-road-pin`, plus `touch-action: none` on `.rt-canvas`.
  - Suppressed `contextmenu` (capture phase), `selectstart`, and `dragstart` across `.rt-stage`, and called `preventDefault()` on non-passive `touchstart` on `canvas` and `roadLabelsEl` (leaving `.rt-speed-hud` buttons clickable on mobile).
  - Added automated `contextmenu` prevention & `userSelect: "none"` assertions in `tools/bench_web.mjs`.

## [0.29.0] - 2027-01-01

### Added
- **Visual compass rose, 3D-road-oriented tilted labels, and interactive hover road highlighting (`tools/taipei/build_road_labels.py`, `assets/taipei/road_labels.json`, `src/ui/nav_overlay.{h,cpp}`, `src/ui/ui.{h,cpp}`, `web/src/{markup.html,styles.css,overlay.js,app.js,controls.js}`):**
  - Upgraded `assets/taipei/road_labels.json` to **v2**: 6-int anchors `(nid, hw, x100, z100, tx100, tz100)` with local unit road tangents + RDP-simplified (`4 m` tolerance) per-way centerlines `lines` (`5,865` unique bilingual names, `33,490` anchors, `16,702` ways / `52,602` pts, `1647.6 KB` raw / `578.6 KB` zlib).
  - **Compass dial:** Web preview upgrades the HUD card to a `44×44` inline SVG compass rose (`N`/`E`/`S`/`W` ticks & labels + rotating red/white needle + pivot hub); C++ desktop renders a matching vector compass dial inside the top-right HUD card via new `ui_draw_tri` and `ui_draw_line` primitives.
  - **3D-perspective-tilted road labels:** Both Web and C++ project local road tangents (`±0.25` world units) through the camera frustum so floating road names tilt naturally to match road orientation (kept upright, clamped to `[-78°, 78°]`).
  - **Hover road highlighting:** Hovering a road pin highlights the pin in gold/amber and renders its full near-plane-clipped (`zc >= 0.25`) centerline polyline in layered amber glow (`<canvas class="rt-road-hl">` on Web with drag/wheel forwarding through `roadLabelsEl`; rotated OBB hit-testing + 2-pass `ui_draw_line` on C++ desktop).

### Changed
- **Deduplicated navigation & overlay core via C++23→Wasm SSOT (`src/ui/nav_overlay.{h,cpp}`, `src/wasm/wasm_api.cpp`, `web/src/overlay.js`, `Makefile`):**
  - Moved TWD97↔WGS84 conversion, heading/pitch, DEM sampling (`NavDemGrid`/`NavGroundSampler`), `RoadLabelIndex` v2 JSON parsing (including `\uXXXX` UTF-8 decoding), 19-road offline fallback, nearest-road lookup, perspective label tilt projection, and near-plane-clipped highlight projection into shared C++23 compiled into `build/rt_core.wasm` (**358,336 B** raw / **137,633 B** zlib, still **3 WASI imports**, `initMem=2 MB`).
  - Exposed `rt_nav_*` exports in `src/wasm/wasm_api.cpp` and slimmed `web/src/overlay.js` into a thin DOM/Canvas2D presenter with zero duplicated math.
  - **Measured verification:** `make check` (`ALL CHECKS PASSED`, `jobs=8`, `54 s`), `test_wasm.mjs` `NAV load=13.4 ms` (`anchors=33490`, `lines=16702`, `labels=12`, `hlSegs=39`), Chrome WebGPU Intel Iris Xe **Taipei Overview `62.8 FPS`**, **Taipei Street `68.5 FPS`** (`maxTilt=23.9°`, `hlPixelsOn=10745`, `hlPixelsOff=0`, Export `err=0`, `CLEANUP_REMAINING=0`).
- **Documented Wasm SSOT maintainability preference (`AGENTS.md`, `.agents/skills/maintain-docs-and-skills/SKILL.md`, `docs/ARCHITECTURE.md`):**
  - Added Standing Principle 8 in `AGENTS.md` (`3,925/4,096 B`), Standing Rule 4 in `maintain-docs-and-skills/SKILL.md`, and a dedicated section + updated module rows in `docs/ARCHITECTURE.md` (also removing stale WebGL 2 fallback references).
- **Extended deterministic test suites (`tests/test_cpu_tracer.cpp`, `tools/test_wasm.mjs`, `tools/bench_web.mjs`):**
  - Added tangent unit-length, polyline, tilted-label, and finite highlight-segment assertions in C++ Test 20 and Wasm Test 3, plus automated tilt-angle, hover-highlight pixel, and compass-rose screenshot compositing checks in `tools/bench_web.mjs`.

## [0.28.0] - 2027-01-01

### Added
- **Web preview fullscreen mode (`web/src/markup.html`, `web/src/styles.css`, `web/src/controls.js`):**
  - Added fullscreen button (`⛶`) in the top-right HUD bar and `F` hotkey using the Fullscreen API (`stage.requestFullscreen()` / `webkitRequestFullscreen()`) with a Blogspot-safe CSS pseudo-fullscreen fallback (`.rt-pseudo-fs`, `Esc` to exit) and `object-fit: contain` scaling.
- **Road name, position & direction HUD overlay in Web and C++ desktop (`tools/taipei/build_road_labels.py`, `assets/taipei/road_labels.json`, `web/src/overlay.js`, `src/ui/nav_overlay.{h,cpp}`, `src/ui/ui.{h,cpp}`, `src/platform/platform{,_linux,_win32}.{h,cpp}`, `src/main.cpp`, `tests/test_cpu_tracer.cpp`):**
  - Added `tools/taipei/build_road_labels.py` (`make taipei-road-labels`) generating compact spatially-deduplicated `assets/taipei/road_labels.json` (`5,865` unique Taipei road/bridge names, `33,490` anchors, `764.6 KB` raw / `244.6 KB` zlib) from existing OSM road data.
  - Web overlay (`O` hotkey, `HUD` button, `Overlay` checkbox): top-left glassmorphic card with inline SVG compass needle, cardinal/heading/pitch, world `(X, Y, Z)` + exact TWD97/TM2→WGS84 GPS (`lat°N, lon°E · Alt m`), wrapped bilingual nearest road + cross-street readout, and a pooled set of up to `12` altitude-adaptive, non-overlapping 3D-projected `.rt-road-pin` labels (lazy-fetched in standalone mode, major-road fallback offline).
  - C++ desktop overlay (`Key::O` / `Nav Overlay (O)` checkbox): `RoadLabelIndex` spatial hash + top-right HUD card + up to `10` non-overlapping 3D-projected ASCII road name pills using non-interactive `ui_draw_rect`/`ui_draw_text`/`ui_draw_badge` helpers.
  - Added C++ Test 20 verifying Taipei origin TWD97→WGS84 round-trip (`25.0478, 121.5170`), N/E/S/W heading cardinals, and `RoadLabelIndex` lookup.

### Changed
- **Inverted 1-finger touch rotation (`web/src/controls.js`):**
  - Inverted 1-finger drag rotation (`dx`/`dy` sign flipped for `pointerType === "touch"` only) while keeping mouse drag, 2-finger pan/pinch, and 3-finger speed drag unchanged.
- **Extended `tools/bench_web.mjs`:**
  - Added automated assertions for inverted touch rotation vs. mouse drag, fullscreen toggle ON/OFF, overlay visibility/GPS/road-name/pin checks, and wrapped-card screenshot compositing (`wasm_taipei_overlay.png`).

## [0.27.0] - 2027-01-01

### Added
- **C++23 WebAssembly SSOT core (`src/wasm/wasm_api.cpp`, `web/src/wasm_bridge.js`, `Makefile`, `tools/build_web.py`):**
  - Compiled the native C++23 core (`deflate.cpp`, `png_loader.cpp`, `ground_gen.cpp`, `proc_mesh.cpp`, `rtb_loader.cpp`, `rtp_loader.cpp`, `bvh.cpp`, `camera_script.cpp`, `scene.cpp`) to `wasm32-wasi` via the existing Zig Clang 22 toolchain (`make wasm` → `build/rt_core.wasm`, `-O3 -fno-exceptions -fno-rtti -msimd128 -mbulk-memory -mnontrapping-fptoint -msign-ext -flto -mexec-model=reactor -Wl,-z,stack-size=1048576 -Wl,--gc-sections -Wl,--strip-all -Wl,--initial-memory=2097152 -Wl,--max-memory=2147483648`).
  - Minimal 3-import WASI surface (`fd_close`, `fd_seek`, `fd_write`), zlib-9 compressed and base64-inlined into both `web/index.html` and `web/blogspot-embed.html` (`~114 KB` compressed, zero CDN/external requests).
  - Runs all heavy `RTB1`/`RTP1`/`RTG1` decoding, 125k-building adaptive multi-LOD, 8-bin SAH BVH/BLAS/TLAS, C++ SIMD hot/cold `GpuTriGeom` (48 B) + `GpuTriShade` (64 B) splitting, and 3-ring ground detail rasterization off the main thread in an inline **Blob Web Worker**, while keeping synchronous `CameraScript` parse/eval/export on a lightweight 2 MB main-thread instance.
  - Added `#ifndef __wasm__` guards around `<thread>`, `<filesystem>`, and `<fstream>` across `src/io/` and `src/scene/` with zero native Linux/Windows behavior change.
- **Deterministic zero-dependency verification tools (`tools/test_wasm.mjs`, `tools/bench_web.mjs`):**
  - `tools/test_wasm.mjs` (`make test-wasm`, integrated into `make check`) verifies allowed WASI imports, `CameraScript` export/parse/eval round-trip (`< 1e-4`), `RTP1` overview + street LOD rebuild, C++ SIMD `TriGeom`/`TriShade` split, 3-ring `2048px` ground detail, and linear memory bounds (`dMem=0.4 MB`, peak `~810 MB`).
  - `tools/bench_web.mjs` (`make test-web`) uses a WSL2-safe HTTP-injector harness (no CDP port forwarding required) with early `GPUDevice` `uncapturederror` hooks, preset smoke tests, Taipei `RTP1` overview & street replay benchmarks, optional PNG screenshots, export round-trip check, and PowerShell `-EncodedCommand` process-tree cleanup (`CLEANUP_REMAINING=0`).

### Changed
- **WebAssembly memory & ground rasterizer optimizations (`src/wasm/wasm_api.cpp`, `src/io/ground_gen.cpp`):**
  - Releasing prior `tri_geom_cache`, `tri_shade_cache`, `triangles`, `bvh_nodes`, and `instances` before `rebuild_adaptive_lod()` drops peak Wasm heap from `1,001.9 MB` → `810.1 MB` (`0.4 MB` rebuild delta).
  - Replaced per-pixel `std::hypot()` with squared-distance early-out (`seg_dist_sq`) + `std::sqrt()` in `ground_gen.cpp` (`R0 2048px`: `739 ms` → `579 ms`, `-22%`).
  - **Measured performance:** Node Wasm `compile=1.64 ms`, `RTP1` load+LOD+BVH+split `2,662.5 ms` (**1.78× faster** than JS `4,732 ms`), street LOD rebuild `1,597.3 ms` (**1.16× faster** than JS `1,857 ms`); Intel Iris Xe Chrome WebGPU **Taipei Overview `59.9 FPS`** (`1,034,489` tri), **Taipei Street `62.8 FPS`** (`1,044,819` tri, `T0..2 2048px`), Export→Replay `err=0`, `0` console/page/GPU errors.

### Removed
- **Dropped WebGL 2 fallback & ~2,550 lines of duplicated JS (`web/src/rtp_loader.js`, `web/src/ground_detail.js`, `web/src/backend_webgl2.js`):**
  - Streamlined the web preview to **WebGPU-only** with a clear browser requirement message when `navigator.gpu` is unavailable, removing `GLSL_*` string injection from `tools/build_web.py`, `DATA_TEX_W` from `math_bvh.js`, the interleaved `rt_scene_tris_ptr` / `split_for_webgpu` Wasm branch, and ~2,550 lines of duplicated JS loaders/camera math.

## [0.26.2] - 2027-01-01

### Added
- **Export & replay camera position JSON in Web and C++ (`src/scene/camera_script.{h,cpp}`, `src/platform/platform{,_linux,_win32}.{h,cpp}`, `src/main.cpp`, `tests/test_cpu_tracer.cpp`, `web/src/camera_script.js`, `web/src/controls.js`, `web/src/obj_loader.js`, `web/src/app.js`, `web/src/markup.html`):**
  - Added `serialize_camera_snapshot_json()` / `write_camera_snapshot_json()` in C++ and `buildCameraSnapshotJson()` in Web emitting standard `version: 1` CameraScript JSON (single keyframe with `preset`, optional `scene_file` / `fallback_scene_file`, `bounces`, `ground_res`, `tri_budget`, normalized `sun`, `sky`, `sun_direct`, `haze`, `exposure`, and `camera` orbit pose/FOV).
  - Added **Export Cam** button + `C` hotkey in both C++ desktop (`camera_<preset>_<timestamp>.json` + panel status message) and Web preview (instant file download + clipboard copy + toast feedback).
  - Upgraded Web `.json` replay (`applyLoadedCameraScript`) to switch scenes automatically (including deferring replay until async `taipei_city.rtp` finishes loading), restore `bounces` & lighting, stay paused on single-keyframe bookmarks (`duration === 0`), and refresh adaptive LOD & 3-ring ground detail immediately.
  - Added C++ round-trip assertion in Test 16 (`tests/test_cpu_tracer.cpp`) and verified Web export → replay round-trip in headless Chrome (`ok: true`, `scriptPlaying: false`, `CLEANUP_REMAINING=0`).

## [0.26.1] - 2027-01-01

### Added
- **Touchscreen Move Speed controls (`web/src/markup.html`, `web/src/styles.css`, `web/src/app.js`, `web/src/controls.js`):**
  - Added compact on-canvas top-right speed pill (`−` / preset readout cycling `Walk 0.25×` → `Street 1.50×` → `Cruise 5.00×` → `Skyline 18.00×` / `+`) with transient toast feedback, scoped strictly under `.rt-app` for Blogspot safety.
  - Added 3-finger vertical drag (`3F↕`) to scale `moveSpeed` smoothly (`0.02×..50×`) without shifting the camera, and updated pinch-forward dolly and street-level 2-finger pan to scale directly with `moveSpeed`.

### Fixed
- **Full 125,952-building Taipei City (`RTP1`) in Web preview (`web/src/rtp_loader.js`, `assets/taipei/taipei_city.rtp`, `src/scene/scene.cpp`, `web/src/obj_loader.js`, `web/src/app.js`, `web/src/controls.js`, `web/src/boot.js`, `web/src/markup.html`, `tools/build_web.py`):**
  - Root cause: Web preview loaded the statically baked `--profile showcase` `assets/taipei/taipei_city.rtb` (`~27k` buildings) instead of the full `125,952`-building parametric `taipei_city.rtp` blueprint (`13.43 MB`, `13,775` sweeps, `18,702` piers, `61` open-air MRT stations, `230,576` street props) used by C++.
  - Published `assets/taipei/taipei_city.rtp` (and added it to C++ `kRtpCandidates`), implemented zero-dependency flat typed-array `RTP1` decoding, C++-parity procedural multi-LOD generators (`terrain_dem`, `building` ear-clipping/OBB/crowns, `sweep` Catmull-Rom LOD 0/1/2, quantized `pillar`/`station` BLAS caches, angular-size prop culling, binary-search `tri_budget` solver), and an iterative zero-GC 8-bin SAH BVH/BLAS/TLAS builder (`web/src/rtp_loader.js`).
  - Added idle `stepBlueprintLod` refresh on camera movement/rotation (`1.86 s` street-level rebuild in V8) and `.rtp` file drag-and-drop/picker support; falls back cleanly to `taipei_city.rtb` if `.rtp` is unavailable.
  - Verified on Intel Iris Xe Chrome WebGPU (`1280×720`, 6 bounces, `0` GPU errors): initial load `4.73 s`, **Taipei Overview** `16.68 ms` (`60.0 FPS` settled) / `16.18 ms` (`61.8 FPS` moving, `1,034,489` tris), **Taipei Street** (`zhongshan_nanjing`, `1,053,756` tris, `1,718` insts, `T0..2 2048px`) `17.46 ms` (`57.3 FPS` settled) / `17.53 ms` (`57.1 FPS` moving).
- **Infinite forward dolly on touchscreen pinch & scroll wheel (`web/src/controls.js`, `src/scene/scene.cpp`):**
  - Root cause: both Web 2-finger pinch / `zoomCamera()` and C++ `OrbitCamera::zoom()` hard-clamped `distance = max(0.2, ...)` without dollying `target` forward, and 2-finger pinch did not update `state.lastMoveAt`.
  - Replaced hard clamp with seamless forward dolly along `forward()` past `MIN_DIST = 0.2` (Web `dollyZoomByRatio` + C++ `OrbitCamera::zoom`), guarded `setPointerCapture()` against synthetic/unsupported pointer errors, and verified both 2-finger pinch (`advanceForward = 1.63 u`) and wheel zoom (`advanceForward = 1.352 u`) advance continuously past `distance = 0.2`.

## [0.26.0] - 2027-01-01

### Added
- **Full C++ quality parity in WebGPU / WebGL 2 preview (`web/src/ground_detail.js`, `web/src/backend_webgpu.js`, `web/src/backend_webgl2.js`, `web/src/obj_loader.js`, `web/src/app.js`, `web/src/boot.js`, `web/src/markup.html`, `web/src/styles.css`):**
  - Added `web/src/ground_detail.js` with `RTG1` decoder, bilinear DEM sampling, C++-parity sub-window Canvas 2D road rasterizer (Catmull-Rom 2D smoothing, sidewalks, granite curbs, red no-parking curb edges, white shoulders, double-yellow centerlines, white dashed lane dividers, Songshan Airport runway/taxiway markings, intersection clustering with emerald zebra crosswalks, stop bars, yellow tactile curb strips, and fine OSM bikeway edge lines), and exact 3-ring nested Ground-Detail clipmap planner (`R0: 2048px/150m`, `R1: 1536px/600m`, `R2: 1024px/2.2km`, rotation-invariant, progressive draft→fine refinement, clipmap HUD readout).
  - Wired all 3 clipmap ring textures (`detail_tex0/1/2`, `detail_rect0/1/2`, `detail_mat`) with `6%` `smoothstep` edge cross-fading and fine-to-coarse early-out across both WebGPU WGSL (bindings `9..11`, `192 B` uniform buffer, 256-byte row-aligned `writeTexture`) and WebGL 2 (units `7..9`, in-place `texSubImage2D`).
  - Auto-loads full real OSM `assets/taipei/taipei_city.rtb` in standalone HTTP/HTTPS mode when switching to Taipei City.
  - Upgraded Web preview `<canvas>` to native `1280×720` (`max-width: 1280px` standalone; `960px` Blogspot-safe embed).
- **WebGPU C++ performance parity & Adaptive 60 FPS mode (`web/src/backend_webgpu.js`, `web/src/controls.js`, `web/src/boot.js`, `web/src/markup.html`, `web/src/styles.css`):**
  - Split monolithic `112 B` triangles into hot `48 B` `TriGeom` (`@binding(2)`) and cold `64 B` `TriShade` (`@binding(12)`), reused a single `st[40]` stack inside `is_occluded()` (`st[48]` in `main()`), and merged duplicate `mt == 0` / `mt == 4` diffuse+NEE shadow paths into one `do_diff` block (pure-compute `Studio Spheres` `7.49 → 3.11 ms`, `2.41×` faster).
  - Ported C++ **Adaptive 60 FPS Sparse Pull-Push path tracing** (`WGSL_SPARSE_CLEAR`, `WGSL_SPARSE_REPROJECT` temporal depth reprojection, `WGSL_PULL_SSBO`, `WGSL_PULL`, `WGSL_PYR_BOTTOM` with `pack2x16float` `10,920 B < 16,384 B` baseline workgroup memory, `WGSL_PUSH`, stationary `>= 4×` Direct bypass, and `60 FPS` UI toggle) with `write`-only `rgba16float` ping-pong textures and `inFlight < 2` GPU queue backpressure.
  - **Intel Iris Xe hardware benchmark (`1280×720`, 6 bounces, `taipei_city.rtb`: `566,951` tris, `9,224` insts, `0` GPU validation errors):**
    - `Studio Spheres`: C++ Dense `2.92 ms` (`343 FPS`) / Sparse `2.59 ms` (`386 FPS`) | WebGPU Dense `10.75 ms` (`93 FPS`; compute-only `3.11 ms` / `322 FPS`) / Adaptive `10.65 ms` (`94 FPS`) | WebGL 2 `7.12 ms` (`140 FPS`).
    - `Taipei Overview`: C++ Dense `48.70 ms` (`20.5 FPS`) / Sparse `13.37 ms` (`74.8 FPS`, moving `112 FPS`) | WebGPU Dense `83.16 ms` (`12.0 FPS`) / Adaptive **`16.22 ms` (`61.7 FPS`, moving `18.11 ms` / `55.2 FPS`)** | WebGL 2 `92.37 ms` (`10.8 FPS`).
    - `Taipei Street` (`zhongshan_nanjing`, 3-ring `T0..2 2048px`): C++ Dense `117.01 ms` (`8.5 FPS`) / Sparse `12.82 ms` (`78.0 FPS`, moving `94.9 FPS`) | WebGPU Dense **`69.02 ms` (`14.5 FPS`)** / Adaptive **`17.05 ms` (`58.7 FPS`, moving `17.56 ms` / `56.9 FPS`)**.
    - `taipei_city.rtb` load: `1.24 s`; 3-ring street rasterization (`R0+R1+R2`): `214 ms` (vs. C++ `330–430 ms`).

### Fixed
- **WebGPU WGSL shader & `app.js` parity fixes:**
  - Aligned WGSL secondary-bounce emissive firefly clamp (`5.5` for `b > 0`), Russian Roulette (`b >= 2`, `0.10..0.95`), `u.dims.z > 0u` shadow sphere guard, near-first shadow BVH child sorting, and NaN/Inf radiance guard with C++ `src/tracer/shader_sources.h`.
  - Fixed `packRoughness()` stride bug in `web/src/app.js` (`state.mats[i*12 + ...]` → `i*16 + ...`).
  - Verified with `node --check`, automated Node.js `RTG1` + 3-ring clipmap + WGSL/WebGL2 parity check, Chrome headless WebGPU visual inspection (zero validation errors), and `make check`.

## [0.25.3] - 2027-01-01

### Fixed
- **3-ring nested Ground-Detail clipmap for smooth multi-distance road LOD (`src/scene/scene.{h,cpp}`, `src/scene/async_updater.cpp`, `src/tracer/shader_sources.h`, `src/gfx/gfx{,_gl}.{h,cpp}`, `src/tracer/gpu_tracer.cpp`, `tools/render_egl.cpp`, `src/tracer/cpu_tracer.cpp`, `src/main.cpp`, `web/src/backend_webgl2.js`):**
  - Replaced the single `detail_tex` slot (which dropped directly from `140 m` street detail to the `~14 m/px` global city atlas when standing near ground level) with `3` concentric nested clipmap rings active simultaneously: **Ring 0** (`150 m` radius, `2048px`, `alt < 0.80`), **Ring 1** (`600 m` radius, `1536px`, `alt < 3.50`), and **Ring 2** (`2.2 km` radius, `1024px`, `alt < 12.0`).
  - Added fine-to-coarse early-out sampling with `6%` `smoothstep(0.0, 0.06, e)` border cross-fading across GLSL compute/fragment shaders and the pure-C++ CPU tracer (1 texture fetch inside the inner 88% of each ring, zero hard seams across `0–2.2 km`).
  - Added progressive non-blocking draft-to-fine ring scheduling and active clipmap HUD readout (`Gnd: T0..2 2048px`).
  - Updated Test 15 in `tests/test_cpu_tracer.cpp` to assert all 3 concentric rings activate simultaneously at street level, preserve invariance on in-place rotation, and progressively deactivate when climbing in altitude.
  - Verified on Intel Iris Xe GL 4.30: all 9 shaders compiled/executed with zero GL errors (`--check-shaders`), 3-ring rasterization completes in `0.33–0.43s` total, and street-level boulevard renders (`zhongshan_3ring`, `xinyi_3ring`, `nanjing_long_3ring` @ `800×450`, `64 SPP`) show crisp lanes, crosswalks, and bike paths smoothly extending blocks down the avenue.

## [0.25.2] - 2027-01-01

### Fixed
- **City-wide elevated-MRT right-of-way building exclusion (`tools/taipei/build_city.py`):**
  - Added spatial segment grid `_RAIL_CORRIDOR_GRID` and polygon/edge distance exclusion `_building_blocks_elevated_rail()` (plus elevated rail blocking in `_build_infill_exclusion_cells()`), dropping `119` track-blocking buildings/station shells across 12 districts out of `125,952` while keeping flanking street buildings intact (`make taipei-full` `1m53.7s`).
- **Open-air sunlit procedural MRT station halls (`src/io/proc_mesh.cpp`):**
  - Lowered `generate_proc_station()`'s central deck slab below `u_guideway` rail strips so tracks stay visible through all 61 elevated Taipei MRT stations.
  - Added raised flanking side passenger platforms with accent safety edge strips and replaced opaque full-height `mat_glass` upper walls (which blocked sunlight and showed glowing office-window textures) with low exterior parapets, handrails, and `3.1 m` open-air daylight bays.

### Changed
- **Real front-cab Wenhu Line tracking & ATO curve slowdown (`tools/taipei/gen_wenhu_script.py`, `assets/scenes/taipei_wenhu_line.json`):**
  - Replaced hardcoded sweep line numbers with dynamic spatial chaining across all `108` `u_guideway` sweeps (`BR01→BR05`: `34.63 u`, `BR06→BR12`: `70.84 u`, `BR15→BR24`: `96.08 u`; `24.56 km` total, `211` checkpoints, `24` labeled stations).
  - Upgraded `SpatialBuildings` clearance audit to exact point-in-polygon + point-to-edge distance (eliminating AABB false positives such as BR19 Neihu `y=1.13 → 0.327`), riding at real cab eye height `y_deck + 0.034` straight through open-air station halls (`elev_bld_hits=0`, `audit_bumps=0`, `final_collisions=0`, `y=[0.160..0.695]`).
  - Added physics-based ATO curve slowdown via Menger curvature radius $R_i$ and a 2-pass backward braking / forward acceleration kinematic envelope (`speed_scale`: `0.240..1.150`, median `0.483`; `look_ahead`: `0.55..1.40 u` on tracks, `2.20 u` on tunnel flyovers).
  - Strengthened Test 19 in `tests/test_cpu_tracer.cpp` to verify continuous non-zero speed and genuine curve deceleration (`max_cruise_v >= 2.2 * min_cruise_v`; `wenhu_min_v=2.87`, `wenhu_max_v=13.31 u/s`).
  - Re-rendered and visually inspected full `build/videos/taipei_wenhu_line.mp4` (`720 f @ 20 fps`, `640×360 @ 16 SPP`, `25.38 MB`, `702.12 s` on Intel Iris Xe).

## [0.25.1] - 2027-01-01

### Changed
- **Exact end-to-end Wenhu Line (BR01–BR24) continuous showcase (`tools/taipei/gen_wenhu_script.py`, `assets/scenes/taipei_wenhu_line.json`):**
  - Added zero-dep generator chaining all 26 real OSM `u_guideway` sweeps (`BR01 Taipei Zoo → BR24 Nangang Exhibition Center`, `24.62 km`) plus surface tunnel alignments (Fuzhou Mountain & Songshan Airport / Dazhi Bridge) into 109 continuous checkpoints with all 24 stations labeled and single `afternoon_sun → golden_hour` lighting transition.
  - Added automated 3D clearance audit across 61 stations, `terrain.obj`, and 69,991 district buildings (`29` midpoint bumps, `0` final collisions).
  - Rendered and visually verified full end-to-end `build/videos/taipei_wenhu_line.mp4` (`36.0 s`, `720 f @ 20 fps`, `640×360 @ 16 SPP`, `24.05 MB`, `611.81 s` on Intel Iris Xe).
  - Updated Test 19 in `tests/test_cpu_tracer.cpp` (`wenhu_cps=109`, `wenhu_min_v=5.09 u/s`) and `tools/taipei/README.md`.

## [0.25.0] - 2027-01-01

### Added
- **Continuous multi-checkpoint arc-length camera paths (`src/scene/camera_script.{h,cpp}`, `web/src/camera_script.js`):**
  - Added `"checkpoints"` schema using centripetal Catmull-Rom ($\alpha = 0.5$) Barry–Goldman splines (`SplineMode::CentripetalCatmullRom`) with phantom/periodic endpoint handling, arc-length + `speed_scale`-weighted reparameterization (`32` steps/segment), global cosine-ramped start/end cruise velocity integral (`eval_continuous_progress()`), automatic `look_ahead` + `look_offset` framing (blending smoothly with optional explicit `target`), and run splitting only on explicit `cut` or `hold > 0`.
  - Mirrored full `"checkpoints"` support in `web/src/camera_script.js` so WebGPU/WebGL 2 plays continuous tours identically to native/CLI.
  - Added Test 19 (`tests/test_cpu_tracer.cpp`) verifying constant cruise velocity across unequal segments (`v_q1=1.000`, `v_cp=0.990`, `v_q3=1.002`), smooth start/end ease, and unbroken 15-checkpoint Wenhu Line playback under release and ASan+UBSan.
- **Wenhu Line continuous showcase (`assets/scenes/taipei_wenhu_line.json`):** Single unbroken 15-checkpoint route (`18.0 s`, zero stops/cuts) from Heping E. Rd / BR07 Liuzhangli through BR08–BR12, Songshan Airport & Dazhi Bridge flyover, BR15 Jiannan Rd (Miramar), and BR16 Xihu with afternoon-to-golden-hour lighting transition. Rendered and verified `build/videos/taipei_wenhu_line.mp4` (`432 f @ 24 fps`, `640×360 @ 16 SPP`, `15.64 MB`, `319.54 s` on Intel Iris Xe).
- **Live video-frame preview on dev dashboard (`tools/dev_dashboard.py`, `tools/live_preview.py`, `tools/render_cli.cpp`, `tools/render_video.py`):**
  - Auto-detected newest PPM frames under `build/video_frames/*/*.ppm` with mid-write fallback and `frames` unit label on `/` and `/live`.
  - Wired `--live-ppm` (default `build/live_preview.ppm`) into video renders with atomic frame+metadata updates and added `--sample-count` to `tools/render_video.py`.

## [0.24.0] - 2027-01-01

### Added
- **Adaptive 60 FPS sparse path tracing (`src/tracer/adaptive_budget.h`, `src/tracer/gpu_tracer.cpp`, `src/tracer/cpu_tracer.cpp`, `src/tracer/shader_sources.h`):**
  - Added closed-loop `AdaptiveRayBudget` controller targeting 60 FPS (`12%` headroom, `±7%` deadband) with 2D stratified `8×8` tile-coherent raygen (`compute_stratified_grid()`).
  - Replaced full-res `sparse_resolve` + `known_tex` with half-res `pull_ssbo`, hardware-bilinear premultiplied `pull`, single-workgroup shared-memory `pyr_bottom` (`<= 32×32`, `20×12` at `1280×720`), and fused `sparse_present` ACES tonemapping fragment shader (coalesced 128-bit `uvec4` SSBO reads; `3×3` IDW + `u_coarse` while accumulating, `5×5` IDW on direct bypass).
  - Added stationary Pull-Push pyramid bypass once `>= 4 × width × height` samples accumulate without camera motion (`(Direct)` readout in UI).
  - Added depth-tested `GL_R32UI` temporal reprojection (`g_first_hit_t` recorded via `imageAtomicMin`, double-buffered `sparse_ssbo[2]` + `depth_tex[2]`, forward-splatting 75% of previous known pixels on camera move; toggleable via `Temporal Reproject` UI checkbox).
  - Added 3-slot non-blocking `GL_TIME_ELAPSED` GPU timer ring (`src/gfx/gl_defs.h`, `src/gfx/gfx_gl.cpp`) driving `AdaptiveRayBudget` from true GPU time (eliminating VSync 60 Hz starvation).
  - Added persistent file+stderr logger (`src/platform/log.h`), numbered GLSL compile/link context diagnostics, `--check-shaders` / `--log` / `--profile <N>` / `--cam` CLI flags (`src/main.cpp`), and Test 18 (`tests/test_cpu_tracer.cpp`).

### Changed
- **GPU BVH & memory optimizations (`src/tracer/shader_sources.h`, `src/tracer/gpu_tracer.cpp`, `src/scene/async_updater.cpp`, `tools/render_egl.cpp`):**
  - Split `GpuTriangle` (`112 B`) into hot `48 B` `GpuTriGeom` (binding `2`) and cold `64 B` `GpuTriShade` (binding `7`), pre-split off-thread on `AsyncSceneUpdater`.
  - Double-buffered scene SSBOs and `detail_tex`, added `if (u_sphere_count > 0)` guards, compacted BVH stacks (`40` shadow / `48` primary) with near-first child ordering in `is_occluded()`, enabled unbiased Russian Roulette at `bounce >= 2`, and switched sparse pyramid targets to `RGBA16F`.
  - Measured Intel Iris Xe (`1280×720`, 6 bounces) benchmarks: Zhongxiao (`1.90M` tri) settled bypass `~5–6%` net overhead (`1.32 ms` present, `0.00 ms` pyramid, `~90%` dense throughput at 60+ FPS); Xinyi (`1.06M` tri) `66.7 FPS @ 34,816 rays/f` vs. dense `3.4 FPS`.

### Fixed
- **Ground-Detail LOD gating (`src/scene/scene.cpp`):** Removed `camera.distance` gates from `plan_ground_detail_update()` so tiers depend strictly on eye altitude.
- **Adaptive blueprint LOD triggers (`src/main.cpp`, `src/scene/scene.h`):** Triggered rebuilds on altitude/yaw changes (`lod_eye_pos`, `lod_fwd_xz`), not just horizontal target displacement.
- **Taipei `.rtp` discovery (`src/scene/scene.cpp`):** Probed `taipei/taipei_city.rtp` when launching `raytracer.exe` directly from `build/`.

## [0.23.0] - 2027-01-01

### Added
- **Adaptive centripetal Catmull-Rom curve smoothing (`src/io/proc_mesh.cpp`, `src/io/ground_gen.cpp`):**
  - Added `subdivide_smooth_polyline()` (`alpha = 0.5`, sharp-corner isolation `> 72°`, ramp-`y` clamping, zero extra triangles on straight `< 1.5°` segments) across `BoxDeck`, `UGuideway`, `Sidewalk`, `Wall`, and `Skybridge` sweeps at both `LOD 0` and `LOD 1` (replacing destructive stride-2 dropping at mid distance).
  - Added matching 2D `subdivide_road_2d()` in `rasterize_rtg_decoded()` for smooth AA curved ground roads, ramps, and riverside bikeways at street/mid LODs.
  - Added Test 17 in `tests/test_cpu_tracer.cpp` verifying straight (`18` tri), curved (`180` tri), sharp-corner (`12` tri), and `LOD 1` (`96` tri) sweeps under release and ASan+UBSan.

### Changed
- **Tangent-aligned OSM way chaining & tightened curvature tolerances (`tools/taipei/elevated_structures.py`):**
  - Added `_chain_polylines()` to merge consecutive split OSM ways sharing matching attributes and tangent alignment (`dot >= 0.75`), reducing broken seams (`expressways: 1,645 → 1,463`, `mrt: 140 → 108`).
  - Tightened Douglas-Peucker tolerances from `8–18 m` down to `1.2–1.5 m` (`exp_eps=0.015`, `mrt_eps=0.012`, `sw_eps=0.015`, `med_eps=0.015`).
- **Rebuilt Taipei models:** `assets/taipei/taipei_city.rtb` (**`566,807` tris**, **`18.65 MB`** RTB1) and `build/taipei/taipei_city.rtp` (**`126,078` bldgs**, **`13,775` sweeps**, **`13.45 MB`** RTP1).
- **Verified `taipei_elevated_route.mp4`:** Before/after inspection confirmed silky-smooth curves across Freeway 1 (`act3`), Civic Blvd (`act4`), and Red Line MRT (`act2`) (`173 f @ 16 SPP`, `204.63 s` total, `avg=1.158 s/f`, `7.08 MB`).

## [0.22.0] - 2027-01-01

### Added
- **Generic JSON camera scripting (`src/scene/camera_script.{h,cpp}`, `web/src/camera_script.js`):** Single-source-of-truth `version: 1` JSON schema shared across native interactive playback, headless video recording, and WebGPU/WebGL 2 preview.
  - Self-contained zero-dependency recursive-descent C++ JSON parser (bounded depth, UTF-8 `\uXXXX` escapes, clear byte-offset errors).
  - Supports mixed `look_at` / `orbit` keyframes, Catmull-Rom / linear interpolation, shortest-angle yaw unwrapping across `±π`, keyframe `hold` intervals, zero-duration `cut` transitions (with cut-boundary spline isolation and cut precedence), and optional animated `lighting_presets` (`sun`, `sky`, `sun_direct`, `haze`, `exposure`).
  - Added Test 16 in `tests/test_cpu_tracer.cpp` verifying parsing, holds, yaw wrap, cut precedence/isolation, lighting interpolation, malformed JSON rejection, and sample script loading under both release and ASan+UBSan.
- **Persistent multi-frame GPU render session (`tools/render_egl.{h,cpp}`):** Added `render_scene_gpu_session()` reusing compiled GL 4.3 Compute / Fragment FBO programs, accumulation texture, static atlas, and SSBOs across frames, with in-place `glTexSubImage2D` detail-texture updates and per-frame FBO clears for zero ghosting.
- **Headless script sequence mode & MP4 recorder (`tools/render_cli.cpp`, `tools/render_video.py`, `Makefile`):**
  - Added `--script`, `--fps`, `--start-frame`, `--end-frame`, and `--frame-prefix` to `render_cli`.
  - Added zero-dep `tools/render_video.py` + `make render-video` (auto-detects WSL2 `build/render_cli.exe` with relative-path conversion, muxes PPM frames directly to H.264 `yuv420p` `.mp4` via `ffmpeg` when installed, optional `--sample-png-dir` inspection export).
  - Measured Intel Iris Xe benchmarks (`640×360`): `showcase_tour.mp4` (`144 f @ 32 SPP`, `24 fps`) = **`7.14 s`** (`47 ms/f` + `1.76 s` `ffmpeg`); `taipei_tour.mp4` preview (`48 f @ 16 SPP`, `12 fps`, full 126k-bldg `.rtp`) = **`48.67 s`** (`load=0.45 s`, `avg=0.967 s/f`, `ffmpeg=1.52 s`).
- **Interactive playback & sample scripts (`src/main.cpp`, `src/platform/*`, `web/src/*`, `assets/scenes/`):**
  - Native `./build/raytracer [scene] --script <file.json> [--paused]` with `P` hotkey, UI Play/Pause/Restart/Loop controls, and timeline scrubber (auto-pauses on manual camera move).
  - Web `Play Tour` button, `.json` drag-drop/file picker support, `P` hotkey, and per-preset built-in tours.
  - Added `assets/scenes/showcase_tour.json` and `assets/scenes/taipei_tour.json`.

## [0.21.0] - 2027-01-01

### Added
- **Multi-level Ground-Detail LOD & strip-parallel rasterization (`src/io/ground_gen.{h,cpp}`, `src/scene/scene.{h,cpp}`):**
  - Added cached `RtgDecoded` (`decode_rtg_bytes()` inflates/unpacks `RTG1` once) and lock-free horizontal-strip multi-threaded `rasterize_rtg_decoded()` with per-strip `road_owner` masks and pre-culled primitive/intersection lists — cutting `2048 px` `detail` rasterization **`4.1×` faster** (`1.39 s → 0.34 s` on `taipei_jiantan_shilin`).
  - Added 4-tier altitude/distance Ground-Detail LOD (`T0` street `280 m`, `T1` mid-flyover `900 m`, `T2` district `2.8 km`, `T3` global basin) with Draft `512 px` → Fine `1024/1536/2048 px` progressive refinement and `px/m`-scaled rasterizer features (`fine_street_mode`, `med_street_mode`, `min_road_cls`).
  - Centered local ground detail patches on camera `eye.xz` (instead of projecting `85 m` forward) so rotating in place never triggers re-rasterization.
- **Persistent background worker `AsyncSceneUpdater` (`src/scene/async_updater.{h,cpp}`):** Coalesces latest-request-wins multi-LOD ground-detail rasterization and adaptive blueprint LOD/BVH rebuilds onto a background thread with generation-counter invalidation on scene switch/reset.
- **Interactive Fast-Nav mode (Native & WebGPU / WebGL 2):** Drops render scale to `0.5×` (**4× fewer rays**) and caps bounces at `2` while moving/rotating, then automatically snaps back to full resolution & bounces after `~160 ms` idle (`Fast Nav (0.5x)` toggle in native UI; live `Gnd: T# ####px (Async)` readout).

### Changed
- **Multi-threaded acceleration & LOD (`src/scene/scene.cpp`, `src/io/proc_mesh.cpp`):** Parallelized BLAS BVH builds, world `GpuInstance`/AABB transforms, precomputed `BldEval` building evaluation (zero `std::hypot` inside the 8-step binary search), and prop-instance culling (`lod` dropped `0.58 s → 0.34 s` on `taipei_jiantan_shilin`).
- **Split GPU dirty flags & texture reuse (`src/gfx/gfx.{h,cpp}`, `src/tracer/gpu_tracer.cpp`, `src/io/rtb_loader.cpp`, `src/io/rtp_loader.cpp`):** Separated `atlas_dirty` and `materials_dirty` from `scene.dirty` so LOD rebuilds & slider tweaks never re-upload the 42 MB texture atlas, and reused existing ground-detail textures via `glTexSubImage2D` (`gfx_upload_texture_rgba8`).

## [0.20.0] - 2027-01-01

### Added
- **4 new iconic real-life Taipei viewpoints (`assets/scenes/taipei_views.json`, now 25 official views):**
  - `taipei_sys_memorial` — Sun Yat-sen Memorial Hall Plaza Toward Taipei 101 (Afternoon Sun)
  - `taipei_dome` — Taipei Dome & Guangfu S Rd, Xinyi (Afternoon Sun)
  - `taipei_bihu_park` — Bihu Park Lake & Neihu Hillside Residences (Afternoon Sun)
  - `taipei_longshan_temple` — Bangka Park & Longshan Temple, Wanhua (Afternoon Sun)
- **2 iconic heritage landmarks (`tools/taipei/landmarks.py`):**
  - **Sun Yat-sen Memorial Hall (`國父紀念館`):** Wang Da-hong modernist granite plinth, white concrete perimeter colonnade, sweeping golden-yellow upturned palace roof, and NW reflecting pool framed against Taipei 101.
  - **Bangka Longshan Temple (`艋舺龍山寺`):** Warm granite forecourt, south-facing vermilion San-Chuan Front Hall, flanking Bell & Drum Towers, double-eave Central Main Hall, and Rear Hall with golden-terracotta swallowtail roof tiers.
- **Smooth per-vertex normal support in `ObjBuilder` (`tools/taipei/geometry.py`):** Added optional `normals=` parameter on `add_tri()` and `add_quad()` (fully backward compatible with `normal=`).

### Changed
- **Fair 2-round sqrt-weighted park canopy across ALL 1,584 OSM parks (`tools/taipei/street_detail.py`):** Replaced single-pass area-greedy fill with a 2-round fair distribution (`max_park_trees = 24,000` in `full`, `3,800` in `showcase`; Round 1 seeds up to `22` / `8` trees into every urban park before Round 2 tops up mega-parks to `sqrt(area) * 42`), turning bare Chungshan Cultural Park, Bangka Park, and Bihu Park shorelines lush while preserving Daan Forest Park's full canopy.
- **Showcase & full Taipei builds synced:** `assets/taipei/taipei_city.rtb` (**`506,637` tris**, **`16.42 MB`** RTB1, `27,146` buildings, `40,044` instances); `build/taipei/taipei_city.rtp` (**`126,078` buildings**, **`230,577` instances**, **`13.43 MB`** RTP1, `landmarks=3,906` tri).

### Fixed
- **Tall toothpick / micro-sliver OSM buildings city-wide (`tools/taipei/build_city.py`):** Filtered footprints with `area < 10 m²`, tall slivers with `height >= 12 m && eff_w < 2.2 m` (`4 * area / perimeter`), and tiny low sheds across all 12 districts + New Taipei rim — removing **`2,280` toothpick pillar artifacts** (`128,358 → 126,078` buildings), including the 4 right-foreground columns near Sun Yat-sen Memorial Hall.
- **Flat polygonal faceting on curved landmark shells (`tools/taipei/landmarks.py`):** Added exact outward radial vertex normals to `_add_sphere()` (mirror-smooth **TPAC** cantilevered chrome orb) and upgraded `_build_taipei_dome()` to a **32-segment × 4-ring smooth titanium elliptical dome** with exact outward ellipsoidal normals.

## [0.19.0] - 2027-01-01

### Added
- **4 new iconic real-life Taipei viewpoints (`assets/scenes/taipei_views.json`, now 21 official views):**
  - `taipei_jiantan_shilin` — Jiantan MRT & Taipei Performing Arts Center, Shilin (Afternoon Sun)
  - `taipei_airplane_alley` — Songshan Airport Runway 10/28 / Binjiang St Airplane Alley (Afternoon Sun)
  - `taipei_guting_xindian` — Guting Riverside Park & Xindian River Waterfront (Afternoon Sun)
  - `taipei_miramar_dazhi` — Dazhi Jingye 3rd Rd / Wenhu Line MRT & Jiannan Mountain (Afternoon Sun)
- **Generic ICAO airport runway & airfield safety turf (`src/io/ground_gen.cpp`, `hw_class == 7`):** Added Layer `3A0` green airfield safety grass (`±165 m`), parallel south concrete taxiway (`+95 m`, yellow centerline), square-ended asphalt runway rectangle (`draw_oriented_rect_aa`), white edge lines, 8-bar piano-key thresholds at both ends, and twin aiming-point blocks.
- **City-wide `tertiary` boulevard props (`tools/taipei/street_config.json`):** Lowered `road_prop_min_hw.full` from `3 → 2` (`220,577` total prop instances across Taipei), transforming bare secondary/tertiary corridors like Jingye 3rd Rd into tree-, lamp-, bus-stop-, and taxi-lined boulevards.
- **Per-stage wall-clock timing & `[timing][SLOW]` telemetry (`tools/render_cli.cpp`, `pack_rtb.cpp`, `render_views.py`, `taipei/build_city.py`):** Logs every build/pack/render stage duration and flags unexpected slowdowns immediately.

### Changed
- **5.7× faster CLI `.rtp` startup & 3.8× faster local ground detail (`src/io/rtp_loader.{h,cpp}`, `scene_loader.{h,cpp}`, `tools/render_cli.cpp`, `src/scene/scene.cpp`):** Added `build_initial_lod = false` so `render_cli` skips redundant default-camera LOD/BVH builds before applying `--cam`, and tightened `update_ground_detail()` to `half_win = 1.2f` (`240 m @ 2048 px` = `11.7 cm/px`).
- **Showcase & full Taipei builds synced:** `assets/taipei/taipei_city.rtb` (**`501,371` tris**, **`16.28 MB`** RTB1, `27,148` buildings); `build/taipei/taipei_city.rtp` (**`128,358` deduplicated buildings**, **`220,577` instances**, **`13.32 MB`** RTP1).

### Fixed
- **Cross-district building duplication & water-encroaching buildings (`tools/taipei/build_city.py`):** Added nearest-center `_district_owns_point()` and `_building_in_water()` (rejects buildings whose centroid or `>= 2` corners lie inside `water_polys`), eliminating **`63,512` duplicate/river-encroaching buildings** (`191,870 → 128,358`, `15.40 MB → 13.32 MB` RTP1) and clearing stray buildings inside Xindian River and Dahu Lake.
- **Xindian River centerline (`tools/taipei/loaders.py`):** Replaced inaccurate 4-point polyline (missing Guting/Gongguan bend by 1.6 km) with exact 9-point centerline (`hw=1.20`), restoring green Yonghe/Zhonghe riverside park lawns.
- **Generic cross-slope street prop & vehicle grounding (`tools/taipei/street_detail.py`, `tools/taipei/build_city.py`):** Sampled `mesh_y` at each laterally offset lamp, tree, YouBike rack, vehicle, and utility box's exact `(x, z)` instead of the road centerline, and synced Python's `mesh_y` grid to `taipei_ground.rtg`'s `255×255` DEM grid — eliminating sunken/floating scooters and sidewalk furniture on sloped streets city-wide.
- **Taipei Performing Arts Center (TPAC) real coordinates & silhouette (`tools/taipei/landmarks.py`):** Relocated TPAC to exact real-life `(25.08500, 121.52417)` (clearing Jiantan MRT Station & Red Line viaduct), replaced skyscraper lit-window box with OMA frosted corrugated-glass cube + cantilevered west auditorium, and sculpted a smooth protruding silver sphere (`segs=24, rings=14`, `r=0.175`).

## [0.18.0] - 2027-01-01

### Added
- **4 new iconic real-life Taipei viewpoints (`assets/scenes/taipei_views.json`, now 17 official views):**
  - `taipei_ximending` — Ximending Exit 6 & Hanzhong St Pedestrian Plaza (Afternoon Sun)
  - `taipei_daan_park` — Daan Forest Park Eco-Pond & Canopy Toward Taipei 101 (Afternoon Sun)
  - `taipei_dihua_street` — Dihua Street Sec 1 Historic Shophouse Corridor (Afternoon Sun)
  - `taipei_dahu_park` — Dahu Park Lake & Neihu Foothills (Afternoon Sun)
- **Universal road-carriageway clearance, mega-park canopy, & urban-retail corridors (`tools/taipei/street_detail.py`):**
  - Added spatial `carr_grid` (`in_any_carriageway()`) preventing sidewalk trees, lamps, YouBike docks, and utility boxes from landing inside any parallel road's asphalt.
  - Sorted `park_polys` area-descending with proportional quotas and deterministic hashed cell fill (**14,000** park trees with sunlit lawn clearings and 4-cardinal shoreline clearance — Daan Forest Park jumped `79 → 641` trees).
  - Added 3-tier urban-morphology street-corridor storefront, vertical sign, and alternating balcony/AC pass (**10,000** facades in `full` profile).

### Changed
- **Sculpted single-crown banyan BLAS & micro-prop culling (`tools/taipei/prop_library.py`, `src/io/proc_mesh.cpp`):**
  - Replaced 3–4 nested overlapping canopy clusters with a single sculpted smooth 11-tuft crown (`segs=8, rings=4`, `679` total tree tris; `9,877` total unique prop tris) and tightened distant micro-prop culling (`q_inst <= 1.10`, `ang_thresh = 0.0052/q_inst`, hard sub-pixel distance cull) — cutting 128 SPP street renders to **`9.14 s`** (`taipei_street_view`, **44× faster** than unpruned nested clusters!), **`8.87 s`** (`taipei_ximending`), **`11.61 s`** (`taipei_dihua_street`), **`16.94 s`** (`taipei_daan_park`), and **`3.39 s`** (`taipei_dahu_park`).
- **Showcase RTB budget sync (`Makefile`):** Bumped `taipei-showcase` `--tri-budget 620000` (`547,834` tris, `14.54 MB` RTB1) so `assets/taipei/taipei_city.rtb` matches `assets/scenes/taipei_city.scene` 1:1.

### Fixed
- **Inland lakes & park ponds buried underground (`tools/taipei/build_city.py`):** Removed the `min(terrain.sample_y, 0.14)` cap that buried every inland lake above 14 m (e.g., Dahu Lake at `~19.7 m`, Bihu Lake) beneath flat terrain. Conformed inland water bodies smoothly to `mesh_y` (`min(mesh_y, med_y + 0.012) + 0.22–0.45 m`) with a tucked `60 cm` granite shoreline curb collar (eliminating both floating shadow gaps and tall concrete pool walls).
- **Blocky ground pixels, overlapping red curb seams, & bare residential streets (`src/io/ground_gen.cpp`):** Replaced coarse `50–83 cm` nearest-neighbor ground/park hash noise with bilinear `smooth_noise2()` concrete/turf micro-textures; added a `street_mode` road-interior ownership mask (`road_owner`) so merging/dual-carriageway red curb & white shoulder lines never slice across adjacent travel lanes; extended sidewalk pavers, granite curbs, red curb lines, and intersection clearing to narrow residential/historic streets (`hw_class == 1`).
- **Bright green rooftop parapet rims (`src/io/proc_mesh.cpp`):** Switched LOD 0 `0.95 m` exterior parapet rims from `b.roof_mat` (bright green PU waterproofing) to `b.wall_mat` pure spandrel UV band (`v = 0.005..0.035`).

## [0.17.0] - 2027-01-01

### Added
- **4 new iconic real-life Taipei viewpoints (`assets/scenes/taipei_views.json`, now 13 official views):**
  - `taipei_cks_memorial` — Liberty Square & Chiang Kai-shek Memorial Hall (Afternoon Sun)
  - `taipei_beimen` — Beimen (North Gate) & Shin Kong Life Tower Skyline (Afternoon Sun)
  - `taipei_101_lane` — Songren Rd Lane 253 Iconic Alley View of Taipei 101 (`blue_hour_alley` preset)
  - `taipei_dadaocheng_sunset` — Dadaocheng Wharf & Tamsui River Sunset toward Zhongxiao Bridge
- **Heritage & skyline landmark upgrades (`tools/taipei/landmarks.py`, `materials.py`):**
  - Rebuilt full **Liberty Square Complex** along exact OSM plaza axis (`yaw = +27.74°`): light-grey granite plaza (`taipei_plaza_stone`), slender 5-bay **Liberty Square Paifang** (`自由廣場門`) with open sightline arches & glazed sapphire-blue tile roofs, twin **National Concert Hall** & **National Theater** (vermilion colonnades + double-eave golden-yellow glazed palace roofs), and upgraded **Chiang Kai-shek Memorial Hall** (3-tier white marble podium, 89-step staircase, double-eave octagonal sapphire roof).
  - Added **Beimen (North Gate / 承恩門)** at exact OSM coords (`25.04772, 121.51121`): flush granite plaza, interlocking andesite arched stone base, weathered Qing red-brick blockhouse (`taipei_beimen_brick`), 3 crisp symmetrical defensive windows, and Minnan xieshan terracotta roof (`ObjBuilder` switched to `xz_decimals=4, y_decimals=4`).
  - Upgraded **Shin Kong Life Tower** (`244.15 m`) with rose-pink terracotta granite (`shinkong_rose.png` + `map_Ke`), stepped setbacks, golden crown band, pyramid crown, spire, and beacon.
  - Added **Dadaocheng Wharf PIER5** timber deck + 5 stacked colorful shipping containers with camera- and river-facing warm emissive serving windows.
- **5 generic city-wide realism upgrades:**
  1. **Global layered RTG road rendering & intersection clearing (`src/io/ground_gen.cpp`):** Reordered Pass 3 into global layers (`3A1` sidewalk pavers → `3A2` granite curbs → `3B` asphalt → `3C` markings → `3D` intersection clearing incl. `max_c == 2` → `3E` bikeways) so crossing curb casings never slice across asphalt carriageways.
  2. **Architectural rooftop parapets & OBB-aligned crowns (`src/io/proc_mesh.cpp`):** Added `0.95 m` concrete parapet coping rims on all LOD 0 flat-roof buildings, replaced axis-aligned rooftop boxes with OBB-aligned area-ratio-gated penthouses (fixing overhanging crowns on rotated/L-shaped buildings), and fixed a `-Wshadow` warning (`sv` → `csv`).
  3. **Generic indirect-bounce emission clamping + streetlight pools (`src/tracer/shader_sources.h`, `cpu_tracer.cpp`, `tools/taipei/prop_library.py`, `materials.py`):** Clamped indirect-bounce emission (`bounce > 0`) to `5.5` across both GPU and CPU tracers while boosting `prop_lamp_glow` (`Ke 24/19/12.5`) and `prop_arcade_warm` (`Ke 4.8/3.6/1.9`), and calibrated daytime/twilight facade window `Ke`.
  4. **All 8 major river bridges upgraded (`tools/taipei/bridges.py`):** Asphalt decks (`taipei_road_arterial_2way`), side parapets, central medians, evenly spaced river piers, and warm dusk median streetlights (`bridges=2,046 tri`).
  5. **City-wide park canopy & residential alley props (`tools/taipei/street_detail.py`, `build_city.py`):** Populated **7,500** organic subtropical trees across all **1,584** real OSM parks (excluding open plazas & sightlines), added **curb-inset residential alley streetlamps & parked scooters** (`hw_class == 1`, `max 12k/9k`, `full` profile), and added Dadaocheng waterfront promenade lamps & bollards (`160,588` total instances in `build/taipei/taipei_city.rtp`).

### Fixed
- **Riverbank synthetic infill exclusion (`tools/taipei/build_city.py`):** Expanded `_synthesize_urban_infill()` checks to multi-probe `park_polys` and a `50 m` shoreline buffer on `water_polys`, removing stray apartments along the Tamsui River edge (`193,051 → 191,870` buildings).

## [0.16.0] - 2027-01-01

### Added
- **Real-life Taipei photo-comparison visual fidelity pass (`tools/taipei/`, `src/io/ground_gen.cpp`, `web/src/obj_loader.js`):**
  - Upgraded `_gen_window_grid()` (`tools/taipei/materials.py`) with Taiwanese ceramic `二丁掛` tile grids, concrete floor cornices, subtropical rain streaks below sills, lintel shadows, sliding-sash vertical mullions, Venetian blinds, deeper reflective glass, and calibrated daytime `lit_prob` (`0.04–0.06`) + `Ke`, paired with true story/bay UV scales in `tools/taipei/build_city.py`.
  - Deepened Keelung/Tamsui/Xindian urban river water (`river_water.png` + `Pr 0.05`) and rebuilt Dazhi Bridge's 25 crimson-red stay cables (`cable_w = 0.0110`) to read crisply top-to-bottom against midday sky.
  - Rebuilt **Taipei Main Station** (`tools/taipei/landmarks.py`) with a travertine base colonnade, dark recessed entrance bays, and double-eave hipped terracotta palace roof (`taipei_station_roof`).
  - Restored brick-terracotta urban street bike lanes (`flags = 8`) while keeping riverside park bikeways dark charcoal asphalt (`flags = 0`) in `tools/taipei/loaders.py`.
  - Rebuilt `_add_ellipsoid()` (`tools/taipei/prop_library.py`) with smooth outward radial vertex normals and streamlined `tree_banyan_assembly.obj` to 4 staggered multi-scale clusters of 10 smooth organic tufts (`segs=7, rings=3`).

### Changed
- **Street-view TLAS/BLAS render speedup (`src/io/proc_mesh.cpp`, `tools/taipei/prop_library.py`):**
  - Clamped prop angular-size culling quality scale (`q_inst in [0.35, 1.25]`, `ang_thresh = 0.0042f / q_inst`) and tightened view-cone culling (`d > 1.8`, `dot_fwd < -0.15`; `d > 3.8`, `dot_fwd < 0.25`) so street-level cameras cull occluded rear/distant sub-pixel props.
  - Combined with the leaner smooth-normal banyan BLAS (`10,221` total unique prop tris), **`taipei_street_view` dropped from `~580 s` → `17.35 s`** (`inst=6,381/150,298`) and **`taipei_city` dropped from `24.40 s` → `5.83 s`** (`inst=145/150,298`) at 128 SPP on Intel Iris Xe GL 4.3 Compute.

### Fixed
- **Keelung River diagonal seam & hovering bank shadow (`tools/taipei/build_city.py`, `src/io/ground_gen.cpp`, `web/src/obj_loader.js`):** Skipped the overlapping `_build_ribbon_river()` fallback when real OSM river multipolygons are present (`len(kept) >= 10`), lowered real OSM water polygons to `y_offset=0.016` (flush with the riverbank, eliminating hovering shadow cliffs with zero terrain z-fighting), and removed the approximate centerline `emb_px` concrete strip.
- **Riverside park grass overlap & global-map halo seams (`src/io/ground_gen.cpp`, `web/src/obj_loader.js`):** Switched park turf rendering (Pass 2a & Pass 2b) to **opaque (`alpha = 1.0f`) deterministic world-space RGB** (`park_turf_rgb`) so overlapping OSM park polygons and `u_detail_tex` boundaries cannot double-darken, guarded the concrete bikeway border pass behind `px_per_meter >= 0.5f`, and skipped bridge/expressway sidewalk curb halos (`if (is_bridge) continue;`) on the global RTG map.

## [0.15.0] - 2027-01-01

### Added
- **Real-life Dazhi Bridge (`大直橋`, `tools/taipei/bridges.py`) & real OSM river/park multipolygons (`tools/taipei/fetch_open_data.py`, `loaders.py`, `build_city.py`):**
  - Rebuilt Dazhi Bridge at exact OSM coordinates (`25.0794, 121.5443 → 25.0729, 121.5442`, `~720 m` long × `38 m` wide) matching its iconic **fishing-rod cable-stayed (`釣竿式斜張橋`)** silhouette: streamlined **white** cantilevered single pylon (`69.4 m` tall with free tapered tip), dark asphalt roadway, white box-girder fascias & guardrails, and **25 crimson-red single-plane fan stay cables** (`18` front + `7` back-stay).
  - Updated `fetch_rivers_and_parks()` (`--water-parks-only`) to include OSM `relation` multipolygons (`taipei_water.json`: `1,066` elements; `taipei_parks.json`: `1,510` elements → `1,584` stitched rings including Dajia & Meiti Riverside Parks), added `_assemble_relation_rings()`, corrected Keelung River centerline (`hw=0.95`), and removed stray `roads_3d.obj` output from `tools/taipei/road_network.py`.
- **Real OSM Taipei cycleways & refined riverside park lawns (`tools/taipei/fetch_open_data.py`, `loaders.py`, `ground_map.py`, `src/io/ground_gen.cpp`, `web/src/obj_loader.js`):**
  - Added `--cycleways-only` fetching **`2,800`** real OSM cycleway/bike-path elements (`2,380` surface ways packed into `RTG1` as `hw_class = 8`).
  - Removed fake 14 m wide un-mitered offset terracotta strips and offset wall blobs along rivers; added organic world-locked mown-turf grass stripes across riverside parks and park polygons.
  - Renders **riverside/park asphalt bikeways** (`flags = 0`, dark charcoal asphalt + light concrete edge + white solid edges + golden-yellow dashed centerline) and **urban street bike lanes** (`flags = 8`, matte brick-terracotta + white markings), mirrored in `web/src/obj_loader.js`.
- **Fuller building coverage & opposite-riverbank New Taipei rim (`tools/taipei/fetch_open_data.py`, `build_city.py`, `src/io/proc_mesh.cpp`):**
  - Added `--rim-only` fetching **`15,586`** real OSM building elements across Sanchong/Luzhou and Yonghe/Zhonghe (`new_taipei_rim.scene`: `7,684` in `full`, `1,200` OBB sample in `showcase`).
  - Upgraded `_synthesize_urban_infill()` with exact `_point_in_poly_2d()` park & water polygon exclusion, `12 m` real-building collision hash, tighter `24 m` walkup grid, river-park guard (`pad=1.55`), and lowered tiny-building drop (`25 m² → 14 m²`) — **`full` grew `159,303 → 193,051` buildings (`14.07 MB` `.rtp`), `showcase` `25,040 → 29,000` (`13.71 MB` `.rtb`)**.
  - Added **view-cone-aware adaptive LOD** in `rebuild_scene_from_blueprint()` (retains full visible 12.5 km basin while culling unseen far behind-camera geometry/props) and raised default `tri_budget` to **`1,850,000`**. Extended `test #14` (`tests/test_cpu_tracer.cpp`) with view-cone culling checks.
- **Dedicated highway sound barrier & clean canopy materials (`tools/taipei/materials.py`, `elevated_structures.py`):**
  - Added `_gen_sound_barrier_tex()` (`taipei_sound_barrier`: galvanized steel H-beam posts, lower louvered aluminum panels, upper sky-tinted polycarbonate screen with bird-deterrent line, zero `map_Ke`) and `taipei_canopy_panel` (clean non-windowed steel roof fascia for Dazhi Bridge, MRT stations, and skybridges).
  - Replaced `taipei_modern_white` across all `1,645` elevated expressways (`taipei_sound_barrier`) and stations/skybridges (`taipei_canopy_panel`).
- **Fast-iteration render profile (`assets/scenes/taipei_views.json`):**
  - Switched `profiles.official` to **128 SPP** (`82.1 s` for 5 views!) and preserved **512 SPP** under `profiles.final`.

### Fixed
- **Vertical double-panel UV rotation (`src/io/proc_mesh.cpp`):** Fixed `emit_double_panel()` to emit explicit horizontal `u = s_cum * v_scale` and upright vertical `v = [kUvMin, kUvMax]` on both front and back faces (instead of calling `emit_ribbon()`, which rotated UVs 90° and inverted back faces).

## [0.14.0] - 2027-01-01

### Added
- **Generic on-the-fly `SceneBlueprint` + multi-LOD procedural geometry (`src/io/proc_mesh.{h,cpp}`, `src/scene/scene.{h,cpp}`):**
  - Replaced static pre-extruded terrain and district `.obj` meshes with pure-C++23 parametric descriptors (`ProcTerrainDemDesc`, `ProcBuildingDesc`, `ProcSweepDesc`, `ProcPillarDesc`, `ProcStationDesc`, `SceneBlueprint`).
  - Added multi-level procedural LOD generators:
    - **Buildings:** pure-C++23 2D ear-clipping triangulator + minimum-area OBB (`compute_building_obb_and_center`), LOD 0 exact footprint + roof/crown, LOD 1 exact tall / OBB short, LOD 2/3 OBB prism.
    - **Sweeps (`box_deck`, `u_guideway`, `skybridge`, `wall`, `sidewalk`):** LOD 0 full, LOD 1 stride-2 3-face box, LOD 2 stride-4 ribbon; **z-fighting hard cutoff** (`d <= 3.4` / 340 m) drops distant low-profile `Sidewalk` and low `Wall` sweeps into the `RTG1` terrain texture directly.
    - **Pillars & MRT stations:** quantized BLAS multi-LOD (`hammerhead`/`portal`/`column` LOD 0 8-sided haunched → LOD 1 4-sided box; `station` LOD 0 full ribbed glass hall → LOD 1 clean glass box + canopy + 2 piers).
    - **Terrain:** watertight monotonic camera-adaptive warped grid (`generate_proc_terrain_dem`) sampled directly from embedded `RTG1` decimeter DEM.
  - Added **binary-search adaptive `tri_budget` solver** (`q in [0.15, 3.0]`, default `1,500,000`), multi-threaded building extrusion, angular-size prop culling (`diag / d < 0.0022 / q`), and `Scene::update_adaptive_lod()` on camera moves (`--tri-budget N` in `pack_rtb` & `render_cli`, plus interactive **`Tri Budget`** slider `200k–2.3M` in the native UI).
  - Added `test #14` (`blueprint RTP1+LOD`) in `tests/test_cpu_tracer.cpp` verifying `RTP1` round-trip, z-fight sweep cutoff, prop culling, and adaptive budget scaling (ASan+UBSan clean).
- **Compact `"RTP1"` v1 binary blueprint format (`src/io/rtp_loader.{h,cpp}`, `tools/compress_rtb.py`, `tools/pack_rtb.cpp`):**
  - Stores camera/lighting, materials, PNG atlas, `RTG1` vector ground, base hero meshes, reusable prop BLAS meshes, instances, and parametric descriptors in a **144-byte** little-endian header + parallel chunked zlib payload.
  - **`build/taipei/taipei_city.rtp` dropped from `49.53 MB` (`v0.13.0` `.rtb`) → `12.81 MB` (`3.87×` smaller!)** while keeping all **159,303** buildings, **8,906** sweeps, **18,167** pillars, **61** MRT stations, and **130,920** prop instances.
  - Updated `tools/taipei/build_city.py` to emit compact parametric `districts/*.scene` (`347K–809K` each) and `terrain_dem` directives, removing obsolete `assets/taipei/terrain.obj`, `assets/taipei/districts/*.obj`, and stray `assets/taipei/roads_3d.obj`.
- **Refreshed 6 official 512 SPP views from `build/taipei/taipei_city.rtp` (`assets/scenes/taipei_views.json`, `docs/renders/*.png`):**
  - `taipei_city` (`32.50 s`, `q=0.740`), `taipei_mrt_station` (`81.42 s`, `q=0.495`), `taipei_mrt_viaduct` (`124.16 s`, `q=0.495`), `taipei_street_view` (`60.12 s`, `q=0.573`), `taipei_dazhi_bridge` (`20.62 s`, `q=0.517`), `taipei_xiangshan_twilight` (`25.73 s`, `q=0.651`).

## [0.13.0] - 2027-01-01

### Added
- **True 3D procedural `15 cm` raised sidewalks with granite curbs & barrier-free ramps (`src/io/proc_mesh.{h,cpp}`, `tools/taipei/elevated_structures.py`):**
  - Added `ProcSweepDesc::Profile::Sidewalk` emitting `15 cm` raised sidewalk slabs with world-locked 30 cm interlocking paver tops, road-facing chiseled granite curb risers, `25 cm` below-terrain embed skirts, and smooth barrier-free tapered end ramps (`15 cm → 0 cm`).
  - Clipped arterial 3D sidewalks (`hw_class >= 4`, wide `hw_class == 3`) against **all** crossing surface streets (`hw_class >= 1`) and upgraded aprons while suppressing inner curbs between split dual-carriageway twins (**`5,703`** raised 3D sidewalks in `full`, **`5,608`** in `showcase`), lifting sidewalk props by `+15 cm`.
- **Real OSM Taipei MRT stations, underground entrances, dedicated bus-lane islands & smart E-paper bus stop poles:**
  - Added parallel `--transit-only` Overpass fetch (`tools/taipei/fetch_open_data.py`) & `load_osm_transit()` (`tools/taipei/loaders.py`) downloading `taipei_transit.json` (**6,783** elements: **134** MRT/rail stations, **457** subway entrances, **5,828** deduplicated bus stops incl. **1,000** sheltered, **22** bus stations).
  - Added `ProcStationDesc` / `generate_proc_station()` (`src/io/proc_mesh.{h,cpp}`) and `.scene` `station` directive (`src/io/scene_loader.cpp`) building quantized local-space steel-and-glass elevated station halls (concourse + platform decks, portal columns, blue-tinted glass curtain walls, steel portal frame ribs, overhanging canopy with **Taipei Metro blue** fascia band, twin ground-reaching glass escalator shafts) — matched automatically to **`61` elevated MRT/rail stations** while suppressing overlapping viaduct piers.
  - Added 2 new zero-trademark reusable props (`tools/taipei/prop_library.py`, now **41** units, `9,541` unique tris): `bus_stop_pole.obj` (2.9 m smart E-paper solar bus stop pole, **`4,012`** placed) and `bus_island_station.obj` (16 m dedicated bus-lane median island station with 20 cm raised platform, ramps, tactile strips, benches & canopy, **`42`** placed), plus **`294`** underground `mrt_entrance_canopy.obj` exits.
  - Extended unit test #13 (`tests/test_cpu_tracer.cpp`) covering `profile sidewalk` and `station` quantized BLAS reuse (ASan+UBSan clean).
- **9th official 512 SPP showcase view (`taipei_mrt_station`):**
  - Added Nanjing Fuxing street-level view showcasing the elevated Wenhu Line steel-and-glass station hall (royal-blue fascia), viaduct + T-piers, bus shelter, 3D raised sidewalk, and glowing `map_Ke` windows (`assets/scenes/taipei_views.json`, `docs/renders/taipei_mrt_station.png`).

## [0.12.0] - 2027-01-01

### Added
- **Generic C++23 on-the-fly 3D procedural geometry generator (`src/io/proc_mesh.{h,cpp}`):**
  - Added `ProcSweepDesc` / `generate_proc_sweep()` supporting variable-length, variable-width, variable-height, and variable-shape swept elevated structures with true geometric outward normals:
    - `box_deck` (chamfered concrete box-girder road deck + thick Jersey parapets + double-sided acoustic sound barriers)
    - `u_guideway` (elevated MRT/rail concrete U-trough + acoustic walls + dual-track raised steel running rail ribbons + central divider)
    - `skybridge` (pedestrian overpass & glass-enclosed Xinyi-style covered skywalk with overhanging roof canopy & periodic steel portal frame ribs)
    - `wall` (tapered concrete retaining wall / river floodwall / raised boulevard median embedded cleanly below sloped terrain)
  - Added `ProcPillarDesc` / `generate_proc_pillar()` building quantized local-space BLAS meshes (1.0 m height × 2.0 m cap width buckets) for `hammerhead` (octagonal shaft + flared haunch + weathering collar + T-cap + plinth), `portal` (twin-column crosshead for wide arterials), and `column` (slim cylindrical skybridge support + saddle bracket).
  - Added `ObjAssetCache::named_materials`, `load_mtl_into_scene()` (`src/io/obj_loader.{h,cpp}`), and `.scene` directives `mtllib`, `sweep`, and `pillar` (`src/io/scene_loader.cpp`).
  - Added unit test #13 (`tests/test_cpu_tracer.cpp`) covering all 4 sweep profiles, all 3 pillar styles, quantized BLAS reuse, unit normals, and CPU path-trace luminance (ASan+UBSan clean).
- **Real OSM elevated Taipei infrastructure (`tools/taipei/fetch_open_data.py`, `loaders.py`, `elevated_structures.py`):**
  - Added parallel `--elevated-only` Overpass fetch downloading `taipei_elevated_rail.json` (**358** MRT/rail viaduct ways), `taipei_skybridges.json` (**2,132** footbridge/skywalk ways incl. 14 covered Xinyi `人行空橋`), and `taipei_floodwalls.json` (**86** dyke/embankment ways).
  - Replaced static `assets/taipei/roads_3d.obj` with compact parametric `elevated_structures.scene` emitting **`1,647`** elevated expressways, **`140`** deduplicated dual-track MRT viaducts (cross-layer twin-track merging), **`1,121`** skybridges/overpasses, **`75`** river floodwalls/levees, **`209`** raised boulevard medians, and **`18,344`** variable-height piers (`full`: **`2,309,593`** packed tris, **`144,554`** instances, **`47.95 MB`** RTB v3; `showcase`: **`572,121`** packed tris, **`49,545`** instances, **`15.59 MB`** RTB v3).
  - Fixed `ObjBuilder.add_extruded_polygon()` (`tools/taipei/geometry.py`, `build_city.py`) with `cap_bottom=True` so elevated `min_height > 0.5 m` building skybridges render with solid downward soffits instead of floating underground skirts.
- **8th official 512 SPP showcase view (`taipei_mrt_viaduct`):**
  - Added Fuxing N Rd street-level view looking straight under Taipei's **elevated Wenhu Line MRT concrete U-guideway & octagonal hammerhead T-piers** (`assets/scenes/taipei_views.json`, `docs/renders/taipei_mrt_viaduct.png`).

## [0.11.0] - 2027-01-01

### Added
- **Generic 2-level `RTG1` terrain detail overlay (`u_detail_tex`, `u_detail_rect`, `u_detail_mat`):**
  - Added `rasterize_rtg_region()` (`src/io/ground_gen.{h,cpp}`) with `street_mode = (px_per_meter >= 2.0f)`, synthesizing a camera-centered `320 m × 320 m @ 4096 px` (`7.8 cm/px`) local detail tile directly onto the terrain mesh: world-locked 30 cm running-bond sidewalk pavers, granite curbs, grainy asphalt with tire wear, red no-parking curb stripes, white shoulders, double yellow centerlines, raised medians, dashed lane dividers, and automatic intersection asphalt clearing discs + emerald zebra crosswalks + white stop bars + yellow tactile warning strips.
  - Added host-side `detail_width`, `detail_height`, `detail_rgba`, `detail_uv_rect`, `detail_mat_index`, `detail_center_xz`, `detail_dirty`, and `Scene::update_ground_detail()` (`src/scene/scene.{h,cpp}`) with zero GPU struct layout changes.
  - Wired `u_detail_tex`, `u_detail_rect`, and `u_detail_mat` across GL 4.3 Compute, GL 3.3 FBO, pure-C++ CPU tracer, `render_cli` / `render_egl`, and WebGL 2 (`src/tracer/`, `src/gfx/`, `tools/`, `web/src/backend_webgl2.js`).
- **Pure terrain-texture surface roads (`tools/taipei/road_network.py`, `ground_map.py`, `street_detail.py`):**
  - Surface roads, aprons, and sidewalks are now drawn purely in the terrain texture (`0` 3D surface road/apron/sidewalk meshes — eliminating seams, z-fighting, and floating curbs). Only elevated expressways/bridges (`layer >= 1`) + instanced hammerhead piers remain 3D meshes (`roads_3d=67,840 tri` in `full` / `50,160 tri` in `showcase`).
  - `ground_map.py` skips `r.is_tunnel` ways when packing `taipei_ground.rtg`, and `street_detail.py` grounds all props directly onto `terrain.obj` (`road_lift=0.0`, `curb_h=0.0`).
  - Showcase compressed RTB shrank from `15.75 MB` → **`11.07 MB`** (`25,040` buildings, `453,451` tri, `42,783` inst).
- **Complete `--mode full` real OSM Taipei buildings across all 12 districts (`tools/taipei/fetch_open_data.py`, `loaders.py`, `build_city.py`):**
  - Added `relation["building"]` + inline `out geom;` ring assembly (`_assemble_relation_ring`) and footprint-aware default heights (`estimate_default_height_m`), doubling real OSM building coverage from `78,608` → **`159,303` buildings** (`2,171,923` packed tris, safely under the GL 3.3 FBO `2,396,745` cap; `136,000` TLAS/BLAS instances; `42.47 MB` compressed RTB v3).
  - Tightened infill exclusion (`_INFILL_CELL = 0.12`, `321,205` blocked cells in `full`) and dropped tiny `< 25 m²` sheds `< 8 m`.
- **Parallelized open-data fetcher (`tools/taipei/fetch_open_data.py`):**
  - Added polite per-mirror `threading.Lock` + `0.85 s` gap across all 3 Overpass mirrors (`ThreadPoolExecutor(max_workers=3)`), 8-thread parallel S3 Terrarium DEM downloads, and `[progress] stage=fetch_open_data ...` logging for the dev dashboard.

### Fixed
- **Underground OSM building extrusion (`tools/taipei/loaders.py`):** Added `_is_underground_building()` to exclude `location=underground` malls/MRT stations (e.g., `站前地下街`, `捷運松江南京站`), `tunnel=yes`/`building_passage` structures, `building:levels=0` subsurface areas, and negative-layer transit/retail footprints without above-ground height/levels — while preserving hillside `residential`/`apartments`/`house` buildings tagged `layer=-1`.
- **2D point-in-polygon sign bug (`tools/taipei/street_detail.py`):** Fixed `_point_in_poly_2d()` where `max(z2 - z1, 1e-12)` turned negative `dz` into `+1e-12`, breaking `inside_building()` checks.
- **Street-view framing (`assets/scenes/taipei_views.json`):** Stepped `taipei_street_view` slightly forward (`distance 0.85 → 0.76`, `target.y 0.2777 → 0.2660`, preserving exact `1.70 m` eye height) to clear the far-left wall of `景綸通商大樓`.

## [0.10.0] - 2027-01-01

### Added
- **Texture-first full Taipei road network overhaul (`hw_class 0–6` + elevated viaducts, `3,617.8 km` non-tunnel OSM roads):**
  - Extended `RoadWay` (`tools/taipei/loaders.py`) with `layer` (`-2..5`) and `is_tunnel` so underground `tunnel=yes` ways (`47.9 km`) are cleanly excluded while elevated `layer >= 1` / `bridge=yes` expressways (`439.8 km`) are preserved.
  - Added 6 procedural `256×256` UV-mapped road textures & MTL materials (`tools/taipei/materials.py`): `road_arterial_2way.png`, `road_oneway.png`, `road_local.png`, `road_expressway.png`, `road_crosswalk.png`, and `road_crosswalk_oneway.png` — baking double yellow centerlines, dashed white lane dividers, solid shoulders, red no-parking curbs, emerald-green zebra crosswalks, and white stop bars directly into asphalt (**0 floating paint decal triangles**, down from `139,574`!).
  - Added reusable concrete hammerhead pier `assets/props/viaduct_pier_unit.obj` (`tools/taipei/prop_library.py`, now **39** unique reusable units, `9,207` unique tris), instanced under elevated expressways/viaducts (`11,062` piers in `full`, `7,406` in `showcase`).
  - Rewrote `tools/taipei/road_network.py`: continuous shared-vertex mitered polyline ribbons with left/right terrain clamping, exact circle-clipping at upgraded intersection boundaries (zero dropped-segment gaps), dual-carriageway inner-sidewalk suppression, crossing-sidewalk suppression, 2-ring terrain-conforming upgraded intersections (zero flat tabletop cliffs), and 3D box-girder viaducts with smooth `layer 1 → 0` ramps.
  - Expanded city-wide urban-infill exclusion (`tools/taipei/build_city.py`) to cover all `hw_class >= 1` surface roads (`298,752` blocked 20 m cells).
- **Bare-earth morphological DTM filter (`tools/taipei/loaders.py`, `tools/taipei/build_city.py`):**
  - Added a `240×300` separable morphological opening (`r=3`, blended smoothly into raw heights between `35–70 m`, + 2-pass `3×3` binomial smooth inside the `< 50 m` urban basin) shared via fork across district workers, stripping fake SRTM 30 m skyscraper radar spikes (e.g., Xinyi & Keelung dropped from a fake `37.7 m` hill to flat `15.0 m` basin grades!) while keeping Yangmingshan and Xiangshan ridges crisp.

### Fixed
- **Sloped road normal inversion (`tools/taipei/road_network.py`):** Removed all hardcoded `normal=(0, 1, 0)` / `(0, -1, 0)` overrides on terrain-conforming road triangles so `ObjBuilder` emits true geometric normals (eliminating the `dot(vn, rd) > 0` sign flip that caused pitch-black horizontal walls on uphill street views).
- **Crosswalk sidewalk flush alignment (`tools/taipei/road_network.py`):** Matched flanking sidewalk extension width to corner plaza `sw_depth` and tightened `disc_r` (`hypot(apron_r, max_hw) + 0.008`).
- **Updated texture dedup test bound (`tests/test_cpu_tracer.cpp`):** Adjusted `taipei_city` texture deduplication check `<= 28u` → `<= 36u` to accommodate the 6 new road textures.

### Performance
- **Parallel RFC 1950 chunked zlib + PNG compression (`tools/compress_rtb.py`):** Added `pigz`-style `ThreadPoolExecutor` chunked raw-deflate with 32 KB `zdict` overlap + concurrent PNG atlas encoding (`3.72×` faster zlib, exact same compressed byte size, **2.50 s** wall on `showcase` RTB).
- **Multi-threaded deterministic frontier SAH BVH (`src/scene/bvh.cpp`):** Added lock-free disjoint-slice frontier parallelism + deterministic subtree relocation for both `build_bvh()` and `build_tlas_bvh()`.
- **Fast parallel OBJ loading & cached path resolution (`src/io/obj_loader.{h,cpp}`, `src/io/scene_loader.cpp`, `src/io/rtb_loader.cpp`):** Cached `resolve_asset_path()` across `124k+` `instance` lines (eliminating ~250k WSL2 9p `stat()` calls), added whole-file `std::strtof` OBJ parsing + lock-free `preload_objs_parallel()`, and added a 1 MB `pubsetbuf` write buffer in `save_rtb_file()`. **`showcase` `pack_rtb` dropped from `57.90 s` → `6.12 s` (`9.5×` faster!).**

## [0.9.0] - 2027-01-01

### Added
- **Generic 2-level TLAS/BLAS BVH instancing (`GpuInstance` 32 B, `RTB1` v3):**
  - Added `alignas(16)` `GpuInstance` (32 B: `pos_scale`, `rot_blas`), `BlasMesh`, `PendingInstance`, `tlas_root`, and `build_tlas_bvh()` (`src/scene/scene.{h,cpp}`, `src/scene/bvh.{h,cpp}`), keeping `stack[64]` traversal depth bounded across all 5 backends (GLSL 430 Compute, GLSL 330 FBO, WebGL 2, WebGPU WGSL, and pure-C++ CPU).
  - Added `.scene` `instance <obj> pos ... [rot ...] [scale ...] [mat ...]` parser (`src/io/scene_loader.cpp`), identity-space BLAS caching (`append_obj_instance_to_scene` in `src/io/obj_loader.{h,cpp}`), and `RTB1` v3 packing/compression (`src/io/rtb_loader.{h,cpp}`, `tools/pack_rtb.cpp`, `tools/compress_rtb.py`, `web/src/obj_loader.js`).
  - Added TLAS/BLAS unit test + RTB v3 round-trip check in `tests/test_cpu_tracer.cpp`.
- **100% city-wide generic Taipei streetscapes across all 12 districts (zero hardcoded prop coordinates):**
  - Added 4 composite prop assemblies (`street_lamp_assembly`, `street_lamp_median_assembly`, `tree_banyan_assembly`, `traffic_signal_assembly` with glowing red lens) in `tools/taipei/prop_library.py` (now **38** unique reusable `.obj` units, `9,141` unique tris).
  - Replaced `street_config.json` with **v4** (zero `focus_intersections`!). Unified `road_network.py` to emit watertight **planar-UV 24-gon intersection aprons** (eliminating radial asphalt streaking), CCW corner sidewalk plazas, skirts, crosswalks, red curbs, and stop lines.
  - Rewrote `street_detail.py` to populate EVERY upgraded intersection and arterial road city-wide via `O(1)` spatial hashes (`908` upgraded intersections, **116,057 TLAS/BLAS prop instances** in full city `37.72 MB` RTB v3 — only `+1.76 MB` over `v0.7.0`!; `33,358` instances in `11.48 MB` showcase RTB v3).
  - Added **7th official 512 SPP proof view `taipei_zhongshan_street`** (Nanjing E Rd & Songjiang Rd, Zhongshan District) in `assets/scenes/taipei_views.json`, regenerating all 7 official renders (`docs/renders/*.png`) across Xinyi, Zhongzheng, and Zhongshan.
- **Native Windows headless WGL OpenGL 4.3 Compute `render_cli.exe`:**
  - Extended `tools/render_egl.{h,cpp}` with a hidden 1×1 Win32 HWND + WGL 4.3 Core Compute backend (with 3.3 Core fallback) and added `make render-cli-win` (`-g` debug symbols for Intel VTune Profiler, `-Wl,--subsystem,console`), plus `--cli` in `tools/render_views.py`.

### Performance (Intel VTune Profiler 2026.8.1)
- **CPU tracer (`src/tracer/cpu_tracer.cpp`, `src/math/math.h`, `tools/render_cli.cpp`):** `static constexpr` 256-entry sRGB→linear LUT (eliminating `std::pow(..., 2.2f)` — previously `1.483 s` #1 VTune hotspot), trig-free Marsaglia `Rng::random_unit_vector()`, `fast_fract()`, scalar branchless `hit_aabb_cpu_t()` (`-47.6%` in VTune), single shared `inv_rd`, pop-time BVH distance culling (`BvhStackEntry`), deferred normal/UV interpolation, fast `schlick_cpu()` & integer sky/haze powers, precomputed `sun_dir_n`, unbiased Russian Roulette (`bounce >= 3`), `16×16` tiled work-stealing, and `-O3 -fno-math-errno` (`Makefile`). Windows CPU **1.28× faster** (`2.39 s → 1.87 s`), Linux GCC CPU **1.20× faster** (`7.08 s → 5.89 s`).
- **GPU & WebGPU shaders (`src/tracer/shader_sources.h`, `web/src/backend_webgpu.js`, `tools/render_egl.cpp`):** Deferred triangle attribute fetch & normal/UV interpolation, single `inv_rd`, fast `schlick()` & integer powers, precomputed `sun_dir_n`, unbiased Russian Roulette (`bounce >= 3`), and adaptive GPU pass batching (`1→16` Compute / `1→8` FBO). Native Windows Iris Xe GL 4.3 Compute renders 512 SPP full-city views **2.0–2.5× faster** than `v0.7.0` WSL2 EGL (`61.8–75.3 s` street views vs `134.7–156.8 s`).
- **Loader (`src/io/obj_loader.{h,cpp}`):** Added `ObjAssetCache::path_key_cache` to eliminate 116k redundant `weakly_canonical()` 9p `stat()` calls in `pack_rtb`.

### Fixed
- **Synthetic urban infill blocking intersections (`tools/taipei/build_city.py`):** Removed hardcoded Xinyi box exclusion and added a city-wide 20 m exclusion grid covering ALL `hw_class >= 2` roads and ALL upgraded intersection aprons (`152,135` cells), clearing misplaced 14–26 m infill blocks from Zhongshan (`Nanjing E & Songjiang`), Main Station (`Zhongxiao W & Guanqian`), and intersections across all 12 districts.
- **Sloped intersection-arm prop grounding (`tools/taipei/street_detail.py`):** Added `arm_road_y()` / `arm_sw_y()` so approach vehicles, scooters, lane arrows, drains, manholes, utilities, gantries, and MRT canopies follow sloped `mesh_y` road strips outside the flat apron disc.
- **WSL2 `.exe` stdin hangs (`tools/render_views.py`, `tools/dev_dashboard.py`):** Added `stdin=subprocess.DEVNULL` to `render_views.py` and `dev_dashboard.py` (`_run_wsl2_typeperf`, `_maybe_probe_egl`, `_run_nvidia_smi`), replaced permanent `break` on `samples_seen == 0` with 5 s backoff retry, and included `render_cli.exe`/`raytracer.exe` in `gpu_procs` — restoring live **Intel Iris Xe** GPU telemetry (`wsl2-typeperf`).

## [0.8.1] - 2027-01-01

### Changed
- Made `WASDQE` movement strictly **camera-relative** along the full orthonormal camera basis (`forward`, `right`, `up`) across both native C++ (`OrbitCamera::move_target` in `src/scene/scene.cpp`) and Web (`applyKeyboardCamera` in `web/src/controls.js`).
- Renamed `OrbitCamera cam;` → `look_cam;` in `tests/test_cpu_tracer.cpp` (eliminating `-Wshadow` warning) and added exact camera-relative `forward` / `right` / `up` displacement assertions on a pitched camera.
- Updated `README.md` version heading to `v0.8.1`.

## [0.8.0] - 2027-01-01

### Added
- **Live halfway-rendered preview on the local dashboard** (`http://127.0.0.1:8765/`) + pop-out `/live` window:
  - Added optional `PreviewCallback` + intermediate readback in `tools/render_egl.{h,cpp}` across both GL 4.3 Compute and GL 3.3+ Fragment FBO paths.
  - Added `--live-ppm <path>` and `--live-interval <sec>` atomic snapshot output (`.ppm.tmp` → rename + `.ppm.json` metadata) and sample-major progressive CPU preview passes to `tools/render_cli.cpp`.
  - Added zero-dep `tools/live_preview.py` (PPM parser, live metadata helper, `LIVE_HTML`, standalone server & optional desktop app-window opener).
  - Wired `/live`, `/api/live-preview`, `/live-preview.png` (cached PPM→PNG via `png_util.encode_png_rgb`), inline **Live Halfway Render Preview** card (double-buffered auto-refresh), and `preview-taipei` quick action into `tools/dev_dashboard.py`.
  - Wired `--live-ppm` (default `build/live_preview.ppm`), `--no-live-preview`, and optional `--open-window` into `tools/render_views.py`.
- **Eye-fixed in-place camera rotation (`OrbitCamera::look` / `lookCamera`)**: rotating the view keeps camera eye position completely stationary across native (`src/scene/scene.{h,cpp}`, `src/main.cpp`) and Web (`web/src/controls.js`, `web/src/markup.html`); made `Look` the default drag/arrow-key mode while keeping `Orbit` selectable.
- **Adjustable `WASDQE` movement speed**: added `Move Speed` slider (`0.05–25.0`) and `[` / `]` speed-scaling keys (`÷1.5` / `×1.5`, clamped `[0.02, 50.0]`) across native (`src/main.cpp`, `src/platform/`) and Web (`web/src/app.js`, `web/src/controls.js`, `web/src/markup.html`), plus steep-pitch horizontal forward fallback preventing `NaN`.
- **Cranley-Patterson + R2 plastic-constant sub-pixel jitter** (`vec2(0.7548776662, 0.5698402910)`) and decorrelated 3-stage RNG hash across GLSL 430/330/ES 300 (`src/tracer/shader_sources.h`), WebGPU (`web/src/backend_webgpu.js`), WebGL 2 (`web/src/backend_webgl2.js`), and CPU (`src/tracer/cpu_tracer.cpp`) to eliminate moiré patterns at zero extra ray cost.
- Unit tests in `tests/test_cpu_tracer.cpp` for eye-fixed `look()`, steep-pitch `move_target()`, and finite R2 jitter samples.

## [0.7.0] - 2027-01-01

### Added
- Generic PBR **`map_Ke` emissive texture map** support across C++ GPU/CPU (`src/scene/`, `src/io/`, `src/tracer/`), `tools/render_egl.cpp`, WebGPU (`web/src/backend_webgpu.js`), WebGL 2 (`src/tracer/shader_sources.h`), `web/src/obj_loader.js`, `web/src/math_bvh.js`, and `web/src/app.js`: expanded `GpuMaterial` 48 B → **64 B** (`emissive_rect`, `params.w = tex_flags` bitmask `1=albedo, 2=emissive`) and bumped `RTB1` binary scene format to **v2** (reader/compressor backwards-compatible with v1 & v2).
- Pixel-aligned `*_emissive.png` window-mask generator in `tools/taipei/materials.py` attached via `map_Ke` + `Ke` to all 8 facade materials, keeping PBR material type (e.g. `Coat` glass) intact while illuminating interior window panes cleanly inside exact mullions across all **82,025 buildings & Xinyi skyscrapers**.
- City-wide generic OSM road-network extractor **`tools/taipei/road_network.py`** (`build_road_graph()` finding **2,697 merged surface intersections** across all 12 districts; `build_city_arterial_roads_obj()` emitting terrain-hugging `roads_3d.obj` with asphalt, raised sidewalks, curbs, medians, dashes & arterial crosswalks).
- Generic rule-driven **`tools/taipei/street_config.json` v3** and refactored **`tools/taipei/street_detail.py`** building ANY real OSM intersection in each arm's true compass frame — watertight 24-gon asphalt aprons covering full corner diagonals, CCW-sorted raised corner sidewalk plazas, downward curb/sidewalk skirts closing sloping DEM drops, crosswalks, cantilever red signals, utility props, automatic building-facing *qilou* arcades/signs/balconies/ACs/water tanks, and unobstructed corner pedestrian camera hints (zero hardcoded prop coordinates).
- 6th official Taipei showcase viewpoint **`taipei_main_station_street`** (Zhongxiao W Rd & Guanqian Rd / Taipei Main Station) in `assets/scenes/taipei_views.json`.
- `has_emissive_map` assertion and `sizeof(GpuMaterial) == 64` check in `tests/test_cpu_tracer.cpp`.

### Changed
- Removed ALL floating `taipei_window_lit` rectangle patches from `tools/taipei/landmarks.py` (`2,142 → 1,168` tris) and removed the unused `_add_building_lit_windows()` helper from `tools/taipei/build_city.py`.
- Rebuilt `assets/taipei/taipei_city.rtb` (**12.49 MB** RTB v2, 17,660 bldgs, **523,364 tris**, 347,619 BVH, 72 mats, `1,040` prop instances) and `build/taipei/taipei_city.rtb` (**35.96 MB** RTB v2, 82,025 bldgs, **1,797,667 tris**, 1,165,649 BVH, 71 mats, `1,320` prop instances).
- Re-rendered all 6 official 512 SPP views (`taipei_city`, `taipei_street_view`, `taipei_street_twilight`, `taipei_main_station_street`, `taipei_dazhi_bridge`, `taipei_xiangshan_twilight`) into `docs/renders/` and updated `docs/GALLERY.md`, `README.md`, `AGENTS.md`, `src/scene/README.md`, `docs/ARCHITECTURE.md`, `tools/taipei/README.md`, and `.agents/skills/add-render-scene/SKILL.md`.

## [0.6.0] - 2027-01-01

### Added
- Generic analytical twilight sky gradient driven purely by sun elevation across GLSL 430, GLSL 330, WebGL 2 (`src/tracer/shader_sources.h`), WebGPU (`web/src/backend_webgpu.js`), and CPU (`src/tracer/cpu_tracer.cpp`) — zero scene-specific heuristics in the ray tracer.
- 5th official Taipei showcase viewpoint **`taipei_xiangshan_twilight`** (Xiangshan / Elephant Mountain dusk skyline) and `xiangshan_dusk` lighting preset in `assets/scenes/taipei_views.json`.
- Pure-data emissive architectural lighting materials (`taipei_window_lit`, `taipei_landmark_glow`, `taipei_landmark_beacon`) in `tools/taipei/materials.py`, plus flush interior lit-window strips on Xinyi skyscrapers (`landmarks.py`) and tall hero buildings (`build_city.py`).
- Smooth-normal (`vn`) subdivided river wave grids along major rivers (Keelung River around Dazhi Bridge) in `tools/taipei/build_city.py`.
- Generic `RTG1` riverside park terracotta bike paths (`河濱自行車道`) and light-gray concrete floodwall levees (`堤防`) in `src/io/ground_gen.cpp` and `web/src/obj_loader.js`.
- Expanded modular prop library to **34 reusable 1 cm-precision units** (`assets/props/`, `6,731` unique tris, `557` instances): added `vertical_sign_frame`, `ac_unit_taipei` (`冷氣室外機`), `balcony_bay_unit`, `overhead_gantry_sign`, and `mrt_entrance_canopy`, plus hero-zone street-facing 3D balconies/ACs and Dazhi riverside floodwall/park trees in `tools/taipei/street_detail.py`.
- Bridge-corridor exclusion (`is_excluded_by_bridge()`) in `tools/taipei/bridges.py` and deterministic flat-basin urban infill synthesis (`_synthesize_urban_infill()`) in `tools/taipei/build_city.py`.

### Changed
- Rebuilt **Dazhi Bridge (`大直橋`)** as the accurate **asymmetrical tilted crimson fishhook arch (`釣竿式斜張橋`)** with white concrete box-girder deck, flared main pylon pier, and 22 taut fan stay cables.
- Upgraded Xinyi skyline silhouettes (`tools/taipei/landmarks.py`): Taipei 101 golden tiered uplights & spire beacon, Nan Shan Plaza folded split-crystal crown, Taipei Sky Tower stepped pleated massing, Fubon A25 & Cathay Landmark setbacks/beacons, and raised two-tiered golden **Grand Hotel (`圓山大飯店`)** with white marble balcony bands & palace wings.
- Refined procedural weathered asphalt (`0.36` sRGB, dry mineral `Coat` `Pr 0.68`, `Ks 0.28`), cooler realistic daylight window textures, discrete 4-panel recessed warm-LED *qilou* (`騎樓`) ceilings, steel-framed lower-emission vertical signs, fine twig forks & 18-tuft organic 4-green tree canopies, and tightened building UV scaling.
- Re-rendered all 5 official 512 SPP renders (`taipei_city`, `taipei_street_view`, `taipei_street_twilight`, `taipei_dazhi_bridge`, `taipei_xiangshan_twilight`) into `docs/renders/` and updated `docs/GALLERY.md` + `README.md`.

## [0.5.1] - 2027-01-01

### Fixed
- Used `git --no-optional-locks` in `tools/dev_dashboard.py` (`_run_git`) so periodic dashboard polling never creates `.git/index.lock` races with `git commit` on WSL2.

## [0.5.0] - 2027-01-01

### Added
- Procedural `256×256` street PBR textures (`tools/taipei/materials.py`): `asphalt_road.png` (mineral aggregate + tire-wear tracks), `sidewalk_pavers.png` (interlocking `30 cm` Taipei concrete blocks), and `curb_granite.png`, plus `taipei_road_green` (`綠底行穿線`) and `taipei_curb_red` (`紅線`).
- Expanded modular prop library (`assets/props/`, **29 reusable 1 cm-precision units**, `5,955` unique tris / `324` instances / `69` deduplicated materials): added `sedan_taxi_taipei` (`小黃`), `sedan_car_taipei`, `city_bus_taipei`, `shopfront_arcade_unit` (`騎樓`), `vertical_sign_unit` (`直式招牌`), `youbike_rack_unit` (YouBike 2.0), `planter_hedge_unit`, `drain_grate_unit`, `manhole_cover_unit`, and `lane_arrow_unit`.
- Digital countdown timer module on `traffic_signal_housing_3.obj`, organic 8-lobe 3-tone subtropical banyan `tree_canopy_unit.obj`, and brighter warm-white LED luminaires (`prop_lamp_glow` `Ke 7.5 6.4 4.6`).
- Smooth **24-segment crimson 3D box-rib fishhook arch + 16 taut white fan stay cables (`斜張鋼索`) + guardrails** for Dazhi Bridge (`tools/taipei/bridges.py`).
- Live **task progress % and ETA** on `tools/dev_dashboard.py`: throttled `[progress]` emission across `tools/render_egl.cpp`, `tools/render_cli.cpp`, `tools/render_views.py`, and `tools/taipei/build_city.py`, nested `render_views` + GPU/CPU rollup, heuristic fallbacks, header pill, Active Task Progress card, and inline job/log bars.

### Changed
- Re-rendered official 512 SPP `docs/renders/taipei_street_view.png`, `taipei_street_twilight.png`, and `taipei_dazhi_bridge.png` with the upgraded streetscape and Dazhi Bridge.
- Upgraded `generate_taipei_materials()` default texture size to `256` in `tools/taipei/build_city.py`, emitting meter-tiled UVs on all street/sidewalk/curb slabs in `tools/taipei/street_detail.py`.
- Rebuilt `assets/taipei/taipei_city.rtb` (`7.97 MB`, 358,836 tris, 69 mats) and `build/taipei/taipei_city.rtb` (`23.49 MB`, 1,352,814 tris, 69 mats).

## [0.4.0] - 2027-01-01

### Added
- `ObjAssetCache` in `src/io/obj_loader.{h,cpp}` for single-parse OBJ/MTL/PNG caching and material deduplication (reducing Taipei materials `137 → 52`, `-62%`), plus recursive `.scene` `include` directive in `src/io/scene_loader.cpp` (`depth <= 8`).
- Modular zero-trademark 1 cm-precision reusable prop & sub-unit library (`tools/taipei/prop_library.py` → `assets/props/`, 19 standalone `.obj` units / `2,948` unique tris): `pole_base_plinth`, `traffic_mast_cantilever`, `traffic_signal_housing_3`, `signal_lens`, `pedestrian_signal_post`, `street_sign_blade`, `street_lamp_pole`, `street_lamp_arm`, `bollard_post`, `tactile_tile_unit`, `zebra_stripe_unit`, `utility_box_taipei`, `bus_shelter_unit`, `hydrant_taipei`, `trash_bin_taipei`, `scooter_taipei`, `tree_trunk_unit`, `tree_canopy_unit`, and `rooftop_water_tank`.
- Version-controlled JSON configuration & replayable multi-view render pipeline: `tools/taipei/street_config.json`, `assets/scenes/taipei_views.json`, `tools/render_views.py`, `Makefile` targets `preview-taipei-views` / `render-taipei-views`, and `render_cli` `--sun/--sky/--haze/--sun-direct` lighting overrides.
- Official 512 SPP multi-location/multi-lighting Taipei showcase in `docs/GALLERY.md` and `README.md`: `taipei_street_view.png` (afternoon sun, SW red-light sidewalk), `taipei_street_twilight.png` (blue-hour twilight boulevard & glowing bus shelters/lamps), and `taipei_dazhi_bridge.png` (midday Keelung River waterfront → crimson Dazhi Bridge → Grand Hotel).

### Changed
- Refactored `tools/taipei/street_detail.py` to emit compact continuous roadway slabs (`868` tris) plus `street_instances.scene` (`290` prop instances across Xinyi & Keelung, nearby low-rise rooftops, and the Dazhi Bridge riverside promenade).
- Rebuilt `assets/taipei/taipei_city.rtb` (`7.26 MB`, 341,972 tris, 52 mats) and `build/taipei/taipei_city.rtb` (`22.79 MB`, 1,335,950 tris, 52 mats).

### Fixed
- Lowered degenerate-triangle thresholds (`1e-11f` in `obj_loader.cpp`, `1e-22` squared cross in `tools/taipei/geometry.py`) so millimeter/centimeter-scale prop geometry such as `signal_lens.obj` is never dropped.

## [0.3.1] - 2027-01-01

### Added
- Centimeter-precision 3D intersection streetscape (`tools/taipei/street_detail.py`, `4,872` tris) at Xinyi Rd Sec. 4 & Keelung Rd: raised 20 cm curbs & sidewalks, yellow tactile paving, steel bollards, zebra crosswalks, scooter waiting box, Taiwanese cantilever traffic lights & dual pedestrian signals with emissive red aspects, street lamps, and boulevard trees.
- Configurable vertex precision (`xz_decimals`, `y_decimals`) in `ObjBuilder` (`tools/taipei/geometry.py`).

### Changed
- Replaced elevated `docs/renders/taipei_street_view.png` with a true `1.70 m` pedestrian eye-level 512 SPP render waiting at a red light looking down Xinyi Rd toward Taipei 101.
- Rebuilt `assets/taipei/taipei_city.rtb` (`6.62 MB`, 309,989 tris) and `build/taipei/taipei_city.rtb` (`22.84 MB`, 1,303,491 tris).

## [0.3.0] - 2027-01-01

### Added
- Open-data 12-district Taipei City 3D pipeline (`tools/taipei/`), Mapzen/SRTM `z=12` DEM, 71,389-building full city (`build/taipei/taipei_city.rtb`) + 16,580-building web showcase (`assets/taipei/taipei_city.rtb`), 2-tier OBB urban fabric, 9 bridges, 15 trademark-free landmarks, and `docs/DATA_LICENSES.md`.
- Compact `RTB1` binary scene format (`src/io/rtb_loader.{h,cpp}`, `tools/pack_rtb.cpp`, `tools/compress_rtb.py`) with prebuilt 8-bin SAH BVH (`stack[64]`, near-child-first traversal) + zlib/PNG compression, plus Web `Load Real OSM` button and `.rtb` drag-and-drop.
- Compact `RTG1` vector ground/road format (558 KB, 19,344 OSM road ways) with on-the-fly 1K/2K/4K ground texture synthesizers in C++ (`src/io/ground_gen.{h,cpp}`, `--ground-res`) and Web HTML5 `<canvas>` (`Ground 1K/2K/4K` selector).
- Direct Sun NEE shadows (`u_sun_direct` with MIS sun-disc suppression), golden-hour sky & exponential distance haze (`u_sun_dir_haze`), and Fresnel `Coat` material (`MaterialType::Coat = 4`).
- Official 512 SPP `taipei_city.png` and `taipei_street_view.png` (Xinyi Rd → Taipei 101, 4K roads) renders in `docs/GALLERY.md` and `README.md`.
- Zero-dependency local dev progress dashboard (`tools/dev_dashboard.py`, `make dashboard`) with live CPU/RAM/GPU telemetry (`/proc`, `render_cli --gpu-info`, `nvidia-smi`/DRM/WSL2 `typeperf.exe`), process monitor, task log tailing, whitelisted quick actions, render comparison, and local `/web/` hosting.
- `render_cli` `--cam`, `--out-name`, `--ground-res`, and `--gpu-info` flags.

### Changed
- Deduplicated GLSL shaders, GL definitions, scene presets, and PNG encoder (`tools/png_util.py`) into single sources of truth.
- Added parallel incremental `Makefile` builds (`build/obj/{linux,san,win}` with `-MMD -MP`), multi-threaded `CpuTracer`, and parallel Python asset/PNG tools.

### Fixed
- Mesa D3D12 2 s WDDM TDR and `eglTerminate()` hang on 500k+ triangle street-canyon renders in `tools/render_egl.cpp`.

## [0.2.0] - 2027-01-01

### Added
- Zero-dependency portable 3D asset pipeline under `src/io/`:
  - Pure-C++23 PNG decoder (`png_loader.cpp`, full RFC 1950/1951 DEFLATE inflate + all 5 scanline filters).
  - Wavefront `.obj` + `.mtl` importer (`obj_loader.cpp`, fan-triangulation, negative indices, smooth/flat normals, transforms, `map_Kd` PNG textures).
  - Declarative `.scene` manifest & standalone `.obj` loader (`scene_loader.cpp`) with auto-framing.
- BVH acceleration structure (`src/scene/bvh.cpp`, max depth 28) and shelf-packed `RGBA8` texture atlas (`Scene::finalize()`).
- Shared 16-byte aligned structs `GpuMaterial` (48 B), `GpuTriangle` (112 B), and `GpuBvhNode` (32 B) across C++, OpenGL 4.3 Compute, GL 3.3+ Fragment FBO (`texelFetch` data textures), and WebGPU/WebGL 2.
- Curated showcase scene `crystal_shrine` (*Crystal Shrine*) with generated portable assets under `assets/` (`tools/gen_assets.py`).
- CLI file loading (`./raytracer [path.obj|path.scene]`, `./build/render_cli --file <path>`).
- Web Preview client-side `.obj` / `.mtl` / `.png` file picker & drag-and-drop, JS BVH builder, texture atlas packer, and *Crystal Shrine* preset.

## [0.1.0] - 2026-12-31

### Added
- Zero-dependency C++23 GPU path tracer (OpenGL 4.3 compute shader + `std430` SSBOs) and matching pure-C++ CPU debug path tracer with single-pixel inspection (`Shift + LMB`).
- DIY Win32+WGL and Linux X11+GLX platform layers with RAII handles (`WindowPtr`, `GfxPtr`, `GpuBuffer`, `GpuTexture`, `GpuProgram`).
- DIY immediate-mode UI with compile-time `constexpr` 8x8 ASCII font atlas.
- Multi-scene preset registry (`showcase` / *Studio Spheres* and `cornell_orbs` / *Prism Atrium*) with live scene switching.
- Headless multi-threaded render CLI (`tools/render_cli.cpp`) and zero-dependency PNG converter (`tools/ppm_to_png.py`).
- Self-contained interactive Web Preview (`web/index.html`) using WebGPU compute with automatic WebGL 2 fallback, plus Blogspot embed generator (`tools/build_web.py`) and GitHub Pages workflow.
- SemVer 2.0.0 versioning (`VERSION`, `src/version.h`, `tools/bump_version.py`).
- Documentation (`docs/ARCHITECTURE.md`, `docs/GALLERY.md`) and Antigravity workspace rules/skills (`AGENTS.md`, `.agents/skills/`).
