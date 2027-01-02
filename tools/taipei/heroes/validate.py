#!/usr/bin/env python3
"""Deterministic architectural validator for `tools/taipei/heroes/` and `assets/taipei/heroes/`.

Checks:
  1. Unique hero_id (1..65535) and unique safe slug matching C++ `is_valid_hero_slug`.
  2. Finite WGS84 coordinates inside Taipei Basin and valid LOD distances / tri budgets.
  3. Zero drift between `HERO_REGISTRY`, `HERO_PROVENANCE`, `landmarks.LANDMARK_EXCLUSIONS`,
     `landmarks.HERO_BUILDERS`, and `addresses.HERO_LANDMARKS`.
  4. `pack_rth.py` RTH1 v1 round-trip header/zlib/quantization integrity.
  5. `assets/taipei/heroes/catalog.json` schema, provenance dates/steps, and `.obj` / `.rth` files.
"""

from __future__ import annotations

import json
import pathlib
import re
import sys
import zlib

_ROOT = pathlib.Path(__file__).resolve().parent.parent.parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.taipei.heroes.pack_rth import LodMeshInput, pack_rth_bytes, read_rth_header
from tools.taipei.heroes.provenance import HERO_PROVENANCE
from tools.taipei.heroes.registry import HERO_REGISTRY, hero_landmarks_table, landmark_exclusions
from tools.taipei.heroes.spec import validate_hero_spec

_ISO_DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
_VALID_TIERS = {"procedural_v1", "procedural_v2", "external_cc", "ai_sculpted"}
_VALID_SOURCES = {"ai_procedural", "internet_download", "hybrid"}


def validate_registry() -> list[str]:
    errs: list[str] = []
    seen_ids: set[int] = set()
    seen_slugs: set[str] = set()
    if not HERO_REGISTRY:
        errs.append("HERO_REGISTRY must not be empty")
        return errs

    for spec in HERO_REGISTRY:
        for e in validate_hero_spec(spec):
            errs.append(f"[{spec.slug}#{spec.hero_id}] {e}")
        if spec.hero_id in seen_ids:
            errs.append(f"Duplicate hero_id: {spec.hero_id}")
        seen_ids.add(spec.hero_id)
        if spec.slug in seen_slugs:
            errs.append(f"Duplicate slug: {spec.slug!r}")
        seen_slugs.add(spec.slug)

        prov = HERO_PROVENANCE.get(spec.slug)
        if prov is None:
            errs.append(f"Missing HERO_PROVENANCE entry for '{spec.slug}'")
        else:
            if not _ISO_DATE_RE.match(prov.implemented_date):
                errs.append(f"[{spec.slug}] invalid implemented_date: {prov.implemented_date!r}")
            if not _ISO_DATE_RE.match(prov.last_updated_date):
                errs.append(f"[{spec.slug}] invalid last_updated_date: {prov.last_updated_date!r}")
            if prov.quality_tier not in _VALID_TIERS:
                errs.append(f"[{spec.slug}] invalid quality_tier: {prov.quality_tier!r}")
            if prov.source_kind not in _VALID_SOURCES:
                errs.append(f"[{spec.slug}] invalid source_kind: {prov.source_kind!r}")
            if not prov.method.strip() or not prov.steps:
                errs.append(f"[{spec.slug}] method and steps must be non-empty")
            if prov.source_url and not re.match(r"^https?://", prov.source_url, re.I):
                errs.append(f"[{spec.slug}] unsafe source_url (must start with http:// or https://): {prov.source_url!r}")

    extra_prov = set(HERO_PROVENANCE.keys()) - seen_slugs
    if extra_prov:
        errs.append(f"Orphaned HERO_PROVENANCE entries: {sorted(extra_prov)}")

    # Verify SSOT projections match landmarks.py and addresses.py
    from tools.taipei.landmarks import HERO_BUILDERS, LANDMARK_EXCLUSIONS
    from tools.taipei.addresses import HERO_LANDMARKS

    if LANDMARK_EXCLUSIONS != landmark_exclusions():
        errs.append("tools/taipei/landmarks.py LANDMARK_EXCLUSIONS drifted from HERO_REGISTRY")
    if HERO_LANDMARKS != hero_landmarks_table():
        errs.append("tools/taipei/addresses.py HERO_LANDMARKS drifted from HERO_REGISTRY")
    missing_builders = seen_slugs - set(HERO_BUILDERS.keys())
    if missing_builders:
        errs.append(f"Missing HERO_BUILDERS for slugs: {sorted(missing_builders)}")

    # Verify RTH1 packer round-trip integrity
    mesh = LodMeshInput(
        positions=[(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (0.0, 2.0, 0.0)],
        normals=[(0.0, 0.0, 1.0), (0.0, 0.0, 1.0), (0.0, 0.0, 1.0)],
        uvs=[(0.0, 0.0), (1.0, 0.0), (0.0, 1.0)],
        triangles=[(0, 1, 2, 0)],
    )
    blob = pack_rth_bytes(42, [mesh], compress=True)
    hdr = read_rth_header(blob)
    raw = zlib.decompress(blob[48:])
    if hdr["hero_id"] != 42 or hdr["lod_count"] != 1 or len(raw) != hdr["payload_raw_size"]:
        errs.append("RTH1 packer round-trip header/payload mismatch")

    # Verify exported assets/taipei/heroes/catalog.json and referenced .obj/.rth files
    heroes_dir = _ROOT / "assets" / "taipei" / "heroes"
    catalog_path = heroes_dir / "catalog.json"
    if not catalog_path.is_file():
        errs.append("Missing assets/taipei/heroes/catalog.json (run python3 tools/taipei/heroes/export_heroes.py)")
    else:
        cat = json.loads(catalog_path.read_text(encoding="utf-8"))
        heroes = cat.get("heroes", [])
        cat_slugs = {h.get("slug") for h in heroes}
        if cat_slugs != seen_slugs:
            errs.append(f"catalog.json slugs drifted from HERO_REGISTRY (diff={cat_slugs ^ seen_slugs})")
        for h in heroes:
            slug = h.get("slug", "")
            assets = h.get("assets", {})
            obj_p = heroes_dir / str(assets.get("lod0_obj", ""))
            rth_p = heroes_dir / str(assets.get("rth", ""))
            if not obj_p.is_file() or obj_p.stat().st_size == 0:
                errs.append(f"[{slug}] missing or empty OBJ: {obj_p}")
            if not rth_p.is_file() or rth_p.stat().st_size < 48:
                errs.append(f"[{slug}] missing or invalid RTH: {rth_p}")
            else:
                rh = read_rth_header(rth_p.read_bytes())
                if rh["hero_id"] != h.get("hero_id"):
                    errs.append(f"[{slug}] RTH hero_id {rh['hero_id']} != catalog {h.get('hero_id')}")

    return errs


def main() -> int:
    errs = validate_registry()
    if errs:
        for e in errs:
            print(f"[heroes-validate] FAIL: {e}", file=sys.stderr)
        return 1
    print(f"[heroes-validate] OK: {len(HERO_REGISTRY)} hero specs + catalog.json + OBJ/RTH1 assets verified")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
