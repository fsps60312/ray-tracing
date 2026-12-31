# `web/`

Zero-CDN, self-contained interactive browser path tracer for GitHub Pages (`https://fsps60312.github.io/ray-tracing/web/`) and Blogspot raw HTML embedding.

## Files
- `index.html` — source page with **WebGPU Compute** (WGSL storage buffers) primary backend and automatic **WebGL 2** ping-pong fragment-shader fallback.
- `blogspot-embed.html` — generated snippet extracted by `make web` (`tools/build_web.py`); paste directly into a Blogspot post in *HTML view*.

## Invariants
- Keep all CSS inside `<!-- RT_EMBED_START -->`..`<!-- RT_EMBED_END -->` strictly scoped under `.rt-app` (no global `html`/`body` rules).
- Keep `data-rt-version` and visible badge (`>vX.Y.Z<`) synced with `VERSION` (`tools/bump_version.py`).
- Flip Y in WebGPU compute (`uv.y = 1.0 - ...`) to match +Y-up OpenGL/WebGL2 orientation.
- Do not edit `blogspot-embed.html` by hand — edit `index.html` and run `make web`.
- Supports standalone mouse-only (`Drag Tool` + right/middle pan + wheel + dblclick), keyboard-only (focus canvas: Arrows, `WASD`/`QE`, `+`/`-`, `R`, `N`, `1`/`2`/`3`, `0`), multi-touch touchscreen (1F tool, 2F pinch+pan, dbltap), and touchpad (2F scroll/pinch + `2F / Wheel` mode).
- Supports client-side `.obj` / `.mtl` / `.png` file picker (**Load .OBJ**) and canvas drag-and-drop with in-browser BVH construction and `RGBA8` atlas packing.
