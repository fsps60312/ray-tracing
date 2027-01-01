# Closed Modeling & Rendering Q&As

> **Decision log** of resolved modeling, urban-generation, shader, performance, and WebGPU/Wasm questions in `ray-tracing`.
> Active unresolved questions live in [`QA_OPEN.md`](QA_OPEN.md).

---

## 1. Architecture & Scene Representation

### C-01 — Are the 125,952 Taipei buildings pre-baked into the 3D model?
* **Resolution:** **Hybrid.** The full interactive scene (`assets/taipei/taipei_city.rtp`, **`15.06 MB`**) stores compact parametric footprints (`ProcBuildingDesc`, `sweep`, `pillar`, `station`, `terrain_dem`, `prop_inst`) and extrudes buildings **on the fly** in C++/Wasm (`src/io/proc_mesh.cpp`) with camera-adaptive 4-tier LODs. The static snapshot (`assets/taipei/taipei_city.rtb`, **`19.63 MB`**) is pre-baked for lightweight showcase tests.
* **References:** `src/io/rtp_loader.{h,cpp}`, `src/io/proc_mesh.{h,cpp}`, `tools/taipei/build_city.py`.

### C-02 — How do we keep C++ desktop and Web Preview logic from drifting apart?
* **Resolution:** **Wasm Single Source of Truth (SSOT).** Shared non-trivial logic (scene/RTP loading, BVH, `RTG1` ground synthesis, `CameraScript`, `NavOverlay`, `Vehicle3D` 3D physics) is written once in C++23 and compiled to `build/rt_core.wasm` (SIMD128 + LTO) exposed via `src/wasm/wasm_api.cpp`. JS stays a thin WebGPU/DOM presenter.
* **References:** `src/wasm/wasm_api.cpp`, `tools/test_wasm.mjs`, `AGENTS.md`.

### C-03 — Is a WebGL 2 fallback necessary alongside WebGPU Compute?
* **Resolution:** **Dropped.** Maintaining twin GLSL/WGSL compute-vs-fragment paths slowed feature velocity and caused quality divergence; modern browsers expose WebGPU Compute (with Wasm SSOT), so the Web preview targets WebGPU Compute cleanly with zero CDN dependencies.
* **References:** `web/src/backend_webgpu.js`, `tools/build_web.py`.

---

## 2. Urban Modeling & Taipei Rules

### C-04 — How do we eliminate z-fighting across surface roads, sidewalks, and lane markings?
* **Resolution:** Draw all surface roads, sidewalks, granite slabs, crosswalks, bikeways, and MOTC markings directly into the **on-the-fly 3-ring `RTG1` terrain detail texture** (`src/io/ground_gen.cpp`), render Pass 3 in **global layer order** (`3A1` pavers → `3A2` curbs → `3B` asphalt → `3C` markings → `3D` junctions → `3E` bikeways), stamp `PreJunc` crosswalk discs into `strip_owner = 0xFFFFu` before Layer `3C` so red/white curbs stop crisply outside crosswalks, and hard-cap low 3D `Sidewalk`/`Wall` sweeps at `d <= 3.4` (`340 m`).
* **References:** `src/io/ground_gen.cpp`, `src/io/proc_mesh.cpp`.

### C-05 — Why did downtown Taipei Main Station and Xinyi show fake `19–38 m` hills?
* **Resolution:** Mapzen Terrarium z12 derives from SRTM 30 m *surface* radar (DSM), which bounces off skyscraper roofs. Applied a bare-earth separable morphological opening (`r=3` on `240×300`, blended smoothly to raw elevations between `35–70 m`, plus 2-pass `3×3` binomial smoothing `< 50 m`), restoring flat basin grades while keeping surrounding mountains crisp.
* **References:** `tools/taipei/loaders.py`, `tools/taipei/build_city.py`.

