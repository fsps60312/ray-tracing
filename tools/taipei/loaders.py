"""Open-data loaders for OSM Overpass JSON, GeoJSON (data.taipei/data.gov.tw), and MOI/NLSC 20m DTM."""

from __future__ import annotations

from dataclasses import dataclass
import json
import math
import pathlib
import re

from .coords import METERS_PER_UNIT, twd97_to_world_xz, wgs84_to_world_xz, world_xz_to_twd97


@dataclass
class BuildingFootprint:
    poly_xz: list[tuple[float, float]]
    height_m: float
    min_height_m: float
    roof_shape: str
    kind: str  # "tower" | "commercial" | "residential"
    source: str
    center_xz: tuple[float, float]


_NUM_RE = re.compile(r"([+-]?\d+(?:\.\d+)?)")


def parse_height_m(tags: dict, default_h: float) -> tuple[float, float]:
    """Extract (height_m, min_height_m) from OSM/GeoJSON tags."""
    h: float | None = None
    for key in ("height", "building:height", "HEIGHT", "BLDG_H"):
        raw = tags.get(key)
        if raw is None:
            continue
        m = _NUM_RE.search(str(raw))
        if m:
            val = float(m.group(1))
            if "ft" in str(raw).lower():
                val *= 0.3048
            if 2.0 <= val <= 550.0:
                h = val
                break

    if h is None:
        for key in ("building:levels", "levels", "LEVELS", "FLOOR"):
            raw = tags.get(key)
            if raw is None:
                continue
            m = _NUM_RE.search(str(raw))
            if m:
                lv = float(m.group(1))
                if 1.0 <= lv <= 130.0:
                    h = lv * 3.4 + 1.0
                    break

    if h is None:
        h = default_h

    min_h = 0.0
    raw_min = tags.get("min_height")
    if raw_min is not None:
        m = _NUM_RE.search(str(raw_min))
        if m:
            min_h = max(0.0, min(h - 2.0, float(m.group(1))))
    return h, min_h


def classify_building(tags: dict, height_m: float) -> str:
    bval = str(tags.get("building", "")).lower()
    if height_m >= 75.0:
        return "tower"
    if bval in ("office", "commercial", "retail", "hotel", "civic", "public", "hospital", "university"):
        return "commercial" if height_m < 60.0 else "tower"
    if height_m >= 38.0:
        return "commercial"
    return "residential"


def _poly_center(pts: list[tuple[float, float]]) -> tuple[float, float]:
    n = len(pts)
    return (sum(p[0] for p in pts) / n, sum(p[1] for p in pts) / n)


def _assemble_relation_ring(members: list[dict], way_nodes: dict[int, list[int]], nodes: dict[int, tuple[float, float]]) -> list[tuple[float, float]]:
    outer_segs: list[list[int]] = []
    for mem in members:
        if mem.get("type") == "way" and mem.get("role", "outer") in ("outer", ""):
            ref = mem.get("ref")
            if ref in way_nodes and len(way_nodes[ref]) >= 2:
                outer_segs.append(list(way_nodes[ref]))
    if not outer_segs:
        return []
    ring = outer_segs.pop(0)
    while outer_segs and ring[0] != ring[-1]:
        tail = ring[-1]
        matched = False
        for i, seg in enumerate(outer_segs):
            if seg[0] == tail:
                ring.extend(seg[1:])
                outer_segs.pop(i)
                matched = True
                break
            if seg[-1] == tail:
                ring.extend(reversed(seg[:-1]))
                outer_segs.pop(i)
                matched = True
                break
        if not matched:
            break
    pts: list[tuple[float, float]] = []
    for nid in ring:
        if nid in nodes:
            lat, lon = nodes[nid]
            pts.append(wgs84_to_world_xz(lat, lon))
    return pts


def load_osm_buildings(path: pathlib.Path, default_height_m: float) -> list[BuildingFootprint]:
    data = json.loads(path.read_text(encoding="utf-8"))
    elements = data.get("elements", [])
    nodes: dict[int, tuple[float, float]] = {}
    way_nodes: dict[int, list[int]] = {}
    for el in elements:
        et = el.get("type")
        if et == "node":
            nodes[el["id"]] = (el["lat"], el["lon"])
        elif et == "way" and "nodes" in el:
            way_nodes[el["id"]] = el["nodes"]

    out: list[BuildingFootprint] = []
    for el in elements:
        tags = el.get("tags")
        if not tags:
            continue
        if "building" not in tags and "building:part" not in tags:
            continue
        et = el.get("type")
        pts: list[tuple[float, float]] = []
        if et == "way":
            geom = el.get("geometry")
            if geom:
                pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
            else:
                for nid in el.get("nodes", []):
                    if nid in nodes:
                        pts.append(wgs84_to_world_xz(*nodes[nid]))
        elif et == "relation":
            pts = _assemble_relation_ring(el.get("members", []), way_nodes, nodes)
        if len(pts) < 3:
            continue
        h, min_h = parse_height_m(tags, default_height_m)
        roof_shape = str(tags.get("roof:shape", "flat")).lower()
        out.append(
            BuildingFootprint(
                poly_xz=pts,
                height_m=h,
                min_height_m=min_h,
                roof_shape=roof_shape,
                kind=classify_building(tags, h),
                source="osm",
                center_xz=_poly_center(pts),
            )
        )
    return out


