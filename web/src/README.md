# `web/src/`

Modular source files bundled by `tools/build_web.py` (`make web`) into the self-contained single-file outputs `web/index.html` and `web/blogspot-embed.html`.

| File | Responsibility |
| --- | --- |
| `styles.css` | Blogspot-safe `.rt-app`-scoped stylesheet |
| `markup.html` | Embed HTML template with `{{VERSION}}` placeholders |
| `math_bvh.js` | Vector/rotation helpers, BVH builder, RGBA8 shelf atlas packer |
| `scenes.js` | Built-in presets (reading injected `PRESET_DATA`) + procedural `crystal_shrine` meshes/textures |
| `obj_loader.js` | Client-side `.obj` / `.mtl` / `.png` / `.rtb` / `.json` camera script loader |
| `camera_script.js` | Generic `version: 1` JSON camera script engine (Catmull-Rom/linear, yaw unwrap, holds/cuts, animated lighting) + built-in preset tours |
| `app.js` | DOM refs, scene state, `loadScene`, `computeCamera`, slider sync |
| `controls.js` | Mouse, keyboard, touch, and touchpad navigation handlers |
| `backend_webgpu.js` | WebGPU WGSL compute path-tracing backend |
| `backend_webgl2.js` | WebGL 2 fallback backend using GLSL extracted from `src/tracer/shader_sources.h` |
| `boot.js` | Backend selection and `requestAnimationFrame` loop |
