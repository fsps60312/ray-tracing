# `tools/taipei/heroes/` — SSOT Hero Building Registry & `RTH1` Packer

Single source of truth for streamable hero landmark metadata, exclusion footprints, doorplate labels, and compact `RTH1` binary packing (see [`docs/HERO_BUILDINGS.md`](../../../docs/HERO_BUILDINGS.md)).

## Files
- [`__init__.py`](__init__.py) — Public package exports (`HeroSpec`, `HERO_REGISTRY`, `pack_rth_bytes`, `write_rth_file`, `validate_registry`).
- [`spec.py`](spec.py) — Frozen `HeroSpec` schema and strict slug / ID / distance / budget validation rules matching `src/io/hero_loader.h`.
- [`registry.py`](registry.py) — Canonical `HERO_REGISTRY` table (IDs `1..21`) shared by `tools/taipei/landmarks.py` (`LANDMARK_EXCLUSIONS`) and `tools/taipei/addresses.py` (`HERO_LANDMARKS`) with zero coordinate duplication.
- [`provenance.py`](provenance.py) — Per-hero authoring provenance & upgrade tracking metadata (`implemented_date`, `last_updated_date`, git commits, source kind, method, ordered steps, quality tier, and `upgrade_notes`).
- [`pack_rth.py`](pack_rth.py) — Zero-dependency Python packer writing quantized zlib-compressed `RTH1` v1 binaries (`48 B` header, `16 B` vertices, `8 B`/`16 B` triangles) compatible with `rt::load_rth_bytes()` in C++ and Wasm.
- [`export_heroes.py`](export_heroes.py) — Exports standalone local-origin `.obj` models (`assets/taipei/heroes/models/*.obj`), packed `.rth` binaries (`assets/taipei/heroes/*.rth`), and `assets/taipei/heroes/catalog.json` for `web/heroes.html`.
- [`validate.py`](validate.py) — Standalone CI/pre-commit validator (`python3 tools/taipei/heroes/validate.py`, also invoked by `tools/check_docs.py`) checking ID/slug uniqueness, Taipei coordinate bounds, tri budgets, provenance URLs, `catalog.json`, and `RTH1` round-trip integrity.

## Adding a New Hero Building
1. Append a new `HeroSpec` with the next unique `hero_id` and lowercase slug to `HERO_REGISTRY` in `registry.py`.
2. Pack its LOD0/LOD1 mesh into `assets/taipei/heroes/<slug>.rth` via `python3 tools/taipei/heroes/pack_rth.py`.
3. Run `python3 tools/taipei/heroes/validate.py` to confirm all invariants pass.