def load_osm_polygons(path: pathlib.Path, filter_fn) -> list[list[tuple[float, float]]]:
    data = json.loads(path.read_text(encoding="utf-8"))
    elements = data.get("elements", [])
    nodes: dict[int, tuple[float, float]] = {}
    way_nodes: dict[int, list[int]] = {}
    for el in elements:
        if el.get("type") == "node":
            nodes[el["id"]] = (el["lat"], el["lon"])
        elif el.get("type") == "way" and "nodes" in el:
            way_nodes[el["id"]] = el["nodes"]

    polys: list[list[tuple[float, float]]] = []
    for el in elements:
        tags = el.get("tags")
        if not tags or not filter_fn(tags):
            continue
        if el.get("type") == "way":
            geom = el.get("geometry")
            if geom:
                pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
            else:
                pts = [wgs84_to_world_xz(*nodes[n]) for n in el.get("nodes", []) if n in nodes]
            if len(pts) >= 3:
                polys.append(pts)
        elif el.get("type") == "relation":
            pts = _assemble_relation_ring(el.get("members", []), way_nodes, nodes)
            if len(pts) >= 3:
                polys.append(pts)
    return polys


def _coord_to_world(c: list[float]) -> tuple[float, float]:
    # Auto-detect TWD97 (easting > 100000) vs WGS84 (lon ~121, lat ~25)
    if abs(c[0]) > 1000.0:
        return twd97_to_world_xz(float(c[0]), float(c[1]))
    return wgs84_to_world_xz(float(c[1]), float(c[0]))


def load_geojson_buildings(path: pathlib.Path, default_height_m: float) -> list[BuildingFootprint]:
    data = json.loads(path.read_text(encoding="utf-8"))
    out: list[BuildingFootprint] = []
    for feat in data.get("features", []):
        geom = feat.get("geometry") or {}
        props = feat.get("properties") or {}
        gtype = geom.get("type")
        rings: list[list[list[float]]] = []
        if gtype == "Polygon":
            coords = geom.get("coordinates", [])
            if coords:
                rings.append(coords[0])
        elif gtype == "MultiPolygon":
            for poly in geom.get("coordinates", []):
                if poly:
                    rings.append(poly[0])
        h, min_h = parse_height_m(props, default_height_m)
        kind = classify_building(props, h)
        roof_shape = str(props.get("roof:shape", "flat")).lower()
        for ring in rings:
            pts = [_coord_to_world(c) for c in ring]
            if len(pts) >= 3:
                out.append(
                    BuildingFootprint(
                        poly_xz=pts,
                        height_m=h,
                        min_height_m=min_h,
                        roof_shape=roof_shape,
                        kind=kind,
                        source="gov_geojson",
                        center_xz=_poly_center(pts),
                    )
                )
    return out