### C-06 — Why were ~33% of buildings duplicated, standing in rivers, or rendered as thin toothpicks?
* **Resolution:** Adjacent `DISTRICTS` bboxes overlapped (`63,512` duplicates). Enforced 1:1 nearest-center ownership (`_district_owns_point()`), rejected footprints overlapping `water_polys` (centroid or `>= 2` corners), and dropped micro-footprints (`area < 10 m²`) and tall slivers (`height >= 12 m && eff_w < 2.2 m`, `-2,280` fake columns).
* **References:** `tools/taipei/build_city.py` (`v0.20.0`).

### C-07 — Why did underground malls and MRT stations extrude over surface intersections?
* **Resolution:** Filtered subsurface footprints in `_is_underground_building()` (`location=underground`, `tunnel=yes`/`building_passage`, `building:levels=0`, and negative-layer transit/retail footprints lacking above-ground height/levels) while keeping hillside `residential`/`apartments`/`house` tagged `layer=-1`.
* **References:** `tools/taipei/loaders.py`.

### C-08 — Why did banyan trees look like smooth "balloons" and stall Intel Iris Xe renders?
* **Resolution:** Nested smooth radial ellipsoids (`1,771+` overlapping tris) looked glossy/balloon-like and caused 10–40× SIMD warp-divergence slowdowns. Replaced with lean **flat-faceted jittered icosahedron clumps (`_add_foliage_clump`)** and single-crown BLAS geometry, eliminating balloon shading and cutting tree BLAS tris ~3×.
* **References:** `tools/taipei/prop_library.py` (`v0.34.0`).

### C-09 — Why did trees occasionally spawn inside arcades and buses clip corner crosswalks?
* **Resolution:** Mixing multiple resolutions in a single `occ_grid` hash caused cross-resolution misses. Replaced with a **metric `solid_grid`** (`cell = 0.12`, exact `(x, z, r)` squared-distance check), added `in_any_carriageway()` checks for all sidewalk props, and shifted stop-line buses behind stop bars.
* **References:** `tools/taipei/street_detail.py` (`v0.34.0`).

### C-10 — How do commercial storefront fascias avoid z-fighting against `shopfront_arcade_unit.obj`?
* **Resolution:** `shopfront_arcade_unit.obj`'s front fascia sits at local `z = -0.0205`, centered `0.016` from the building edge (`0.0365` total). Mounted all `storefront_*.obj` fascias at **`0.0370`** (`5 cm` proud) on arcades and `0.0045` on bare walls, and clamped vertical signs to `sy >= by0 + 0.044` (`>= 3.07 m` Taipei sidewalk headroom).
* **References:** `tools/taipei/street_detail.py`, `tools/taipei/prop_library.py` (`v0.35.0`).

### C-11 — Why were viaduct pier anti-collision collars buried underground?
* **Resolution:** `elevated_structures.py` embeds viaduct piers **`2.5 m`** (`0.025`) below terrain to prevent floating gaps on sloped ground. Extended `collar_y1 = min(-0.020, shaft_bot + 0.0365)` so **`1.15 m`** of tapered concrete anti-collision collar visibly rises above street level alongside twin elastomeric seismic bearings.
* **References:** `src/io/proc_mesh.cpp` (`v0.35.0`).

### C-12 — How do we encode official Taiwan/Taipei rules city-wide without hardcoded intersections?
* **Resolution:** Consolidated statutes & empirical studies into [`TAIPEI_URBAN_RULES.md`](TAIPEI_URBAN_RULES.md) and encoded them declaratively in `ground_gen.cpp` (all MOTC Art. 159–191 markings), `proc_mesh.cpp` (Art. 7/38/243 building & civil infra codes), `street_config.json` v5, `prop_library.py` (**81 zero-trademark OBJ units**, incl. 6 civic, 3 commercial, 11 MOTC road signs, 5 street-photo causal props), and `street_detail.py` (Art. 111 `no_park_zones`, 2-pass civic lower-bound backfill, O(1) 9-archetype commercial zoning scorer — `348,835` instances in `full`).
* **References:** [`TAIPEI_URBAN_RULES.md`](TAIPEI_URBAN_RULES.md), `v0.35.0` (`333d66b`).

---

## 3. Rendering Quality & Shader Physics

