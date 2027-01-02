# Workspace Guide (`ray-tracing`)

Zero-dependency **C++23** GPU/CPU path tracer (GL 4.3 compute + CPU debug + DIY UI + WebGPU/Wasm).

## Standing Principles
1. **Capture skill notes:** Record non-obvious bugs/quirks in `.agents/skills/<name>/SKILL.md`.
2. **Document every folder:** Concise `README.md` per dir (`.github/ABOUT.md`, `SKILL.md` for skills) — `tools/check_docs.py`.
3. **Automate:** Zero-dep `tools/`, `Makefile` gates, lean `AGENTS.md`, on-demand skills.
4. **Showcase features:** Update `ScenePreset` (C++ & Web), `make render-examples` (512 SPP), inspect PNGs, update `docs/GALLERY.md` + `README.md`.
5. **Safe commits:** Run `make check` + `practice-guardian` sign-off before committing/pushing to `origin/main`.
6. **SemVer bumps:** `tools/bump_version.py <patch|minor|major>`, `CHANGELOG.md`, tag `vX.Y.Z`, push.
7. **Complexity & budgets:** Watch time/memory complexity; optimize hotspots risking timeouts/RAM caps; log stage timing.
8. **Recursive modularization + SSOT:** Modularize at every level + single source of truth (C++/Wasm/tools) for effortless reorganization.
9. **Why + links + prune:** Comment *why*, `Depends on`/`Used by` links; prune dead code.
10. **Guard by architecture:** Fail compile/build — typed structs, `#error`/`static_assert`, `= delete`, IIFE scope, `-Werror=*`, `check_docs`/`build_web`.
11. **Refactor first:** When a structural improvement is spotted mid-task, refactor first before adding features to reduce regression risk.
12. **KISS (Keep It Simple, Stupid):** Prefer the simplest, most direct design that satisfies invariants; avoid speculative abstraction or complexity until proven necessary.

## Key Paths
- `VERSION` / `src/version.h` / `CHANGELOG.md` — SemVer 2.0.0 (`tools/bump_version.py`).
- `src/` — `math/`, `io/`, `scene/`, `platform/`, `gfx/`, `ui/`, `tracer/`, `wasm/` (each has a `README.md`).
- `tools/` — `render_cli.cpp` + `render_egl.cpp`, `test_wasm.mjs`, `bench_web.mjs`, `build_web.py`, `bump_version.py`, `check_docs.py`, `taipei/`.
- `web/` — `src/` sources bundled by `make web` into `index.html` (GitHub Pages) + `blogspot-embed.html` (scoped `.rt-app` CSS).
- `docs/` — `ARCHITECTURE.md`, `GALLERY.md`, `DATA_LICENSES.md`, `TAIPEI_*.md`.
- `render/` — `current-images/`, `current-videos/`, `deprecated-images/`.

## One-Line Verification
```bash
make check   # version + docs + test + test-san + test-wasm + linux + win + render-cli + wasm + web
```

## Environment Constraints (WSL2)
- **GCC 11.4.0:** `-std=c++23` without `<expected>`, `<format>`, `<print>`; mark large `constexpr` arrays `static constexpr` (stack 16 KB arrays hang DWARF+ASan).
- **Zig Clang 22 (`make win`):** `/tmp/zig/zig` with `ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache` (never on `/mnt/c` 9p).
- **Sandbox:** `.git/` writes and SSH/network commands run outside the sandbox.

## Invariants
- **Zero external dependencies** in C++, Python tools (stdlib only), and `web/` (no CDN).
- **1:1 struct layout:** `GpuSphere` (48 B), `GpuMaterial` (64 B), `GpuTriangle` (112 B), `GpuBvhNode` (32 B), `GpuInstance` (32 B), `GpuCamera` (64 B) (`alignas(16)`) match across `scene.h`, `shader_sources.h`, `cpu_tracer.cpp`, `backend_webgpu.js`.
- **SSOT generators:** Edit GLSL in `src/tracer/shader_sources.h`, sphere presets in `src/scene/preset_scenes.h`, and web sources in `web/src/`, then run `make web` (never hand-edit generated `web/index.html`/`blogspot-embed.html`).
- **Y-axis parity:** GL/CPU origin is bottom-left (`py=0` bottom). `tools/render_cli.cpp` flips rows for PPM; WebGPU flips `uv.y = 1.0 - ...`.
- **Blogspot safety:** Keep CSS inside `<!-- RT_EMBED_START -->`..`<!-- RT_EMBED_END -->` scoped under `.rt-app`.

## Project Skills (load on demand)
- `build-and-verify` — checks, PE/ELF, `/tmp/zig`, quirks.
- `add-render-scene` — presets, GPU renders, gallery.
- `release-version` — SemVer, changelog, tag, push.
- `maintain-docs-and-skills` — READMEs, notes, audits.
- `codebase-steward` — 5 live subagents (librarian, auditor, budget, optimizer, practice).
