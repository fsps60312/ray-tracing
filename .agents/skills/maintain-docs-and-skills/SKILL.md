---
name: maintain-docs-and-skills
description: >-
  Use this skill when adding new folders, updating architecture/docs, recording
  newly discovered pitfalls or workflow notes for future AI sessions, or building
  zero-dependency automation scripts in tools/.
---

# Maintain Docs and Skills

## Standing Rules
1. **Every folder at every depth** must contain a concise `README.md` (`.github/` uses `ABOUT.md` so it never overrides root `README.md`; skill leaf folders under `.agents/skills/<name>/` use `SKILL.md`).
2. **Keep `AGENTS.md` lean (< 4 KB)** so always-on context stays cheap; put detailed procedures and learned edge cases in `.agents/skills/<name>/SKILL.md` (or `references/`).
3. **Zero-dependency tools:** Prefer small stdlib-only Python scripts in `tools/` or C++23 CLI utilities wired into `Makefile` so repetitive tasks become one command.
4. **Prefer Wasm SSOT over JS duplication:** When adding features shared by C++ desktop and Web, place core logic in C++23 (guarding file I/O with `#ifndef __wasm__` so WASI imports stay minimal) and expose a thin C ABI in `src/wasm/wasm_api.cpp` with a thin DOM/Canvas presenter in `web/src/`.
5. **Recursive modularization (modularization on every level) + Single Source of Truth (SSOT):** Modularize recursively at **every level** — from single-purpose helpers and typed structs, through cohesive files and subsystems, up to composable CLI tools and data pipelines — paired with a strict **Single Source of Truth** (C++23 + `rt_core.wasm` for desktop/Web logic, canonical manifests/JSON catalogs, and shared Python helpers). Together, recursive modularization + SSOT make arbitrary logic reorganization easy when unpredictable feature requests arrive, keeping the codebase forever **manageable, understandable, portable, scalable, flexible, and sustainable**. Avoid duplicated decision trees across C++/JS/shaders, extra fallback branches, or speculative heuristics unless clearly needed.
6. **Document why, link bidirectionally, and prune dead code:** Every non-trivial code chunk/module should state concisely:
   - `Why:` reason it exists
   - `Depends on:` referer → referee + why
   - `Used by:` referee ← referer + why
   Prune orphaned C++ code, Wasm exports, JS helpers, DOM nodes, CSS rules, and dead tests in the same change once their reason to exist no longer holds (archive deprecated visual assets under `render/deprecated-images/` or `render/deprecated-videos/`). `tools/check_docs.py` enforces zero unreferenced `RT_EXPORT(...)` entries in `src/wasm/wasm_api.cpp`.
7. **Guard invariants at compile/build time:** Prefer architectural compile-fail and build-fail enforcement over runtime comments or conventions:
   - Dedicated typed parameter structs (e.g., `HoverPickInput`, `GfxSceneBindings`, `ComputeDispatchDesc`, `SparseScatterDesc`, `SparseReprojectDesc`, `SparseBlitDesc`, `DenseRenderOptions`, `SparseRenderOptions`, `NavOverlayDesc`, `AdaptiveLodRequest`, `TtfBlitTarget`/`TtfBlitStyle`) and fixed-size types (`BuildingObb`) instead of adjacent ambiguous booleans, raw pointers, or huge positional parameter lists.
   - Platform boundary `#ifdef __wasm__` → `#error` guards on all 14 desktop-only headers (enforced by `tools/check_docs.py`) so heavy desktop assets never silently link into `rt_core.wasm`.
   - `static_assert` `sizeof`/`alignof`/`offsetof`/trivially-copyable/standard-layout parity checks across GPU/CPU shared structs, RTP1 wire-format enums, `VehicleSpec`, `InputState`, and Wasm flat ABI counts.
   - Non-copyable move-only (`= delete` copy) heavy/stateful/raw-pointer types (`Scene`, `SceneBlueprint`, `ObjAssetCache`, `CpuTracer`, `RoadLabelIndex`, `PlaceIndex`, `Vehicle3D`, `SceneCollider3D`, `TtfFont`, `UiContext`, `UiGlyphAtlas`) and encapsulated private internal state.
   - Immediately-invoked lambdas (`const auto x = [&] { ... }();`) to restrict temporary identifier scope.
   - Strict compiler enforcement (`-Werror=return-type`, `-Werror=switch`, `-Werror=unused-result`, `-Werror=format`, `-Werror=non-virtual-dtor`, `-Wshadow`, `-Wconversion`, `-Wsign-conversion`).
   - Automated build-time gates in `tools/check_docs.py` (C++↔GLSL↔WGSL GPU struct parity, Python stdlib-only AST check, GCC 11 missing header & local non-`static` `constexpr std::array` ASan hang check, desktop-only Wasm `#error` header check) and `tools/build_web.py` (strict brace-depth `.rt-app` CSS scoping parser, WGSL `<= 8` storage buffers per shader stage, zero-CDN check).
8. **Refactor architecture first:** While proactive refactoring may be discouraged in conservative repositories, reducing maintenance complexity and regression risk is one of this project's biggest priorities. Whenever a possible architectural improvement of any scale (from a small helper/type up to a module or subsystem) is realized during implementation, **do the architectural refactor first** so new features can be added more easily afterward with less risk of regressions — keeping changes verified by `make check`.
9. **Watch time & memory complexity per algorithm/data structure/module:** During implementation, actively evaluate asymptotic time and peak-memory complexity (e.g., avoid `O(N^2)` spatial scans over city-scale buildings/props/zones, duplicate `~100 MB` Wasm buffers, unbounded triangle growth, GPU warp divergence, or WSL2 9p `stat()` storms). Apply targeted individual optimizations (spatial hash grids, pre-reserved direct writes, caching, bounding-volume early-outs) whenever timeout or resource-constraint risks appear.
10. **KISS (Keep It Simple, Stupid):** Prefer the simplest, flattest, most direct data structures, control flow, and file formats that satisfy all correctness, performance, and architectural-guard invariants. Do not introduce speculative indirection, premature abstraction layers, extra fallback branches, or clever meta-programming when a clear, boring, readable implementation works just as well — simple code is faster to audit, safer to refactor, and far less likely to hide edge-case bugs.

## Checklist When Adding a Folder or Discovering a Pitfall
1. Add a concise `README.md` (10–25 lines) with:
   - **Purpose** (1 sentence)
   - **Files** (table or bullet list, no brittle line numbers)
   - **Invariants / Notes** (anything that breaks if ignored)
2. If you solved a non-obvious compiler, driver, OS, or tooling quirk, append a 1–2 line bullet under `## Learned Notes` in the matching skill (`build-and-verify`, `add-render-scene`, `release-version`, or a new skill).
3. Run the automated audit:
   ```bash
   python3 tools/check_docs.py
   ```
   *(Also runs automatically as part of `make check`.)*

## Learned Notes
- Exclude exact directory name `.git` (not glob `*.git*`) when walking the repo so `.github/` and `.github/workflows/` are audited too.
- Check `AGENTS.md` byte size automatically in `tools/check_docs.py` (4096 B cap) to prevent silent prompt bloat.
- **GitHub README precedence:** GitHub renders `.github/README.md` > root `README.md` > `docs/README.md` on the repo landing page. Always use `.github/ABOUT.md` for `.github/`; `tools/check_docs.py` forbids `.github/README.md`.