### C-13 — How should road names and hover highlights render without muddying road textures or resetting SPP?
* **Resolution:** Removed baked road names from asphalt textures; rendered dynamic bilingual road-name signs directly onto `street_sign_face.obj` & `street_lamp_sign_face.obj` atlas slots, implemented **occlusion-aware ray-cast hover picking** (interleaved + split BVH), and overlaid hover highlights without resetting progressive SPP accumulation.
* **References:** `src/ui/nav_overlay.cpp`, `src/tracer/shader_sources.h`, `web/src/backend_webgpu.js`.

### C-14 — How do we stop twilight streetlight fireflies and direct-sun double counting?
* **Resolution:** Clamped **indirect-bounce (`bounce > 0`)** emission to `min(em_add, 5.5)` while leaving direct camera hits (`bounce == 0`) unclamped so high-`Ke` lamps cast warm pools without fireflies. With `u_sun_direct > 0.0` (NEE MIS), suppressed the sky sun disc (`allow_sun_disc = false`) after diffuse / Coat-diffuse bounces while keeping it enabled on specular/metal/dielectric bounces.
* **References:** `src/tracer/shader_sources.h`, `src/tracer/cpu_tracer.cpp`.

### C-15 — Why did sloped terrain-conforming road triangles occasionally render pure black?
* **Resolution:** Hardcoding `normal = (0, 1, 0)` on a tilted triangle where `dot(geom_n, rd) < 0` but `dot(vn, rd) > 0` flipped `hit_n` downward and fired shadow/bounce rays straight underground. Omitted forced vertical normals on sloped road/apron/crosswalk meshes so `ObjBuilder` emits true geometric normals.
* **References:** `tools/taipei/geometry.py`, `.agents/skills/add-render-scene/SKILL.md`.

### C-16 — Why did occasional GPU `render_cli` outputs shrink to `~1 KB` all-black PNGs?
* **Resolution:** Mesa D3D12 WDDM TDR timeouts abort stalled GPU command buffers and write remaining SPP instantly (`~0.1 s`). Always verify rendered PNG byte sizes (`> 50 KB`) and open every render via `read_file`; retry any affected view individually.
* **References:** `.agents/skills/add-render-scene/SKILL.md`.

---

## 4. Performance, WebGPU/Wasm & Interactive Physics

### C-17 — How do we hit interactive 60 FPS ray tracing and realistic Drive Mode feel?
* **Resolution:** Implemented adaptive-count sparse randomized rays + Pull-Push interpolation, asynchronous CPU/GPU frame pipelining, `Vehicle3D` full 3D rigid-body/suspension/gearbox/reverse physics (SSOT in C++/Wasm), Drive Mode auto-switching to `Max Bounces = 1` & `Temporal Reproject = Off` (restored on exit), and `Flip Car (U)` in-place upright recovery (`drift = 0`).
* **References:** `src/physics/vehicle_3d.{h,cpp}`, `src/scene/async_updater.cpp`, `web/src/backend_webgpu.js` (`v0.33.0`).

### C-18 — Why did the WebGPU Drive Mode test car stop at `x = 44.291` (`0.61–1.16 km/h`) in `v0.35.0`?
* **Resolution:** Two causes: (1) a static `suv_van_taipei.obj` spawned at `(44.299, 11.225)`, `9.9 m` directly ahead of Ren'ai Blvd spawn `(44.20, 11.20)`; (2) `assets/taipei/taipei_city.rtp` was stale relative to `build/taipei/taipei_city.rtp`. Added declarative `drive_spawn_clearances` in `tools/taipei/street_config.json`, guarded static lane vehicles/scooters/ambulances in `street_detail.py` (`VEHICLES_IN_CORRIDOR=0`), and synced `assets/taipei/taipei_city.rtp` (`Drive Mode OK: 34.3 km/h`).
* **References:** `tools/taipei/street_config.json`, `tools/taipei/street_detail.py`, `tools/bench_web.mjs` (`v0.35.0`).

