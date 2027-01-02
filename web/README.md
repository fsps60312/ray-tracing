# `web/`

Zero-CDN, self-contained interactive browser path tracer for GitHub Pages (`https://fsps60312.github.io/ray-tracing/web/`) and Blogspot raw HTML embedding.

## Files
- `src/` — modular CSS, HTML, JS, and WebGPU sources (`src/README.md`).
- `index.html` — generated single-file GitHub Pages preview using **WebGPU Compute** and inlined zlib-compressed `build/rt_core.wasm` (**~114 KB** compressed, **~300 KB** raw).
- `videos.html` — standalone zero-CDN GitHub Pages demo video gallery (theater player, speed/loop/prev/next controls, URL hash selection, script downloads, and poster grid) backed by `../render/current-videos/`.
- `heroes.html` — generated zero-CDN Hero Buildings Provenance Catalog & Live 3D `.obj` Viewer (`web/src/heroes.html`, built by `make web`) displaying implementation dates, authoring method/steps, quality tier, upgrade notes, and live WebGL2 3D previews parsed via the C++23 Wasm SSOT OBJ loader (`rt_obj_parse`).
- `blogspot-embed.html` — generated snippet extracted by `make web` (`tools/build_web.py`); paste directly into a Blogspot post in *HTML view*.
- Powered by a **C++23 WebAssembly SSOT core** (`src/wasm/wasm_api.cpp`, `src/wasm_bridge.js`): runs `RTB1`/`RTP1`/`RTG1` decoding, adaptive 125k-building multi-LOD, 8-bin SAH BVH/BLAS/TLAS, C++ SIMD hot/cold `TriGeom`/`TriShade` splitting, and 3-ring ground detail rasterization off the main thread in an inline **Blob Web Worker**, while keeping synchronous `CameraScript` parse/eval/export on a lightweight 2 MB main-thread instance.

## Invariants
- Keep all CSS inside `src/styles.css` strictly scoped under `.rt-app` (no global `html`/`body` rules).
- `VERSION` is injected automatically into `data-rt-version` and visible badge (`>vX.Y.Z<`) by `make web`.
- Flip Y in WebGPU compute (`uv.y = 1.0 - ...`) to match +Y-up OpenGL/CPU orientation.
- Do not edit generated `index.html` or `blogspot-embed.html` by hand — edit `src/*` or C++ core and run `make web`.
- Supports standalone mouse-only (`Drag Tool` + right/middle pan + wheel + dblclick), keyboard-only (focus canvas: Arrows, `WASD`/`QE`, `[`/`]`, `+`/`-`, `O` overlay, `V` 3D car drive mode, `F` fullscreen, `R`, `N`, `1`/`2`/`3`/`4`, `0`), multi-touch touchscreen (1F inverted look/orbit, 2F pan+pinch with infinite forward dolly, 3F vertical drag move speed, on-canvas `− / preset / + / HUD / DRV / ⛶` bar, dbltap), and touchpad (2F scroll/pinch + `2F / Wheel` mode).
- Includes interactive **6-DOF 3D Car Driving Mode** (`V` / `DRV` button / `Drive Car (V)`): shared C++23→Wasm SSOT physics (`rt_drive_*`) calibrated to a real 2.0L turbo AWD sport sedan (`1540 kg`, `52/48` weight balance, `0–100 km/h` in `6.27 s`, `100–0 km/h` ABS in `39.1 m`), rendered via a reserved dynamic mini-BVH tail slice with **zero extra GPU storage bindings** (`8` total) at **~60 FPS** in Taipei City with speedometer/gear/RPM/4-wheel telemetry HUD, `Chase/Hood/FPV/Orbit` cameras (`Tab`), handbrake drift (`Space`), and mobile touch pedals.
- Includes toggleable **Navigation & Road Overlay** (`O` / `HUD` / `Overlay` checkbox) powered by the C++23 Wasm SSOT nav core (`rt_nav_*`): crisp `44×44` SVG compass rose + heading/pitch, world `(X,Y,Z)` + TWD97→WGS84 GPS + altitude, nearest road & cross-street, up to 12 3D-perspective-tilted road labels (`assets/taipei/road_labels.json` v2, lazy-loaded in standalone mode with offline Wasm fallback), and interactive hover-to-highlight road polylines on `<canvas class="rt-road-hl">`.
- Supports client-side `.obj` / `.mtl` / `.png` / `.rtb` / `.rtp` / `.json` file picker (**Load File / .JSON**), canvas drag-and-drop, and **Export Cam** (`C`) to save/replay the exact camera pose, scene preset, bounces, and lighting as a `version: 1` CameraScript JSON compatible with C++ `--script` and `tools/render_video.py`.
- Standalone `index.html` (`data-rt-mode="standalone"`) auto-loads `../assets/taipei/taipei_city.rtp` (**13.43 MB** single request, **125,952** buildings, **13,775** sweeps, **18,702** piers, **61** open-air MRT stations, **230,576** props, embedded `RTG1` roads + 3-ring nested Ground-Detail clipmap; falls back to `taipei_city.rtb`) and exposes a **Ground 1K / 2K / 4K** selector to re-synthesize global road textures on the fly in Wasm; `blogspot-embed.html` (`data-rt-mode="embed"`) hides it and makes zero external requests.
