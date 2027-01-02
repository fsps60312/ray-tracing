#!/usr/bin/env python3
"""Export standalone per-hero OBJ models, RTH1 streaming binaries, and catalog.json.

Why:
  Gives each hero building an individual local-origin `.obj` for live 3D inspection
  in `web/heroes.html`, a quantized zlib-compressed `.rth` binary for on-demand
  Desktop/Wasm streaming, and a single-source-of-truth `catalog.json` documenting
  implementation dates, authoring method/steps, quality tier, and geometry metrics.
Depends on:
  - tools/taipei/heroes/{registry,provenance,pack_rth}.py
  - tools/taipei/landmarks.py (HERO_BUILDERS)
  - tools/taipei/coords.py, tools/taipei/geometry.py
  - assets/taipei/taipei_city.mtl
Used by:
  - `python3 tools/taipei/heroes/export_heroes.py`
  - `web/heroes.html` (consumes `assets/taipei/heroes/catalog.json` + `models/*.obj`)
"""

from __future__ import annotations

import datetime as dt
import json
import pathlib
import sys

_ROOT = pathlib.Path(__file__).resolve().parent.parent.parent.parent
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools.taipei.coords import wgs84_to_world_xz
from tools.taipei.geometry import ObjBuilder
from tools.taipei.heroes.pack_rth import pack_rth_from_obj, write_rth_file
from tools.taipei.heroes.provenance import HERO_PROVENANCE
from tools.taipei.heroes.registry import HERO_REGISTRY
from tools.taipei.landmarks import HERO_BUILDERS

HEROES_DIR = _ROOT / "assets" / "taipei" / "heroes"
MODELS_DIR = HEROES_DIR / "models"
CATALOG_JSON = HEROES_DIR / "catalog.json"
MTL_PATH = _ROOT / "assets" / "taipei" / "taipei_city.mtl"


def parse_mtl_palette(mtl_path: pathlib.Path) -> tuple[dict[str, dict[str, object]], dict[str, int]]:
    """Parses `taipei_city.mtl` into a viewer-friendly palette dict + deterministic material index map."""
    palette: dict[str, dict[str, object]] = {}
    mat_index: dict[str, int] = {}
    if not mtl_path.is_file():
        return palette, mat_index

    cur: str | None = None
    for raw in mtl_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        cmd = parts[0]
        if cmd == "newmtl" and len(parts) >= 2:
            cur = parts[1]
            if cur not in mat_index:
                mat_index[cur] = len(mat_index)
            palette[cur] = {
                "kd": [0.75, 0.75, 0.75],
                "ke": [0.0, 0.0, 0.0],
                "pm": 0.0,
                "pr": 0.55,
                "map_kd": "",
            }
        elif cur is not None:
            entry = palette[cur]
            if cmd == "Kd" and len(parts) >= 4:
                entry["kd"] = [round(float(parts[1]), 3), round(float(parts[2]), 3), round(float(parts[3]), 3)]
            elif cmd == "Ke" and len(parts) >= 4:
                entry["ke"] = [round(float(parts[1]), 3), round(float(parts[2]), 3), round(float(parts[3]), 3)]
            elif cmd == "Pm" and len(parts) >= 2:
                entry["pm"] = round(float(parts[1]), 3)
            elif cmd == "Pr" and len(parts) >= 2:
                entry["pr"] = round(float(parts[1]), 3)
            elif cmd == "map_Kd" and len(parts) >= 2 and parts[1].endswith(".png"):
                entry["map_kd"] = parts[1]
    return palette, mat_index


def inspect_obj_metrics(obj_path: pathlib.Path) -> dict[str, object]:
    """Computes vertex/triangle counts, local AABB, height in meters, and referenced materials."""
    verts: list[tuple[float, float, float]] = []
    tris = 0
    mats: list[str] = []
    seen_mats: set[str] = set()
    for line in obj_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        s = line.strip()
        if s.startswith("v "):
            p = s.split()
            if len(p) >= 4:
                verts.append((float(p[1]), float(p[2]), float(p[3])))
        elif s.startswith("f "):
            n = len(s.split()) - 1
            if n >= 3:
                tris += n - 2
        elif s.startswith("usemtl "):
            m = s.split(None, 1)[1].strip()
            if m and m not in seen_mats:
                seen_mats.add(m)
                mats.append(m)

    if verts:
        bmin = [round(min(v[i] for v in verts), 4) for i in range(3)]
        bmax = [round(max(v[i] for v in verts), 4) for i in range(3)]
    else:
        bmin = [0.0, 0.0, 0.0]
        bmax = [0.0, 0.0, 0.0]

    height_m = round(max(0.0, bmax[1]) * 100.0, 1)
    return {
        "vert_count": len(verts),
        "tri_count": tris,
        "bbox_min": bmin,
        "bbox_max": bmax,
        "height_m": height_m,
        "materials": mats,
    }


