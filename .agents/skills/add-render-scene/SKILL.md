---
name: add-render-scene
description: >-
  Use this skill whenever adding a new rendering feature, material, geometry, or
  example scene preset to showcase in docs/GALLERY.md, README.md, and web/index.html.
---

# Add Render Scene

1. **Register in C++ (`src/scene/scene.h` & `src/scene/scene.cpp`):**
   - Implement `Scene create_<id>_scene()` with framing tuned so the camera does not clip geometry.
   - Avoid giant spheres (`radius >= 500`) in float32 — use `radius = 60.0f` to `100.0f` to prevent acne.
   - Append a `ScenePreset{"<id>", "<Display Name>", "<description>", &create_<id>_scene}` entry to `kScenePresets`.
2. **Mirror in Web Preview (`web/index.html`):**
   - Add matching entry to `SCENES` (each sphere is 12 floats: `cx, cy, cz, r, ar, ag, ab, matType, rough, ior, emission, 0`).
   - Add `<option value="<id>"><Display Name></option>` to `<select data-role="scene">`.
   - Keep `MAX_SPHERES` >= the largest scene sphere count.
3. **Render Headlessly:**
   ```bash
   make render-examples
   ```
   *(Uses headless EGL GPU automatically when available; pass `--backend cpu` or `--backend gpu` to override. Single fast preview: `./build/render_cli --scene <id> --backend auto --width 800 --height 450 --spp 512 --bounces 8 --out-dir docs/renders && python3 tools/ppm_to_png.py --remove-ppm docs/renders/<id>.ppm`.)*
4. **Visually Inspect:**
   - Open `docs/renders/<id>.png` with `read_file` and verify orientation (+Y up), exposure, reflections/refractions, and no NaN/black/clipped artifacts.
5. **Update Docs & Validate:**
   - Append an entry (version, settings, showcased features) to `docs/GALLERY.md`.
   - Optionally add the thumbnail to the `README.md` table.
   - Run `make check` to validate native builds and `web/blogspot-embed.html`.

