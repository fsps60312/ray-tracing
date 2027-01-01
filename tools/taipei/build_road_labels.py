#!/usr/bin/env python3
"""Build compact spatially-deduplicated Taipei OSM road labels JSON (v2) for HUD overlays.

Output: assets/taipei/road_labels.json
Schema:
  {
    "version": 2,
    "names": [[zh, en?], ...],
    "anchors": [nid, hw, x100, z100, tx100, tz100, ...],
    "lines": [nid, npts, x0, z0, x1, z1, ...]
  }
  - x100 / z100 are integer meters relative to Taipei Main Station (+X East, -Z North).
  - tx100 / tz100 are unit local road tangent components scaled by 100.
  - lines are RDP-simplified (4 m eps) road centerlines for interactive hover highlighting.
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


def _rdp(pts: list[tuple[float, float]], eps: float = 0.04) -> list[tuple[float, float]]:
    """Iterative Ramer-Douglas-Peucker polyline simplification (eps in world units, 0.04 = 4 m)."""
    n = len(pts)
    if n <= 2:
        return pts
    eps2 = eps * eps
    keep = [False] * n
    keep[0] = True
    keep[n - 1] = True
    stack: list[tuple[int, int]] = [(0, n - 1)]
    while stack:
        lo, hi = stack.pop()
        if hi - lo <= 1:
            continue
        ax, az = pts[lo]
        bx, bz = pts[hi]
        abx = bx - ax
        abz = bz - az
        ab2 = abx * abx + abz * abz
        max_d2 = -1.0
        max_i = -1
        for i in range(lo + 1, hi):
            px, pz = pts[i]
            if ab2 > 1e-12:
                t = ((px - ax) * abx + (pz - az) * abz) / ab2
                if t < 0.0:
                    t = 0.0
                elif t > 1.0:
                    t = 1.0
                dx = px - (ax + abx * t)
                dz = pz - (az + abz * t)
            else:
                dx = px - ax
                dz = pz - az
            d2 = dx * dx + dz * dz
            if d2 > max_d2:
                max_d2 = d2
                max_i = i
        if max_d2 > eps2 and max_i >= 0:
            keep[max_i] = True
            stack.append((lo, max_i))
            stack.append((max_i, hi))
    return [pts[i] for i in range(n) if keep[i]]


def _tangent_at(pts: list[tuple[float, float]], idx: int) -> tuple[float, float]:
    """Local unit tangent along a polyline at vertex index idx."""
    n = len(pts)
    if n < 2:
        return (1.0, 0.0)
    i0 = max(0, idx - 1)
    i1 = min(n - 1, idx + 1)
    tx = pts[i1][0] - pts[i0][0]
    tz = pts[i1][1] - pts[i0][1]
    ln = math.hypot(tx, tz)
    if ln < 1e-6:
        tx = pts[n - 1][0] - pts[0][0]
        tz = pts[n - 1][1] - pts[0][1]
        ln = math.hypot(tx, tz)
    if ln < 1e-6:
        return (1.0, 0.0)
    return (tx / ln, tz / ln)


def build_road_labels(osm_dir: pathlib.Path = OSM_DIR, out_path: pathlib.Path = OUT_PATH) -> dict:
    files: list[pathlib.Path] = []
    major = osm_dir / "taipei_roads_major.json"
    if major.exists():
        files.append(major)
    files.extend(sorted(osm_dir.glob("roads_*.json")))

    seen_ids: set[int] = set()
    names_list: list[list[str]] = []
    name_to_id: dict[str, int] = {}
    anchors: list[tuple[int, int, int, int, int, int]] = []
    lines: list[int] = []
    line_ways = 0
    line_pts = 0
    grid_dedup: set[tuple[int, int, int]] = set()

    def get_name_id(zh: str, en: str) -> int:
        key = zh or en
        if key not in name_to_id:
            name_to_id[key] = len(names_list)
            names_list.append([zh, en] if (zh and en and en != zh) else [key])
        elif zh and en and en != zh and len(names_list[name_to_id[key]]) == 1:
            names_list[name_to_id[key]].append(en)
        return name_to_id[key]

    def add_anchor(nid: int, hw_cls: int, x: float, z: float, tx: float, tz: float, cell: float) -> None:
        gk = (nid, int(math.floor(x / cell)), int(math.floor(z / cell)))
        if gk in grid_dedup:
            return
        grid_dedup.add(gk)
        ln = math.hypot(tx, tz)
        if ln > 1e-6:
            tx /= ln
            tz /= ln
        else:
            tx, tz = 1.0, 0.0
        anchors.append((
            nid,
            hw_cls,
            int(round(x * 100.0)),
            int(round(z * 100.0)),
            int(round(tx * 100.0)),
            int(round(tz * 100.0)),
        ))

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

            # Always include midpoint, plus spaced samples along longer polylines, each with local tangent.
            mid_i = len(pts) // 2
            samples: list[tuple[float, float, float, float]] = [
                (pts[mid_i][0], pts[mid_i][1], *_tangent_at(pts, mid_i))
            ]
            acc = 0.0
            for i in range(len(pts) - 1):
                ax, az = pts[i]
                bx, bz = pts[i + 1]
                acc += math.hypot(bx - ax, bz - az)
                if acc >= cell:
                    tx, tz = _tangent_at(pts, i + 1)
                    samples.append((bx, bz, tx, tz))
                    acc = 0.0
            for x, z, tx, tz in samples:
                add_anchor(nid, hw_cls, x, z, tx, tz, cell)

            # Append RDP-simplified centerline (4 m eps) for hover road highlighting.
            simp = _rdp(pts, 0.04)
            qpts: list[tuple[int, int]] = []
            for x, z in simp:
                qx = int(round(x * 100.0))
                qz = int(round(z * 100.0))
                if not qpts or qpts[-1][0] != qx or qpts[-1][1] != qz:
                    qpts.append((qx, qz))
            if len(qpts) >= 2:
                lines.append(nid)
                lines.append(len(qpts))
                for qx, qz in qpts:
                    lines.append(qx)
                    lines.append(qz)
                line_ways += 1
                line_pts += len(qpts)

    # Add curated bridge midpoints (hw_class = 5) + highlight spans so major river crossings are always named.
    for br_name, lat_a, lon_a, lat_b, lon_b, _hw, _style in BRIDGES:
        ax, az = wgs84_to_world_xz(lat_a, lon_a)
        bx, bz = wgs84_to_world_xz(lat_b, lon_b)
        nid = get_name_id("", br_name)
        add_anchor(nid, 5, 0.5 * (ax + bx), 0.5 * (az + bz), bx - ax, bz - az, 0.8)
        lines.extend([
            nid, 2,
            int(round(ax * 100.0)), int(round(az * 100.0)),
            int(round(bx * 100.0)), int(round(bz * 100.0)),
        ])
        line_ways += 1
        line_pts += 2

    payload = {
        "version": 2,
        "names": names_list,
        "anchors": [v for a in anchors for v in a],
        "lines": lines,
    }
    raw = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(raw)
    comp = zlib.compress(raw, 9)
    print(
        f"[road_labels] Wrote {out_path.relative_to(ROOT)}: "
        f"v2 names={len(names_list)} anchors={len(anchors)} "
        f"lines={line_ways} ways ({line_pts} pts) "
        f"raw={len(raw)} B ({len(raw)/1024:.1f} KB) "
        f"zlib={len(comp)} B ({len(comp)/1024:.1f} KB)"
    )
    return payload


if __name__ == "__main__":
    build_road_labels()
