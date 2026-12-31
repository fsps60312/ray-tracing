# Workspace Guide (`ray-tracing`)

Zero-dependency **C++23** GPU/CPU path tracer (OpenGL 4.3 compute + pure-C++ debug tracer + DIY immediate-mode UI + WebGPU/WebGL 2 preview).

## Standing Principles
1. **Capture skill notes:** Record non-obvious bugs, compiler/OS quirks, and workflow tips in `.agents/skills/<name>/SKILL.md` (or `references/`) so future AI sessions never rediscover them.
2. **Document every folder:** Every directory at every level must have a concise `README.md` (`.github/ABOUT.md` for `.github/`, `SKILL.md` for skill leaf folders) — enforced by `tools/check_docs.py`.
3. **Automate to save tokens:** Favor zero-dep `tools/` scripts, `Makefile` gates, lean `AGENTS.md` pointers, and on-demand skills over prose repeated in prompts.
4. **Showcase every new feature:** When adding rendering features, materials, lights, or geometry, add/update a `ScenePreset` (C++ & Web), run `make render-examples` (GPU 512 SPP), visually inspect PNGs, and append to `docs/GALLERY.md` + `README.md`.
5. **Proactive safe commits:** When a change is safe and passes `make check`, commit and push to `origin/main` proactively.

## Key Paths
- `VERSION` / `src/version.h` / `CHANGELOG.md` — SemVer 2.0.0 (`tools/bump_version.py`).
- `src/` — `math/`, `scene/`, `platform/`, `gfx/`, `ui/`, `tracer/` (each has a `README.md`).
- `tools/` — `render_cli.cpp` (auto EGL GPU→CPU), `ppm_to_png.py`, `build_web.py`, `bump_version.py`, `check_docs.py`.
- `web/` — `index.html` (GitHub Pages) + generated `blogspot-embed.html` (scoped `.rt-app` CSS).
- `docs/` — `ARCHITECTURE.md`, `GALLERY.md`, `renders/*.png`.

## One-Line Verification
```bash
make check   # version sync + docs audit + test + test-san + linux + win + render-cli + web
```

## Environment Constraints (WSL2)
- **GCC 11.4.0:** use `-std=c++23` without `<expected>`, `<format>`, or `<print>`; mark large `constexpr` arrays `static constexpr` (stack 16 KB arrays hang DWARF+ASan).
- **Zig Clang 22 (`make win`):** keep at `/tmp/zig/zig` with `ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache` (never extract onto `/mnt/c` 9p).
- **Sandbox:** `.git/` writes and SSH/network commands require execution outside the sandbox.

## Invariants
- **Zero external dependencies** in C++, Python tools (stdlib only), and `web/` (no CDN).
- **1:1 struct layout:** `GpuSphere` (48 B, `alignas(16)`) and `GpuCamera` (64 B, `alignas(16)`) must match across `src/scene/scene.h`, `src/tracer/gpu_tracer.cpp`, `src/tracer/cpu_tracer.cpp`, `tools/render_cli.cpp`, and `web/index.html`.
- **Y-axis parity:** GL/CPU origin is bottom-left (`py=0` bottom). `tools/render_cli.cpp` flips rows for PPM; WebGPU flips `uv.y = 1.0 - ...`.
- **Blogspot safety:** Keep CSS inside `<!-- RT_EMBED_START -->`..`<!-- RT_EMBED_END -->` scoped under `.rt-app`.

## Project Skills (load on demand)
- `build-and-verify` — full check, PE/ELF verification, `/tmp/zig` recovery, compiler quirks.
- `add-render-scene` — adding a C++ & Web preset, GPU-accelerated rendering, gallery update.
- `release-version` — SemVer 2.0.0 bump, changelog, renders, verification, git tag.
- `maintain-docs-and-skills` — folder READMEs, skill note capture, `check_docs.py`, token budgets.