## Learned Notes
- **WSL2 Mesa D3D12 GPU path:** Headless EGL exposes `D3D12 (Intel(R) Iris(R) Xe Graphics)` at OpenGL 4.1 Core (no GL 4.3 compute). `render_cli` automatically picks the **GL 3.3+ Fragment FBO** path (`RGBA32F` additive blend, up to 64 spheres) — rendering `800x450` at 512 SPP in ~3.2s total (~14× faster than 8-thread CPU's ~45s).
- **Float32 sphere precision:** Use `radius = 60.0f..100.0f` (never `1000.0f`) for Cornell walls/floors to avoid single-precision intersection acne.
- **Visual parity check:** Always open every regenerated PNG via `read_file` before committing; verify +Y-up orientation (GL/CPU bottom-left flipped for PPM, WebGPU flips `uv.y = 1.0 - ...`), exposure, and absence of black/NaN artifacts.
- **Non-tiling ground map UV clamp:** Shaders wrap UVs via `fract(hit_uv); wrapped.y = 1.0 - wrapped.y;`. For non-tiling baked ground maps (`taipei_ground.png`), clamp mesh UVs to `[0.001, 0.999]` (`u = 0.001 + 0.998*fx`, `v = 0.999 - 0.998*fz`) so `fract(1.0) == 0.0` never causes edge stripes.
- **Compact OBJ exports:** In `tools/taipei/geometry.py`, deduplicate `v`/`vt`/`vn`, emit 4-vertex quad faces, and group `usemtl` blocks once per material — cuts total `assets/taipei/` disk size ~3× (29 MB → 11 MB) with zero geometry loss.
- **Fresnel `Coat` `.mtl` rule:** Keep conductive metals as `Pm >= 0.5 || illum == 3 || illum == 5` (`Metal`), and use `illum 2` + `Ks > 0.5` + `Pm 0.0` + `Ni 1.33/1.52` for Fresnel-coated glass/water (`MaterialType::Coat = 4`).
- **GitHub Pages asset URLs:** Resolve `../assets/` in `web/src/obj_loader.js` by stripping `/web`, `/web/`, or `/web/index.html` cleanly, and gate HTTP fetches with `data-rt-mode="standalone"` so `web/blogspot-embed.html` (`embed`) never issues external requests.
- **Direct Sun NEE MIS rule:** When `u_sun_direct > 0.0`, suppress the sky sun disc (`allow_sun_disc = false`) after diffuse / Coat-diffuse bounces to prevent double-counting & fireflies while keeping `allow_sun_disc = true` on specular/metal/dielectric/Coat-specular paths.
- **`RTB1` binary scene format:** `make taipei-showcase` / `make taipei-full` pack `.scene` → raw `.rtb` via `build/pack_rtb` then compress atlas (PNG) + payload (zlib level 6) via `tools/compress_rtb.py` (~23% ratio, zero JS BVH build via `DecompressionStream("deflate")`).
- **2-tier OBB urban fabric:** Use `simplify_obb=True` (`footprint_to_obb_xz`, 5 quads = 10 tris) for low-rise buildings `< 20 m` so even all 71,389 Taipei OSM buildings fit in ~1.3M tris (`22.7 MB` `.rtb`) and render at 512 SPP on Intel Iris Xe EGL GPU in ~54 s.
- **On-the-fly `RTG1` vector ground maps:** Instead of committing huge blurry ground PNGs, `tools/taipei/ground_map.py` packs `256×256` decimeter DEM + parks + Douglas-Peucker-simplified OSM roads into `taipei_ground.rtg` (**558 KB** for 19,344 road ways). Both C++ (`src/io/ground_gen.cpp`, `--ground-res 4096`) and Browser (`web/src/obj_loader.js`, HTML5 `<canvas>`) synthesize crisp AA roads, curbs, medians, and lane markings on the fly.
- **Data-driven JSON configs & replayable renders:** Externalize camera angles, lighting presets, quality profiles (`preview`/`official`), and streetscape prop layouts into version-controlled JSON (`assets/scenes/taipei_views.json`, `tools/taipei/street_config.json`) driven by `tools/render_views.py` so tuning shots never requires modifying or recompiling C++ code.
- **Keep the ray tracer strictly generic:** Never add scene-specific shader heuristics (e.g., color-keyed lit-window detectors or material-IOR water-ripple hacks) in `src/tracer/` or `web/src/`. Express scene-specific visual details through standard portable data — emissive `.mtl` quads (`taipei_window_lit`, `taipei_landmark_glow`, `taipei_landmark_beacon`), smooth `.obj` vertex normals (`vn`) on subdivided water grids, and `Coat` roughness/albedo maps.
- **Mesa D3D12 WDDM TDR black frame check:** When a GPU render pass stalls and finishes the remaining SPP abruptly (`~0.1 s`), the output PNG shrinks to `~1 KB` (all black). Always inspect PNG file sizes & open every render via `read_file`, and retry any affected view individually.
- **Generic PBR `map_Ke` emissive textures (`GpuMaterial` 64 B, RTB v2):** Instead of floating emissive rectangle patches over walls, attach a standard Wavefront `.mtl` `map_Ke` emissive mask texture (pure black on mullions/frames, interior glow inside lit panes). `Scene::finalize()` shelf-packs both albedo (`tex_flags & 1`) and emissive (`tex_flags & 2`) into the single atlas across C++ GPU/CPU, WebGPU, and WebGL 2, keeping PBR material type (e.g. `Coat` glass) intact while adding pixel-exact window emission on every bounce.
- **Generic OSM intersection aprons & corner plazas:** When building 3D intersections over sloping DEM tiles, size the central asphalt disc to `hypot(apron_r, max_hw) + 0.022`, close disc/sidewalk edges with downward skirts (`max(skirt_drop, y_apron - min_ty + 0.08)`), sort arms CCW, and seal adjacent corners (`arm[i] +r` -> `arm[i+1] -r`) with raised `taipei_sidewalk` corner plaza quads. Place corner pedestrian cameras in front of the signal mast (`s_xw0 + xw_w * 0.45`, right beside tactile paving).
- **2-level TLAS/BLAS instancing (`GpuInstance` 32 B, `RTB1` v3) & planar-UV aprons:** Emit reusable street props via `.scene` `instance` directives so 116k+ city-wide props share 38 unique BLAS meshes (`+2 MB` compressed over static-only!). Always use planar world-space UVs `(x * UV_ASPHALT, z * UV_ASPHALT)` on circular intersection discs to avoid radial asphalt streaking, exclude all `hw_class >= 2` roads & upgraded aprons from synthetic urban infill, and ground approach props on sloped `arm_road_y`/`arm_sw_y` outside the flat apron disc.
- **Texture-baked road markings & UV clamping (`fract()`):** Bake lane dashes, double-yellow centerlines, shoulders, emerald crosswalks, stop bars, and red curbs directly into `256×256` asphalt textures instead of floating paint decals (eliminates 140k+ fragile triangles & z-fighting). Clamp across-road `U` and non-tiling crosswalk `V` to `[0.008, 0.992]` so `fract(1.0) == 0.0` never wraps across atlas tiles; remember `wv = 1.0 - fract(v)` maps `v=0` to the bottom PNG row (`y=size-1`).
- **Never hardcode `normal=(0,1,0)` on sloped terrain-conforming roads:** If a sloped triangle tilts toward the viewer (`dot(geom_n, rd) < 0`) while a forced `(0, 1, 0)` shading normal faces away (`dot(vn, rd) > 0` for uphill rays `rd.y > 0`), the tracer flips `hit_n` downward and shoots shadow/bounce rays straight underground into pure black! Omit forced vertical normals on sloped road/apron/crosswalk meshes so `ObjBuilder` emits true geometric normals.
- **Bare-earth morphological DTM filter for SRTM DSM:** Mapzen Terrarium z12 is SRTM 30 m *surface* radar that reflects off downtown skyscrapers (fake `19–38 m` hills at Taipei Main Station and Xinyi/Keelung). Apply a fast `240×300` separable morphological opening (`r=3`, blended to raw heights between `35–70 m`, + 2-pass `3×3` binomial smooth `< 50 m`) shared via fork across district workers to restore realistic flat basin grades while keeping surrounding mountains crisp.
- **Fast RTB packing under WSL2 `/mnt/c` (9p):** Cache `resolve_asset_path()` across `124k+` `instance` lines, read OBJs whole-file with `std::strtof` + lock-free `preload_objs_parallel()`, build BLAS/TLAS via disjoint-slice frontier threads in `bvh.cpp`, buffer `save_rtb_file()` with a 1 MB `pubsetbuf`, and compress RTB payloads via `pigz`-style RFC 1950 chunked zlib (`zdict` 32 KB overlap, `ThreadPoolExecutor`) in `tools/compress_rtb.py` (`pack_rtb` dropped `57.9 s → 6.1 s`!).
- **Generic 2-level `RTG1` terrain detail overlay (`u_detail_tex`, `u_detail_rect`, `u_detail_mat`):** Instead of fragile 3D surface road/apron/sidewalk meshes, `rasterize_rtg_region()` (`src/io/ground_gen.cpp`) activates `street_mode` when `px_per_meter >= 2.0f` to synthesize a camera-centered `320 m × 320 m @ 4096 px` (`7.8 cm/px`) detail tile via `Scene::update_ground_detail()` (zero GPU struct changes!). Keep only elevated viaducts (`layer >= 1`) + instanced piers as 3D meshes; ground street props directly on `terrain.obj`.
- **Filtering underground OSM buildings (`tools/taipei/loaders.py`):** Full OSM building fetches (`way["building"]` + `way["building:part"]` + `relation["building"]`) pull in underground malls & MRT stations (e.g., `站前地下街`, `捷運松江南京站`) that extrude above ground over intersections. Filter `location=underground`, `tunnel=yes`/`building_passage`, `building:levels=0`, and negative-layer transit/retail footprints lacking above-ground height/levels via `_is_underground_building()`, while preserving hillside `residential`/`apartments`/`house` tagged `layer=-1`.
- **2D point-in-polygon negative-`dz` guard (`tools/taipei/street_detail.py`):** In `_point_in_poly_2d()`, never write `max(z2 - z1, 1e-12)` — negative `dz` silently becomes `+1e-12` and breaks `inside_building()`. Always guard with `dz = z2 - z1; if abs(dz) > 1e-12`.
- **Parallel mirror-locked Overpass & DEM fetch (`tools/taipei/fetch_open_data.py`):** Spread district queries across all 3 Overpass mirrors with a per-mirror `threading.Lock` + `0.85 s` gap (`ThreadPoolExecutor(max_workers=3)`) and fetch S3 Terrarium DEM tiles with 8 threads while emitting `[progress]` lines for the dashboard.

