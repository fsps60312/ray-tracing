"""SSOT registry and RTH1 binary packer for streamable Taipei hero buildings."""

from .pack_rth import LodMeshInput, pack_rth_bytes, pack_rth_from_obj, read_rth_header, write_rth_file
from .registry import (
    HERO_REGISTRY,
    get_hero_by_id,
    get_hero_by_slug,
    hero_landmarks_table,
    landmark_exclusions,
)
from .spec import MAX_HERO_ID, SLUG_RE, HeroSpec, is_valid_hero_slug, validate_hero_spec

__all__ = [
    "HERO_REGISTRY",
    "HeroSpec",
    "LodMeshInput",
    "MAX_HERO_ID",
    "SLUG_RE",
    "get_hero_by_id",
    "get_hero_by_slug",
    "hero_landmarks_table",
    "is_valid_hero_slug",
    "landmark_exclusions",
    "pack_rth_bytes",
    "pack_rth_from_obj",
    "read_rth_header",
    "validate_hero_spec",
    "write_rth_file",
]