class TerrainSampler:
    """Provides elevation in world units (1 unit = 100m).

    Uses MOI/NLSC 20m Taiwan DTM (TWD97 E N H grid) when present in data/taipei/dtm/;
    otherwise falls back to an analytic Taipei Basin + surrounding mountain model.
    """

    def __init__(self, dtm_dir: pathlib.Path | None = None) -> None:
        self.grid: list[list[float]] | None = None
        self.e0 = 0.0
        self.n0 = 0.0
        self.step = 20.0
        self.nx = 0
        self.ny = 0
        self.mode = "analytic_taipei_basin"

        if dtm_dir and dtm_dir.exists():
            candidates = sorted(
                list(dtm_dir.glob("*.grd")) + list(dtm_dir.glob("*.xyz")) + list(dtm_dir.glob("*.asc"))
            )
            if candidates:
                if self._try_load_xyz(candidates[0]):
                    self.mode = f"dtm:{candidates[0].name}"

    def _try_load_xyz(self, path: pathlib.Path) -> bool:
        try:
            pts: dict[tuple[int, int], float] = {}
            es: set[int] = set()
            ns: set[int] = set()
            with path.open("r", encoding="utf-8", errors="ignore") as f:
                for line in f:
                    parts = line.strip().replace(",", " ").split()
                    if len(parts) < 3:
                        continue
                    try:
                        e = int(round(float(parts[0])))
                        n = int(round(float(parts[1])))
                        h = float(parts[2])
                    except ValueError:
                        continue
                    if 280000 <= e <= 330000 and 2750000 <= n <= 2800000:
                        es.add(e)
                        ns.add(n)
                        pts[(e, n)] = h
            if len(es) < 4 or len(ns) < 4:
                return False
            e_list = sorted(es)
            n_list = sorted(ns)
            self.step = float(e_list[1] - e_list[0])
            if self.step <= 0.0:
                return False
            self.e0 = float(e_list[0])
            self.n0 = float(n_list[0])
            self.nx = len(e_list)
            self.ny = len(n_list)
            e_idx = {v: i for i, v in enumerate(e_list)}
            n_idx = {v: i for i, v in enumerate(n_list)}
            grid = [[0.0] * self.nx for _ in range(self.ny)]
            for (e, n), h in pts.items():
                grid[n_idx[n]][e_idx[e]] = h
            self.grid = grid
            return True
        except Exception:
            return False

    def _analytic_height_m(self, x: float, z: float) -> float:
        # World units: 1 unit = 100 m; origin = Taipei Main Station (25.0478N, 121.5170E)
        h = 5.0  # Taipei Basin average floor

        def hill(cx: float, cz: float, rx: float, rz: float, amp: float) -> float:
            d2 = ((x - cx) / rx) ** 2 + ((z - cz) / rz) ** 2
            return amp * math.exp(-d2)

        # North: Yangmingshan Volcanic Group (Qixingshan 1,120m, Datunshan 1,092m, Shamaoshan, Zhuzihu)
        h += hill(37.0, -136.0, 56.0, 44.0, 1080.0)   # Qixingshan
        h += hill(-2.0, -144.0, 48.0, 38.0, 960.0)    # Datunshan
        h += hill(14.0, -110.0, 42.0, 30.0, 520.0)    # Yangmingshan ridge
        h += hill(92.0, -108.0, 58.0, 42.0, 560.0)    # Wuzhishan / Neihu hills
        h += hill(82.0, -56.0, 34.0, 22.0, 240.0)     # Jinmian / Neihu foothills

        # Yuanshan ridge (Grand Hotel sits at ~80m overlooking Keelung River)
        h += hill(9.2, -34.2, 11.0, 6.5, 62.0)

        # East: Nangang & Four Beasts / Elephant Mountain (Xiangshan 183m -> Nangangshan 375m)
        h += hill(62.0, 28.0, 22.0, 16.0, 170.0)      # Xiangshan
        h += hill(108.0, 36.0, 46.0, 38.0, 380.0)     # Nangang ridge
        h += hill(138.0, 12.0, 48.0, 42.0, 420.0)     # East Nangang / Xizhi border

        # South: Wenshan / Maokong / Muzha hills
        h += hill(58.0, 86.0, 64.0, 38.0, 440.0)      # Maokong / Muzha
        h += hill(-6.0, 92.0, 46.0, 32.0, 260.0)      # Xindian / Jingmei south ridge

        # West: Guanyinshan backdrop across Tamsui River
        h += hill(-78.0, -78.0, 34.0, 30.0, 560.0)

        # Keep central urban basin flat (suppress accidental skirt overlap from mountains)
        basin_d = math.hypot((x - 18.0) / 56.0, (z + 2.0) / 40.0)
        if basin_d < 1.0:
            blend = basin_d * basin_d
            h = 5.0 * (1.0 - blend) + h * blend
        return max(1.0, h)

    def sample_y(self, x: float, z: float) -> float:
        """Return ground elevation in world units (1 unit = 100 m)."""
        if self.grid is not None:
            e, n = world_xz_to_twd97(x, z)
            fx = (e - self.e0) / self.step
            fy = (n - self.n0) / self.step
            if 0.0 <= fx <= self.nx - 1.001 and 0.0 <= fy <= self.ny - 1.001:
                x0 = int(fx)
                y0 = int(fy)
                tx = fx - x0
                ty = fy - y0
                h00 = self.grid[y0][x0]
                h10 = self.grid[y0][x0 + 1]
                h01 = self.grid[y0 + 1][x0]
                h11 = self.grid[y0 + 1][x0 + 1]
                h_m = (h00 * (1 - tx) + h10 * tx) * (1 - ty) + (h01 * (1 - tx) + h11 * tx) * ty
                return h_m / METERS_PER_UNIT
        return self._analytic_height_m(x, z) / METERS_PER_UNIT
