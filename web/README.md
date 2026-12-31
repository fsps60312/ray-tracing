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
