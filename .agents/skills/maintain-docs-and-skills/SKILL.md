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
5. **Keep logic simple, modular, and consistent (KISS):** Avoid duplicated decision trees across C++/JS/shaders, extra fallback branches, or speculative heuristics unless clearly needed.
6. **Document why, link bidirectionally, and prune dead code:** Every non-trivial code chunk/module should state concisely:
   - `Why:` reason it exists
   - `Depends on:` referer → referee + why
   - `Used by:` referee ← referer + why
   Prune orphaned C++ code, Wasm exports, JS helpers, DOM nodes, CSS rules, and dead tests in the same change once their reason to exist no longer holds (archive deprecated visual assets under `render/deprecated-images/` or `render/deprecated-videos/`). `tools/check_docs.py` enforces zero unreferenced `RT_EXPORT(...)` entries in `src/wasm/wasm_api.cpp`.
7. **Guard invariants at compile time:** Prefer architectural compile-fail enforcement over runtime comments or conventions:
   - Dedicated typed parameter structs (e.g., `HoverPickInput`) and fixed-size types (`BuildingObb`) instead of adjacent ambiguous booleans or raw pointers.
   - Platform boundary `#ifdef __wasm__` → `#error` guards so desktop-only heavy assets never silently link into `rt_core.wasm`.
   - `static_assert` `sizeof`/`alignof`/`offsetof` parity checks across GPU/CPU shared structs.
   - Non-copyable (`= delete`) heavy/stateful types and encapsulated private internal state (e.g., `UiGlyphAtlas`, `TtfFont`).
   - Immediately-invoked lambdas (`const auto x = [&] { ... }();`) to restrict temporary identifier scope.
   - Strict compiler enforcement (`-Werror=return-type`, `-Werror=switch`, `-Wshadow`, `-Wconversion`, `-Wsign-conversion`).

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