### C-19 — How do we prevent mobile long-press haptic vibration and horizontal Drive HUD jitter?
* **Resolution:** Added non-passive `touchstart`/`touchmove`/`touchend`/`touchcancel` `preventDefault()`, `contextmenu` suppression, `-webkit-touch-callout: none`, `user-select: none`, and desktop-only hover `title` attrs on touch buttons. Locked `.rt-drive-hud` to fixed `356px` (`316px` mobile) with `tabular-nums` and signed fixed-width G-force formatting (`hudW0 = hudWFwd = hudWRev = 356`).
* **References:** `web/src/styles.css`, `web/src/controls.js`, `web/src/app.js` (`v0.33.1`).

### C-20 — How are struct alignment and Y-axis orientation kept consistent across all 4 backends?
* **Resolution:** Locked `alignas(16)` byte sizes for `GpuSphere` (`48 B`), `GpuMaterial` (`64 B`), `GpuTriangle` (`112 B`), `GpuBvhNode` (`32 B`), `GpuInstance` (`32 B`), and `GpuCamera` (`64 B`) across C++, GLSL, CPU tracer, and WGSL. GL/CPU use bottom-left origin (`py=0` bottom); `tools/render_cli.cpp` flips rows for PPM and WebGPU flips `uv.y = 1.0 - ...`.
* **References:** `src/scene/scene.h`, `src/tracer/shader_sources.h`, `src/tracer/cpu_tracer.cpp`, `web/src/backend_webgpu.js`.

### C-21 — Should flat ground props (lane arrows, tactile tiles, storm drains, manholes) stay 3D meshes?
* **Resolution:** **No — texture-first in `RTG1`.** Removed all 3D placements of `lane_arrow_unit.obj`, `tactile_tile_unit.obj`, `drain_grate_unit.obj`, `manhole_cover_unit.obj`, and `zebra_stripe_unit.obj` (`0` instances in `street_instances.scene`) and added anti-aliased `draw_drain_grate_aa()` + `draw_manhole_cover_aa()` in `src/io/ground_gen.cpp` (`fine_street_mode`). Total instances dropped `59,499 → 54,614` (`showcase`) and `348,835 → 333,721` (`full`) even after adding overpass stairs, underpasses, and elevator kiosks.
* **References:** `src/io/ground_gen.cpp`, `tools/taipei/street_detail.py` (`v0.36.0`).

### C-22 — Were any MOTC road signs or ground markings mirrored, inverted, or facing backwards?
* **Resolution:** **Yes — caught & fixed via close-up visual audit (`tools/taipei/qa_render_audit.py`).** (1) `draw_lane_arrow_aa()` flipped left/right branches (`+t` is driver's RIGHT, `-t` is driver's LEFT in `draw_oriented_rect_aa`), yield triangles (`讓路線`) were upside-down, and 3-lane oneway `禁行機車` sat on the lane divider (`0.33 → 0.60 * hpx`); (2) `-Z`-facing sign props have `+X` = viewer's LEFT, `-X` = viewer's RIGHT, so `sign_speed_50_tw` (`"05" → "50"`), `sign_hook_turn_tw` (`↱`), `sign_oneway_tw` (vertical blue `↑`), and `sign_stop_tw` (crisp `停` glyph) were rebuilt with galvanized back plates; (3) Section 1/2/2f sign facing vectors now point outward toward approaching drivers.
* **References:** `src/io/ground_gen.cpp`, `tools/taipei/prop_library.py`, `tools/taipei/street_detail.py`, `tools/taipei/qa_render_audit.py` (`v0.36.0`).

### C-23 — How are MRT stations, varied underground exits, pedestrian overpasses & underpasses represented?
* **Resolution:** Added 5 official Taipei Metro line accent materials (`brown`, `red`, `green`, `orange`, `yellow` + `blue`) mapped via `line_color` in `loaders.py` & `elevated_structures.py` (`57` deduplicated elevated stations), added clerestory glass skylight ridges + ground-level entrance visors/totems in `generate_proc_station()`, expanded `prop_library.py` to **86 units** (`mrt_exit_box_canopy`, `mrt_exit_open_stair`, `mrt_exit_elevator`, `overpass_stair_tower`, `ped_underpass_entry`), fetched real OSM `taipei_underpasses.json` (`544` filtered portals → `293` full / `349` showcase placed), and grounded `overpass_stair_tower` at free `layer==1` skybridge ends (`1,121` full / `811` showcase).
* **References:** `tools/taipei/fetch_open_data.py`, `tools/taipei/loaders.py`, `src/io/proc_mesh.cpp`, `tools/taipei/elevated_structures.py`, `tools/taipei/prop_library.py` (`v0.36.0`).

