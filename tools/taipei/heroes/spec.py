"""Frozen schema and validation rules for streamable hero building specs.

Why: Enforces exact parity with C++ `HeroBuildingDesc` (src/io/proc_mesh.h) and
     `is_valid_hero_slug()` / `kMaxHeroId` (src/io/hero_loader.h) at authoring time.
Depends on: Python stdlib (`dataclasses`, `math`, `re`).
Used by: tools/taipei/heroes/registry.py, tools/taipei/heroes/validate.py.
"""

from __future__ import annotations

from dataclasses import dataclass
import math
import re

MAX_HERO_ID = 65535
SLUG_RE = re.compile(r"^[a-z0-9][a-z0-9_-]{0,47}$")

# Taipei Basin sanity bounds (WGS84)
_LAT_MIN, _LAT_MAX = 24.90, 25.25
_LON_MIN, _LON_MAX = 121.40, 121.75


def is_valid_hero_slug(slug: str) -> bool:
    """Matches C++ `rt::is_valid_hero_slug` (no path separators, max 48 chars)."""
    return bool(SLUG_RE.match(slug))


@dataclass(frozen=True, slots=True)
class HeroSpec:
    hero_id: int
    slug: str
    en_name: str
    zh_name: str
    lat: float
    lon: float
    excl_r_world: float
    zh_addr: str
    en_addr: str
    rot_y_deg: float = 0.0
    scale: float = 1.0
    lod0_dist: float = 8.0
    lod1_dist: float = 18.0
    tri_budget_lod0: int = 8000
    tri_budget_lod1: int = 1200
    tri_budget_lod2: int = 150
    category: str = "landmark"


def validate_hero_spec(spec: HeroSpec) -> list[str]:
    """Returns a list of rule violations for `spec` (empty == valid)."""
    errs: list[str] = []
    if not (1 <= spec.hero_id <= MAX_HERO_ID):
        errs.append(f"hero_id {spec.hero_id} out of range 1..{MAX_HERO_ID}")
    if not is_valid_hero_slug(spec.slug):
        errs.append(f"invalid slug {spec.slug!r} (must match {SLUG_RE.pattern})")
    if not (math.isfinite(spec.lat) and _LAT_MIN <= spec.lat <= _LAT_MAX):
        errs.append(f"lat {spec.lat} outside Taipei bounds [{_LAT_MIN}, {_LAT_MAX}]")
    if not (math.isfinite(spec.lon) and _LON_MIN <= spec.lon <= _LON_MAX):
        errs.append(f"lon {spec.lon} outside Taipei bounds [{_LON_MIN}, {_LON_MAX}]")
    if not (math.isfinite(spec.excl_r_world) and 0.05 <= spec.excl_r_world <= 5.0):
        errs.append(f"excl_r_world {spec.excl_r_world} out of [0.05, 5.0]")
    if not (math.isfinite(spec.scale) and spec.scale > 1e-6):
        errs.append(f"invalid scale {spec.scale}")
    if not (math.isfinite(spec.lod0_dist) and spec.lod0_dist > 0.0):
        errs.append(f"invalid lod0_dist {spec.lod0_dist}")
    if not (math.isfinite(spec.lod1_dist) and spec.lod1_dist >= spec.lod0_dist):
        errs.append(f"lod1_dist {spec.lod1_dist} < lod0_dist {spec.lod0_dist}")
    if not (1 <= spec.tri_budget_lod2 <= 200):
        errs.append(f"tri_budget_lod2 {spec.tri_budget_lod2} exceeds resident proxy cap (200)")
    if not (1 <= spec.tri_budget_lod1 <= 2000):
        errs.append(f"tri_budget_lod1 {spec.tri_budget_lod1} exceeds LOD1 cap (2000)")
    if not (1 <= spec.tri_budget_lod0 <= 12000):
        errs.append(f"tri_budget_lod0 {spec.tri_budget_lod0} exceeds LOD0 cap (12000)")
    if not spec.en_name.strip() or not spec.zh_name.strip():
        errs.append("en_name and zh_name must be non-empty")
    return errs