def export_all_heroes() -> dict[str, object]:
    HEROES_DIR.mkdir(parents=True, exist_ok=True)
    MODELS_DIR.mkdir(parents=True, exist_ok=True)

    palette, mat_index = parse_mtl_palette(MTL_PATH)
    used_materials: set[str] = set()
    records: list[dict[str, object]] = []
    total_obj_bytes = 0
    total_rth_bytes = 0
    total_tris = 0

    for spec in HERO_REGISTRY:
        builder = HERO_BUILDERS.get(spec.slug)
        if builder is None:
            raise KeyError(f"Missing HERO_BUILDERS entry for slug '{spec.slug}'")
        prov = HERO_PROVENANCE.get(spec.slug)
        if prov is None:
            raise KeyError(f"Missing HERO_PROVENANCE entry for slug '{spec.slug}'")

        ob = ObjBuilder("../../taipei_city.mtl", xz_decimals=4, y_decimals=4)
        builder(ob, 0.0, 0.0, 0.0)
        obj_path = MODELS_DIR / f"{spec.slug}.obj"
        ob.write(obj_path, f"Hero #{spec.hero_id}: {spec.en_name} ({spec.zh_name}) local-origin model")

        rth_bytes = pack_rth_from_obj(spec.hero_id, obj_path, None, mat_index, compress=True)
        rth_path = HEROES_DIR / f"{spec.slug}.rth"
        write_rth_file(rth_path, rth_bytes)

        metrics = inspect_obj_metrics(obj_path)
        for m in metrics["materials"]:  # type: ignore[union-attr]
            used_materials.add(str(m))

        wx, wz = wgs84_to_world_xz(spec.lat, spec.lon)
        h_w = max(0.20, float(metrics["bbox_max"][1]))  # type: ignore[index]
        cam_dist = round(max(1.2, spec.excl_r_world * 2.2, h_w * 1.45), 2)
        cam_ty = round(0.15 + h_w * 0.42, 3)
        preview_hash = f"#cam={wx:.3f},{cam_ty:.3f},{wz:.3f},0.65,0.28,{cam_dist:.2f},45"

        obj_sz = obj_path.stat().st_size
        rth_sz = rth_path.stat().st_size
        total_obj_bytes += obj_sz
        total_rth_bytes += rth_sz
        total_tris += int(metrics["tri_count"])  # type: ignore[arg-type]

        records.append({
            "hero_id": spec.hero_id,
            "slug": spec.slug,
            "en_name": spec.en_name,
            "zh_name": spec.zh_name,
            "category": spec.category,
            "lat": spec.lat,
            "lon": spec.lon,
            "world_xz": [round(wx, 4), round(wz, 4)],
            "excl_r_world": spec.excl_r_world,
            "zh_addr": spec.zh_addr,
            "en_addr": spec.en_addr,
            "lod0_dist": spec.lod0_dist,
            "lod1_dist": spec.lod1_dist,
            "tri_budget": {
                "lod0": spec.tri_budget_lod0,
                "lod1": spec.tri_budget_lod1,
                "lod2": spec.tri_budget_lod2,
            },
            "implemented_date": prov.implemented_date,
            "last_updated_date": prov.last_updated_date,
            "implemented_version": prov.implemented_version,
            "last_updated_version": prov.last_updated_version,
            "git_commits": list(prov.git_commits),
            "quality_tier": prov.quality_tier,
            "source": {
                "kind": prov.source_kind,
                "origin": prov.source_origin,
                "license": prov.source_license,
                "url": prov.source_url,
            },
            "method": prov.method,
            "steps": list(prov.steps),
            "upgrade_notes": prov.upgrade_notes,
            "assets": {
                "lod0_obj": f"models/{spec.slug}.obj",
                "rth": f"{spec.slug}.rth",
                "mtl": "../taipei_city.mtl",
                "obj_bytes": obj_sz,
                "rth_bytes": rth_sz,
                **metrics,
            },
            "preview_hash": preview_hash,
        })

    trimmed_palette = {k: palette[k] for k in sorted(used_materials) if k in palette}
    catalog = {
        "schema_version": 1,
        "generated_date": dt.date.today().isoformat(),
        "coordinate_system": {
            "scale_m_per_unit": 100.0,
            "axes": "+X East, +Y Up, -Z North",
            "origin_wgs84": [25.0478, 121.5170],
        },
        "summary": {
            "hero_count": len(records),
            "total_tris": total_tris,
            "total_obj_bytes": total_obj_bytes,
            "total_rth_bytes": total_rth_bytes,
        },
        "materials_palette": trimmed_palette,
        "heroes": records,
    }
    CATALOG_JSON.write_text(json.dumps(catalog, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(
        f"[export_heroes] Exported {len(records)} heroes: "
        f"{total_tris} tris | OBJ {total_obj_bytes/1024:.1f} KB | RTH1 {total_rth_bytes/1024:.1f} KB -> {CATALOG_JSON.relative_to(_ROOT)}"
    )
    return catalog


if __name__ == "__main__":
    export_all_heroes()