### C-24 — Why were some vehicles traveling backward on one-way streets or wrong-lane near intersections?
* **Resolution:** Reversed OSM `oneway=-1` polylines (`flags |= 2`) in `loaders.py`, tracked signed `oneway_dir` (`0` two-way, `+1` outgoing, `-1` incoming) across `RoadArm` (`road_network.py`) and `LocalArm` (`ground_gen.cpp`) to suppress approach markings & stop-line vehicles on outgoing one-way legs, forced `oneway` mid-block vehicles and alley scooters to `rot_dir`, kept buses/scooters in outer right lanes (`0.72 * hw` two-way / `0.60 * hw` one-way), and aligned hospital/fire ambulances with right-hand curb flow (`-nz_e, +nx_e`).
* **References:** `tools/taipei/loaders.py`, `tools/taipei/road_network.py`, `src/io/ground_gen.cpp`, `tools/taipei/street_detail.py` (`v0.36.0`).

### C-25 — Were any placed Taipei prop types missing (`0` instances), and how is every sign, marking, and prop verified in-city?
* **Resolution:** Full 86-prop inventory caught **3 zero-instance self-collision bugs** in `tools/taipei/street_detail.py`: (1) `signal_controller_box.obj` (`0 → 478`) checked `hits_solid` at `0.013` after registering its own mast at `r=0.016` — moved to `0.022` and tested prior to `add_solid`; (2) `sign_no_entry_tw.obj` (`0 → 823`, `sign_oneway_tw.obj` `349 → 627`) collided with corner signal/ped-signal posts at `s_xw1 + 0.030` — offset to `0.048` (outgoing), `0.070` (`ONE WAY`), and `0.056` (`NO ENTRY`); (3) `civic_ambulance_taipei.obj` (`0 → 164`) collided with its own entrance solid radius (`0.0412 < 0.052`) — offset along facade `±0.060` (`n_off ∈ (0.034, 0.044)`). Built `tools/taipei/find_verify_views.py` + `assets/scenes/taipei_verify_views.json` covering **71/71 placed prop types (67 views, incl. both road-name sign faces)** + **11 MOTC road-marking views** (`78/78` rendered & visually verified via `read_file`).
* **References:** `tools/taipei/street_detail.py`, `tools/taipei/find_verify_views.py`, `assets/scenes/taipei_verify_views.json`, `docs/GALLERY.md` (`v0.37.0`).

### C-26 — Why did Chinese text on pavement stencils, the yield sign, and Win32 road-name signs look blocky or fringed?
* **Resolution:** Replaced crude rectangular pavement blobs (`慢`, `禁行機車`, and 5 solid white squares for Art. 177 `公車停靠區`) with original zero-dependency geometric sans-serif (`黑體`) vector stroke tables (`src/io/cjk_stencils.h`, `static constexpr` for GCC 11 ASan safety) rasterized via AA capsules in `src/io/ground_gen.cpp`. Replaced the 3 placeholder bars (`≡`) on `sign_yield_tw.obj` with geometric `讓` strokes and sharpened the hollow `口` on `sign_stop_tw.obj` (`prop_library.py`). Switched Win32 GDI road-name sign rasterization from `CLEARTYPE_QUALITY` to `ANTIALIASED_QUALITY` (`src/ui/nav_overlay.cpp`) to eliminate colored RGB sub-pixel fringes on emerald-green 3D textures (`中山南路`, `襄陽路`).
* **References:** `src/io/cjk_stencils.h`, `src/io/ground_gen.cpp`, `src/ui/nav_overlay.cpp`, `tools/taipei/prop_library.py` (`v0.37.0`).
