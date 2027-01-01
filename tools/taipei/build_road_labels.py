#!/usr/bin/env python3
"""Build compact spatially-deduplicated Taipei OSM road labels JSON for the web HUD overlay.

Output: assets/taipei/road_labels.json
Schema: {"version":1,"names":[[zh,en?],...],"anchors":[nid,hw,x100,z100,...]}
  - x100 / z100 are integer meters relative to Taipei Main Station (+X East, -Z North).
"""

from __future__ import annotations

import json
import math
import pathlib
import sys
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.taipei.bridges import BRIDGES
from tools.taipei.coords import wgs84_to_world_xz
from tools.taipei.loaders import _HW_CLASS_MAP

OSM_DIR = ROOT / "data" / "taipei" / "osm"
OUT_PATH = ROOT / "assets" / "taipei" / "road_labels.json"


def build_road_labels(osm_dir: pathlib.Path = OSM_DIR, out_path: pathlib.Path = OUT_PATH) -> dict:
    files: list[pathlib.Path] = []
    major = osm_dir / "taipei_roads_major.json"
    if major.exists():
        files.append(major)
    files.extend(sorted(osm_dir.glob("roads_*.json")))

    seen_ids: set[int] = set()
    names_list: list[list[str]] = []
    name_to_id: dict[str, int] = {}
    anchors: list[tuple[int, int, int, int]] = []
    grid_dedup: set[tuple[int, int, int]] = set()

    def get_name_id(zh: str, en: str) -> int:
        key = zh or en
        if key not in name_to_id:
            name_to_id[key] = len(names_list)
            names_list.append([zh, en] if (zh and en and en != zh) else [key])
        elif zh and en and en != zh and len(names_list[name_to_id[key]]) == 1:
            names_list[name_to_id[key]].append(en)
        return name_to_id[key]

    def add_anchor(nid: int, hw_cls: int, x: float, z: float, cell: float) -> None:
        gk = (nid, int(math.floor(x / cell)), int(math.floor(z / cell)))
        if gk in grid_dedup:
            return
        grid_dedup.add(gk)
        anchors.append((nid, hw_cls, int(round(x * 100.0)), int(round(z * 100.0))))

    for fp in files:
        data = json.loads(fp.read_text(encoding="utf-8"))
        for el in data.get("elements", []):
            if el.get("type") != "way":
                continue
            wid = int(el.get("id", -1))
            if wid >= 0:
                if wid in seen_ids:
                    continue
                seen_ids.add(wid)
            tags = el.get("tags") or {}
            hw = str(tags.get("highway", ""))
            spec = _HW_CLASS_MAP.get(hw)
            if spec is None:
                continue
            hw_cls = spec[0]
            zh = str(tags.get("name", "")).strip()
            en = str(tags.get("name:en", "")).strip()
            if not zh and not en:
                continue
            geom = el.get("geometry") or []
            if len(geom) < 2:
                continue

            nid = get_name_id(zh, en)
            cell = 1.0 if hw_cls >= 4 else (0.8 if hw_cls >= 2 else 0.45)
            pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]

            # Always include midpoint, plus spaced samples along longer polylines.
            samples: list[tuple[float, float]] = [pts[len(pts) // 2]]
            acc = 0.0
            for i in range(len(pts) - 1):
                ax, az = pts[i]
                bx, bz = pts[i + 1]
                acc += math.hypot(bx - ax, bz - az)
                if acc >= cell:
                    samples.append((bx, bz))
                    acc = 0.0
            for x, z in samples:
                add_anchor(nid, hw_cls, x, z, cell)

    # Add curated bridge midpoints (hw_class = 5) so major river crossings are always named.
    for br_name, lat_a, lon_a, lat_b, lon_b, _hw, _style in BRIDGES:
        ax, az = wgs84_to_world_xz(lat_a, lon_a)
        bx, bz = wgs84_to_world_xz(lat_b, lon_b)
        nid = get_name_id("", br_name)
        add_anchor(nid, 5, 0.5 * (ax + bx), 0.5 * (az + bz), 0.8)

    payload = {
        "version": 1,
        "names": names_list,
        "anchors": [v for a in anchors for v in a],
    }
    raw = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(raw)
    comp = zlib.compress(raw, 9)
    print(
        f"[road_labels] Wrote {out_path.relative_to(ROOT)}: "
        f"names={len(names_list)} anchors={len(anchors)} raw={len(raw)} B ({len(raw)/1024:.1f} KB) "
        f"zlib={len(comp)} B ({len(comp)/1024:.1f} KB)"
    )
    return payload


if __name__ == "__main__":
    build_road_labels()
