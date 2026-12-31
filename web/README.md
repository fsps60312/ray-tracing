# `web/`

Zero-CDN, self-contained interactive browser path tracer for GitHub Pages (`https://fsps60312.github.io/ray-tracing/web/`) and Blogspot raw HTML embedding.

## Files
- `src/` — modular CSS, HTML, JS, and WebGPU/WebGL 2 sources (`src/README.md`).
- `index.html` — generated single-file GitHub Pages preview with **WebGPU Compute** primary backend and automatic **WebGL 2** fallback (reuses GLSL from `src/tracer/shader_sources.h`).
- `blogspot-embed.html` — generated snippet extracted by `make web` (`tools/build_web.py`); paste directly into a Blogspot post in *HTML view*.

## Invariants
- Keep all CSS inside `src/styles.css` strictly scoped under `.rt-app` (no global `html`/`body` rules).
- `VERSION` is injected automatically into `data-rt-version` and visible badge (`>vX.Y.Z<`) by `make web`.
- Flip Y in WebGPU compute (`uv.y = 1.0 - ...`) to match +Y-up OpenGL/WebGL2 orientation.
- Do not edit generated `index.html` or `blogspot-embed.html` by hand — edit `src/*` and run `make web`.
- Supports standalone mouse-only (`Drag Tool` + right/middle pan + wheel + dblclick), keyboard-only (focus canvas: Arrows, `WASD`/`QE`, `+`/`-`, `R`, `N`, `1`/`2`/`3`/`4`, `0`), multi-touch touchscreen (1F tool, 2F pinch+pan, dbltap), and touchpad (2F scroll/pinch + `2F / Wheel` mode).
- Supports client-side `.obj` / `.mtl` / `.png` / `.rtb` file picker (**Load .OBJ/.RTB**) and canvas drag-and-drop (in-browser 8-bin SAH BVH for `.obj`, or instant prebuilt-BVH loading via `DecompressionStream("deflate")` for `.rtb`).
- Standalone `index.html` (`data-rt-mode="standalone"`) exposes a **Load Real OSM** button on the `Taipei City` preset to fetch `../assets/taipei/taipei_city.rtb` (**6.50 MB** single request, 16,580 buildings, embedded `558 KB` `RTG1` roads + prebuilt SAH BVH) and a **Ground 1K / 2K / 4K** selector to re-synthesize road textures on the fly via HTML5 `<canvas>`; `blogspot-embed.html` (`data-rt-mode="embed"`) hides it and makes zero external requests.
