# `web/src/`

Modular source files bundled by `tools/build_web.py` (`make web`) into the self-contained single-file outputs `web/index.html` and `web/blogspot-embed.html`.

| File | Responsibility |
| --- | --- |
| `styles.css` | Blogspot-safe `.rt-app`-scoped stylesheet |
| `markup.html` | Embed HTML template with `{{VERSION}}` placeholders |
| `math_bvh.js` | Vector/rotation helpers, BVH builder, RGBA8 shelf atlas packer |
| `scenes.js` | Built-in presets (reading injected `PRESET_DATA`) + procedural `crystal_shrine` meshes/textures |
| `obj_loader.js` | Client-side `.obj` (via C++23 Wasm SSOT `rt_obj_parse`) / `.mtl` / `.png` / `.rtb` / `.rtp` / `.json` camera script loader |
| `heroes.html` | Standalone zero-CDN Taipei Hero Buildings provenance catalog & live WebGL2 3D `.obj` viewer template bundled by `make web` into `web/heroes.html` (powered by the C++23 Wasm SSOT `rt_obj_parse` loader) |
| `wasm_bridge.js` | C++23 Wasm SSOT bridge (inline Blob Web Worker for `RTB1`/`RTP1`/`RTG1`, LOD, BVH, SIMD `TriGeom`/`TriShade` split, 3-ring ground detail + main-thread instance for `CameraScript`) |
| `camera_script.js` | Thin synchronous Wasm wrapper over `src/scene/camera_script.cpp` (`parse`/`eval`/`export`), built-in preset tours, gallery view & official motion catalog loaders (`rtPopulateOfficialSelectors`, `rtPlayOfficialMotion`), `rtGotoCamera`, and live `rtRunCommand` hack-command console (`window.rtGoto`, `window.rtPlayMotion`, `window.rtCmd`) |
| `app.js` | DOM refs, scene state, `loadScene`, `computeCamera`, slider sync |
| `overlay.js` | Navigation HUD overlay (TWD97→WGS84 GPS, compass/heading/pitch, spatial-hashed nearest road + cross-street, pooled 3D-projected road labels) |
| `controls.js` | Mouse, keyboard (`G`/`/`/`` ` `` command console, `[`/`]` move & motion speed, `O` overlay, `F` fullscreen), Official Angle/Motion pickers & steppers, viewport `-`/`×`/`+` speed pill, touchscreen `CMD` bar w/ quick chips & native long-press paste, inverted 1F touch rotation, 2F pan + uniform pinch + twist speed dial, and touchpad handlers |
| `backend_webgpu.js` | WebGPU WGSL compute path-tracing backend (hot/cold triangle split, adaptive 60 FPS sparse Pull-Push + temporal reprojection, `inFlight < 2` backpressure) |
| `boot.js` | WebGPU initialization (parallel Wasm compile/worker boot), official selector population, URL `?view=`/`?motion=`/`#cam=` auto-jump & `hashchange` listener, and `requestAnimationFrame` loop |
