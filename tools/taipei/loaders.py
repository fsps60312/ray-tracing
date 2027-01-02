"""Open-data loaders: MOI/NLSC 20m DTM, Mapzen Terrarium DEM tiles, OSM JSON, and GeoJSON."""

from __future__ import annotations

from dataclasses import dataclass, field
import json
import math
import pathlib
import re
import sys

_TOOLS_DIR = str(pathlib.Path(__file__).resolve().parent.parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from png_util import decode_png_rgb
from .coords import (
    METERS_PER_UNIT,
    twd97_to_world_xz,
    wgs84_to_world_xz,
    world_xz_to_twd97,
    world_xz_to_wgs84,
)
from .geometry import point_in_poly_2d

# Major river centerlines (world XZ) used to keep channels cleanly recessed below SRTM surface noise.
MAJOR_RIVER_CHANNELS: tuple[tuple[list[tuple[float, float]], float], ...] = (
    ([wgs84_to_world_xz(*ll) for ll in [(25.108, 121.469), (25.090, 121.486), (25.072, 121.500), (25.048, 121.500), (25.025, 121.487)]], 2.0),
    ([wgs84_to_world_xz(*ll) for ll in [(25.098, 121.498), (25.084, 121.515), (25.0755, 121.5442), (25.0728, 121.564), (25.058, 121.584), (25.056, 121.622)]], 0.95),
    ([wgs84_to_world_xz(*ll) for ll in [
        (25.0250, 121.4870), (25.0220, 121.5040), (25.0210, 121.5140),
        (25.0185, 121.5205), (25.0155, 121.5225), (25.0120, 121.5275),
        (25.0080, 121.5300), (24.9980, 121.5330), (24.9760, 121.5350),
    ]], 1.20),
)


@dataclass
class BuildingFootprint:
    poly_xz: list[tuple[float, float]]
    height_m: float
    min_height_m: float
    roof_shape: str
    kind: str  # "tower" | "commercial" | "residential"
    source: str
    center_xz: tuple[float, float]
    civic_role: str = ""
    has_explicit_height: bool = False
    has_explicit_levels: bool = False
    has_explicit_kind: bool = False
    osm_building_tag: str = ""
    floor_count: int = 0
    has_basement: bool = False
    osm_id: int = 0
    is_building_part: bool = False
    relation_id: int = 0
    relation_role: str = ""
    name: str = ""
    shop_tag: str = ""
    holes_xz: list[list[tuple[float, float]]] = field(default_factory=list)


_NUM_RE = re.compile(r"([+-]?\d+(?:\.\d+)?)")


def parse_height_m_detailed(tags: dict, default_h: float) -> tuple[float, float, bool, bool, int]:
    """Extract (height_m, min_height_m, has_explicit_height, has_explicit_levels, levels_int) from OSM/GeoJSON tags."""
    h: float | None = None
    has_explicit_height = False
    has_explicit_levels = False
    levels_int = 0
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
                has_explicit_height = True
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
                    has_explicit_levels = True
                    levels_int = int(round(lv))
                    break

    if h is None:
        h = default_h

    min_h = 0.0
    raw_min = tags.get("min_height")
    if raw_min is not None:
        m = _NUM_RE.search(str(raw_min))
        if m:
            min_h = max(0.0, min(h - 2.0, float(m.group(1))))
    return h, min_h, has_explicit_height, has_explicit_levels, levels_int


def parse_height_m(tags: dict, default_h: float) -> tuple[float, float]:
    """Extract (height_m, min_height_m) from OSM/GeoJSON tags."""
    h, min_h, _, _, _ = parse_height_m_detailed(tags, default_h)
    return h, min_h


def classify_building(tags: dict, height_m: float) -> str:
    bval = str(tags.get("building", "")).lower()
    if height_m >= 68.0:
        return "tower"
    if bval in ("office", "commercial", "retail", "hotel", "civic", "public", "hospital", "university"):
        return "commercial" if height_m < 55.0 else "tower"
    if height_m >= 36.0:
        return "commercial"
    return "residential"


def classify_civic_role(tags: dict) -> str:
    """Map OSM amenity/building/healthcare/social_facility tags to statutory civic roles."""
    am = str(tags.get("amenity", "")).lower()
    bval = str(tags.get("building", "")).lower()
    hc = str(tags.get("healthcare", "")).lower()
    sf = str(tags.get("social_facility", "")).lower()
    if am == "police" or bval == "police":
        return "police"
    if am == "fire_station" or bval == "fire_station":
        return "fire_station"
    if am in ("hospital", "clinic") or bval in ("hospital", "clinic") or hc in ("hospital", "clinic"):
        return "hospital"
    if am in ("school", "kindergarten", "university", "college") or bval in ("school", "kindergarten", "university", "college"):
        return "school"
    if (
        am in ("social_facility", "community_centre")
        or sf in ("nursing_home", "assisted_living", "group_home", "outreach", "day_care")
        or hc == "nursing_home"
    ):
        return "elder_care"
    if am in ("post_office", "library", "marketplace") or bval in ("library", "marketplace", "civic", "public"):
        return "post_library"
    if (str(tags.get("religion", "")).lower() == "christian" and am == "place_of_worship") or bval in ("church", "cathedral", "chapel"):
        return "church"
    if bval == "parking" or (am == "parking" and str(tags.get("parking", "")).lower() == "multi-storey"):
        return "parking"
    return ""


def _poly_center(pts: list[tuple[float, float]]) -> tuple[float, float]:
    n = len(pts)
    return (sum(p[0] for p in pts) / n, sum(p[1] for p in pts) / n)


def estimate_default_height_m(tags: dict, poly_xz: list[tuple[float, float]], district_default_h: float) -> float:
    """Deterministic realistic Taipei default height when OSM lacks height/building:levels."""
    bval = str(tags.get("building", "")).lower()
    cx = sum(p[0] for p in poly_xz) / len(poly_xz)
    cz = sum(p[1] for p in poly_xz) / len(poly_xz)
    h_u = (abs(int(round(cx * 97.0 + cz * 53.0))) * 2654435761) & 0xFFFF
    frac = h_u / 65535.0
    # Shoelace footprint area in world units (1 unit^2 = 10,000 m^2)
    area_m2 = 0.0
    n = len(poly_xz)
    for i in range(n):
        x1, z1 = poly_xz[i]
        x2, z2 = poly_xz[(i + 1) % n]
        area_m2 += x1 * z2 - x2 * z1
    area_m2 = abs(area_m2) * 5000.0

    if bval in ("house", "detached", "semidetached_house", "terrace", "bungalow", "cabin", "shed", "garage", "garages", "kiosk", "roof"):
        return 6.8 + frac * 4.4
    if bval in ("apartments", "residential", "dormitory"):
        return 13.0 + frac * 11.0
    if bval in ("commercial", "office", "retail", "hotel"):
        return 19.0 + frac * 17.0
    if bval in ("school", "university", "college", "hospital", "civic", "public", "government"):
        return 14.0 + frac * 8.0
    if bval in ("industrial", "warehouse"):
        return 9.0 + frac * 6.0
    # Generic building=yes: scale smoothly with footprint size around Taipei typical 4-6F walkups/mid-rises
    base = max(9.5, min(district_default_h, 11.0 + min(area_m2, 1200.0) * 0.006))
    return base + frac * 8.5


def _assemble_relation_rings_by_role(
    members: list[dict],
    way_nodes: dict[int, list[int]],
    nodes: dict[int, tuple[float, float]],
    roles: tuple[str, ...],
) -> list[list[tuple[float, float]]]:
    """Stitch closed polygon rings matching `roles` from an OSM multipolygon relation."""
    segs: list[list[tuple[float, float]]] = []
    for mem in members:
        if mem.get("type") != "way" or mem.get("role", "outer") not in roles:
            continue
        geom = mem.get("geometry")
        if geom and len(geom) >= 2:
            segs.append([wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom])
            continue
        ref = mem.get("ref")
        if ref in way_nodes and len(way_nodes[ref]) >= 2:
            seg_pts = [wgs84_to_world_xz(*nodes[nid]) for nid in way_nodes[ref] if nid in nodes]
            if len(seg_pts) >= 2:
                segs.append(seg_pts)
    if not segs:
        return []

    def _close(a: tuple[float, float], b: tuple[float, float]) -> bool:
        return abs(a[0] - b[0]) < 1e-4 and abs(a[1] - b[1]) < 1e-4

    rings: list[list[tuple[float, float]]] = []
    while segs:
        ring = segs.pop(0)
        while segs and not _close(ring[0], ring[-1]):
            tail = ring[-1]
            matched = False
            for i, seg in enumerate(segs):
                if _close(seg[0], tail):
                    ring.extend(seg[1:])
                    segs.pop(i)
                    matched = True
                    break
                if _close(seg[-1], tail):
                    ring.extend(reversed(seg[:-1]))
                    segs.pop(i)
                    matched = True
                    break
            if not matched:
                break
        if len(ring) >= 3:
            rings.append(ring)
    return rings


def _assemble_relation_rings(members: list[dict], way_nodes: dict[int, list[int]], nodes: dict[int, tuple[float, float]]) -> list[list[tuple[float, float]]]:
    """Stitch all outer rings from an OSM multipolygon relation."""
    return _assemble_relation_rings_by_role(members, way_nodes, nodes, ("outer", ""))


def _assemble_relation_outer_inner(
    members: list[dict],
    way_nodes: dict[int, list[int]],
    nodes: dict[int, tuple[float, float]],
) -> tuple[list[tuple[float, float]], list[list[tuple[float, float]]]]:
    """Return primary outer ring + valid CW inner courtyard/atrium rings (>= 25 m^2 inside outer)."""
    outers = _assemble_relation_rings_by_role(members, way_nodes, nodes, ("outer", ""))
    if not outers:
        return [], []
    outer = outers[0]
    inners_raw = _assemble_relation_rings_by_role(members, way_nodes, nodes, ("inner",))
    if not inners_raw:
        return outer, []

    def _signed_area(pts: list[tuple[float, float]]) -> float:
        s = 0.0
        n = len(pts)
        for i in range(n):
            ax, az = pts[i]
            bx, bz = pts[(i + 1) % n]
            s += ax * bz - bx * az
        return 0.5 * s

    valid_holes: list[list[tuple[float, float]]] = []
    for hr in inners_raw:
        if len(hr) > 3 and abs(hr[0][0] - hr[-1][0]) < 1e-4 and abs(hr[0][1] - hr[-1][1]) < 1e-4:
            hr = hr[:-1]
        if len(hr) < 3:
            continue
        area = _signed_area(hr)
        if abs(area) < 0.0025:  # < 25 m^2 in world units (1 u^2 = 10,000 m^2)
            continue
        if area < 0.0:
            hr = list(reversed(hr))  # CW in +Y-up XZ => inward courtyard normals
        cx = sum(p[0] for p in hr) / len(hr)
        cz = sum(p[1] for p in hr) / len(hr)
        if point_in_poly_2d(cx, cz, outer):
            valid_holes.append(hr)
    return outer, valid_holes


def _assemble_relation_ring(members: list[dict], way_nodes: dict[int, list[int]], nodes: dict[int, tuple[float, float]]) -> list[tuple[float, float]]:
    rings = _assemble_relation_rings(members, way_nodes, nodes)
    return rings[0] if rings else []


def _is_underground_building(tags: dict) -> bool:
    """Exclude purely subsurface OSM buildings (underground malls, MRT stations, B1 garages) without dropping hillside residential buildings."""
    if str(tags.get("location", "")).lower() == "underground":
        return True
    if str(tags.get("tunnel", "")).lower() in ("yes", "building_passage"):
        return True
    bl = str(tags.get("building:levels", "")).strip()
    if bl == "0":
        return True
    has_above_ground = (
        "height" in tags
        or "building:height" in tags
        or bool(bl and bl != "0")
    )
    if not has_above_ground:
        if str(tags.get("level", "")).strip().startswith("-"):
            return True
        if str(tags.get("layer", "")).strip().startswith("-"):
            bval = str(tags.get("building", "")).lower()
            if (
                bval in ("transportation", "train_station", "subway", "parking", "service", "retail")
                or tags.get("railway")
                or tags.get("station") == "subway"
            ):
                return True
    return False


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
    # Map member ways/relations that belong to building relations (outline / part roles)
    way_rel_info: dict[int, tuple[int, str]] = {}
    for el in elements:
        if el.get("type") != "relation":
            continue
        rtags = el.get("tags") or {}
        rt = str(rtags.get("type", "")).lower()
        roles = {str(m.get("role", "")).lower() for m in el.get("members", [])}
        if rt != "building" and "part" not in roles and "outline" not in roles:
            continue
        rid = int(el.get("id", 0))
        for m in el.get("members", []):
            if m.get("type") == "way":
                role = str(m.get("role", "")).lower()
                if role in ("outline", "part", "outer"):
                    ref = int(m.get("ref", 0))
                    # Prefer explicit 'outline'/'part' over generic 'outer'
                    if ref not in way_rel_info or role in ("outline", "part"):
                        way_rel_info[ref] = (rid, role)

    for el in elements:
        tags = el.get("tags")
        if not tags:
            continue
        if "building" not in tags and "building:part" not in tags:
            continue
        if _is_underground_building(tags):
            continue
        et = el.get("type")
        el_id = int(el.get("id", 0))
        pts: list[tuple[float, float]] = []
        holes: list[list[tuple[float, float]]] = []
        if et == "way":
            geom = el.get("geometry")
            if geom:
                pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
            else:
                for nid in el.get("nodes", []):
                    if nid in nodes:
                        pts.append(wgs84_to_world_xz(*nodes[nid]))
        elif et == "relation":
            pts, holes = _assemble_relation_outer_inner(el.get("members", []), way_nodes, nodes)
        if len(pts) < 3:
            continue
        est_h = estimate_default_height_m(tags, pts, default_height_m)
        h, min_h, has_exp_h, has_exp_lv, lv_int = parse_height_m_detailed(tags, est_h)
        roof_shape = str(tags.get("roof:shape", "flat")).lower()
        btag = str(tags.get("building", "")).lower().strip()
        is_part = ("building:part" in tags) and ("building" not in tags)
        civic_role = classify_civic_role(tags)
        has_exp_kind = bool((btag and btag != "yes") or civic_role)
        rel_id, rel_role = way_rel_info.get(el_id, (0, "")) if et == "way" else (0, "")
        if et == "relation" and str(tags.get("type", "")).lower() == "building":
            rel_id, rel_role = el_id, "outline"
        shop_tag = str(tags.get("shop", "")).lower().strip()
        b_name = str(tags.get("name:zh") or tags.get("name") or tags.get("name:en") or "").strip()
        out.append(
            BuildingFootprint(
                poly_xz=pts,
                height_m=h,
                min_height_m=min_h,
                roof_shape=roof_shape,
                kind=classify_building(tags, h),
                source="osm",
                center_xz=_poly_center(pts),
                civic_role=civic_role,
                has_explicit_height=has_exp_h,
                has_explicit_levels=has_exp_lv,
                has_explicit_kind=has_exp_kind,
                osm_building_tag=btag,
                floor_count=lv_int,
                osm_id=el_id,
                is_building_part=is_part,
                relation_id=rel_id,
                relation_role=rel_role,
                name=b_name,
                shop_tag=shop_tag,
                holes_xz=holes,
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
            for pts in _assemble_relation_rings(el.get("members", []), way_nodes, nodes):
                if len(pts) >= 3:
                    polys.append(pts)
    return polys


@dataclass
class RoadWay:
    hw_class: int  # 0=living/alley, 1=res/unclass, 2=tertiary, 3=secondary, 4=primary, 5=trunk, 6=motorway, 7=runway
    flags: int     # bit0=bridge/elevated, bit1=oneway, bit2=has_median
    width_m: float
    pts_xz: list[tuple[float, float]]
    layer: int = 0
    is_tunnel: bool = False
    osm_id: int = 0
    node_ids: list[int] = field(default_factory=list)
    is_link: bool = False
    tunnel_kind: str = ""
    name: str = ""


_HW_CLASS_MAP: dict[str, tuple[int, float]] = {
    "living_street": (0, 5.0),
    "residential": (1, 7.5),
    "unclassified": (1, 8.0),
    "tertiary_link": (2, 8.0),
    "tertiary": (2, 12.0),
    "secondary_link": (3, 9.0),
    "secondary": (3, 18.0),
    "primary_link": (4, 10.0),
    "primary": (4, 24.0),
    "trunk_link": (5, 10.0),
    "trunk": (5, 22.0),
    "motorway_link": (6, 9.0),
    "motorway": (6, 20.0),
}


def load_detailed_osm_roads(osm_dir: pathlib.Path) -> list[RoadWay]:
    """Load deduplicated detailed OSM road ways (major + all local districts) with widths & flags."""
    files: list[pathlib.Path] = []
    major = osm_dir / "taipei_roads_major.json"
    if major.exists():
        files.append(major)
    files.extend(sorted(osm_dir.glob("roads_*.json")))
    if not files:
        legacy = osm_dir / "taipei_roads.json"
        if legacy.exists():
            files.append(legacy)

    seen_ids: set[int] = set()
    out: list[RoadWay] = []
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
            geom = el.get("geometry")
            if not geom or len(geom) < 2:
                continue
            hw_class, default_w = spec
            width_m = default_w
            raw_w = tags.get("width")
            if raw_w is not None:
                m = _NUM_RE.search(str(raw_w))
                if m:
                    wv = float(m.group(1))
                    if 2.0 <= wv <= 80.0:
                        width_m = wv
            lanes = 0
            raw_l = tags.get("lanes")
            if raw_l is not None:
                m = _NUM_RE.search(str(raw_l))
                if m:
                    lanes = int(round(float(m.group(1))))
                    if raw_w is None and 1 <= lanes <= 14:
                        lane_w = 3.5 if hw_class >= 4 else 3.1
                        width_m = max(width_m * 0.65, lanes * lane_w + 1.5)
            layer = 0
            raw_layer = tags.get("layer")
            if raw_layer is not None:
                ml = _NUM_RE.search(str(raw_layer))
                if ml:
                    layer = max(-2, min(5, int(round(float(ml.group(1))))))
            br = str(tags.get("bridge", "")).lower()
            is_bridge = br in ("yes", "viaduct", "true", "1")
            tn = str(tags.get("tunnel", "")).lower()
            is_tunnel = tn in ("yes", "building_passage", "avalanche_protector", "1", "true") or (layer < 0 and not is_bridge)
            if is_bridge and layer <= 0:
                layer = 1
            flags = 0
            if is_bridge or layer > 0:
                flags |= 1
            oneway_tag = str(tags.get("oneway", "")).lower()
            pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
            raw_nodes = el.get("nodes")
            node_ids = [int(nid) for nid in raw_nodes] if (isinstance(raw_nodes, list) and len(raw_nodes) == len(pts)) else []
            if oneway_tag == "-1":
                pts.reverse()
                if node_ids:
                    node_ids.reverse()
                flags |= 2
            elif oneway_tag in ("yes", "1", "true"):
                flags |= 2
            if not hw.endswith("_link") and (
                (hw_class in (3, 4, 5) and lanes >= 6)
                or (hw_class in (4, 5) and width_m >= 24.0)
                or (hw_class == 4 and lanes >= 4 and str(tags.get("dual_carriageway", "")) == "yes")
            ):
                flags |= 4
            out.append(
                RoadWay(
                    hw_class=hw_class,
                    flags=flags,
                    width_m=width_m,
                    pts_xz=pts,
                    layer=layer,
                    is_tunnel=is_tunnel,
                    osm_id=wid if wid >= 0 else 0,
                    node_ids=node_ids,
                    is_link=hw.endswith("_link"),
                    tunnel_kind=tn,
                    name=str(tags.get("name", "")),
                )
            )
    return out


def load_osm_roads(path: pathlib.Path) -> list[tuple[str, list[tuple[float, float]]]]:
    """Return list of (highway_class, world_xz_polyline) from Overpass JSON."""
    if not path.exists():
        return []
    data = json.loads(path.read_text(encoding="utf-8"))
    roads: list[tuple[str, list[tuple[float, float]]]] = []
    for el in data.get("elements", []):
        if el.get("type") != "way":
            continue
        tags = el.get("tags") or {}
        hw = str(tags.get("highway", ""))
        geom = el.get("geometry")
        if not hw or not geom or len(geom) < 2:
            continue
        pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
        roads.append((hw, pts))
    return roads


def _coord_to_world(c: list[float]) -> tuple[float, float]:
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
        h, min_h, has_exp_h, has_exp_lv, lv_int = parse_height_m_detailed(props, default_height_m)
        kind = classify_building(props, h)
        roof_shape = str(props.get("roof:shape", "flat")).lower()
        btag = str(props.get("building", "")).lower().strip()
        civic_role = classify_civic_role(props)
        has_exp_kind = bool((btag and btag != "yes") or civic_role)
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
                        civic_role=civic_role,
                        has_explicit_height=has_exp_h,
                        has_explicit_levels=has_exp_lv,
                        has_explicit_kind=has_exp_kind,
                        osm_building_tag=btag,
                        floor_count=lv_int,
                    )
                )
    return out


def _point_to_seg_dist(px: float, pz: float, ax: float, az: float, bx: float, bz: float) -> float:
    dx, dz = bx - ax, bz - az
    l2 = dx * dx + dz * dz
    if l2 < 1e-8:
        return math.hypot(px - ax, pz - az)
    t = max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / l2))
    return math.hypot(px - (ax + t * dx), pz - (az + t * dz))


class TerrainSampler:
    """Provides elevation in world units (1 unit = 100 m).

    Priority:
      1. MOI/NLSC 20 m Taiwan DTM (TWD97 E N H grid) in data/taipei/dtm/ (OGDL v1.0)
      2. Mapzen Terrarium 30 m SRTM/USGS PNG tiles in data/taipei/dem/
      3. Analytic Taipei Basin + surrounding mountain fallback
    """

    def __init__(self, dtm_dir: pathlib.Path | None = None, dem_dir: pathlib.Path | None = None) -> None:
        self.grid: list[list[float]] | None = None
        self.e0 = 0.0
        self.n0 = 0.0
        self.step = 20.0
        self.nx = 0
        self.ny = 0
        self.dem_tiles: dict[tuple[int, int], tuple[int, int, bytes]] = {}
        self.dem_zoom = 12
        self.bare_grid: list[list[float]] | None = None
        self.bare_nx = 240
        self.bare_nz = 300
        self.bare_x0 = -72.0
        self.bare_x1 = 152.0
        self.bare_z0 = -182.0
        self.bare_z1 = 102.0
        self.mode = "analytic_taipei_basin"

        if dtm_dir and dtm_dir.exists():
            candidates = sorted(
                list(dtm_dir.glob("*.grd")) + list(dtm_dir.glob("*.xyz")) + list(dtm_dir.glob("*.asc"))
            )
            if candidates and self._try_load_xyz(candidates[0]):
                self.mode = f"dtm:{candidates[0].name}"
                return

        if dem_dir and dem_dir.exists():
            tiles = sorted(dem_dir.glob("*.png"))
            for tp in tiles:
                parts = tp.stem.split("_")
                if len(parts) != 3:
                    continue
                try:
                    z, tx, ty = int(parts[0]), int(parts[1]), int(parts[2])
                    w, h, rgb = decode_png_rgb(tp.read_bytes())
                    self.dem_zoom = z
                    self.dem_tiles[(tx, ty)] = (w, h, rgb)
                except Exception:
                    continue
            if self.dem_tiles:
                self._build_bare_earth_grid()
                self.mode = f"terrarium_dem:z{self.dem_zoom}({len(self.dem_tiles)}_tiles,bare_dtm)"

    def _build_bare_earth_grid(self) -> None:
        """Separable morphological opening strips narrow SRTM skyscraper radar spikes while keeping real hills crisp."""
        nx, nz = self.bare_nx, self.bare_nz
        x0, x1, z0, z1 = self.bare_x0, self.bare_x1, self.bare_z0, self.bare_z1
        dx = (x1 - x0) / (nx - 1)
        dz = (z1 - z0) / (nz - 1)
        raw = [[0.0] * nx for _ in range(nz)]
        for j in range(nz):
            z = z0 + j * dz
            for i in range(nx):
                x = x0 + i * dx
                lat, lon = world_xz_to_wgs84(x, z)
                h = self._sample_terrarium_m(lat, lon)
                raw[j][i] = max(0.0, h) if h is not None else self._analytic_height_m(x, z)

        r = 3
        er_x = [[min(raw[j][max(0, i - r) : min(nx, i + r + 1)]) for i in range(nx)] for j in range(nz)]
        er = [[min(er_x[k][i] for k in range(max(0, j - r), min(nz, j + r + 1))) for i in range(nx)] for j in range(nz)]
        di_x = [[max(er[j][max(0, i - r) : min(nx, i + r + 1)]) for i in range(nx)] for j in range(nz)]
        op = [[max(di_x[k][i] for k in range(max(0, j - r), min(nz, j + r + 1))) for i in range(nx)] for j in range(nz)]

        # Smoothly blend bare-earth opened heights into raw DEM between 35m and 70m so mountains stay sharp
        bl = [[0.0] * nx for _ in range(nz)]
        for j in range(nz):
            for i in range(nx):
                rv, ov = raw[j][i], op[j][i]
                u = max(0.0, min(1.0, (ov - 35.0) / 35.0))
                u = u * u * (3.0 - 2.0 * u)
                bl[j][i] = ov * (1.0 - u) + rv * u

        # 2-pass separable 3-tap binomial smooth restricted to the flat urban basin (op < 50m)
        sm = [list(row) for row in bl]
        for _ in range(2):
            sm_x = [
                [(sm[j][max(0, i - 1)] + 2.0 * sm[j][i] + sm[j][min(nx - 1, i + 1)]) * 0.25 for i in range(nx)]
                for j in range(nz)
            ]
            sm_y = [
                [(sm_x[max(0, j - 1)][i] + 2.0 * sm_x[j][i] + sm_x[min(nz - 1, j + 1)][i]) * 0.25 for i in range(nx)]
                for j in range(nz)
            ]
            for j in range(nz):
                for i in range(nx):
                    if op[j][i] < 50.0:
                        sm[j][i] = sm_y[j][i]
        self.bare_grid = sm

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

    def _sample_terrarium_m(self, lat: float, lon: float) -> float | None:
        z = self.dem_zoom
        n = 1 << z
        fx = (lon + 180.0) / 360.0 * n
        lat_r = math.radians(max(-85.05, min(85.05, lat)))
        fy = (1.0 - math.asinh(math.tan(lat_r)) / math.pi) * 0.5 * n

        def fetch(px_g: float, py_g: float) -> float | None:
            tx = int(math.floor(px_g))
            ty = int(math.floor(py_g))
            tile = self.dem_tiles.get((tx, ty))
            if tile is None:
                return None
            tw, th, rgb = tile
            ix = max(0, min(tw - 1, int((px_g - tx) * tw)))
            iy = max(0, min(th - 1, int((py_g - ty) * th)))
            off = (iy * tw + ix) * 3
            return (rgb[off] * 256.0 + rgb[off + 1] + rgb[off + 2] / 256.0) - 32768.0

        # Bilinear sample at fractional pixel coordinates within the mosaic
        px_m = fx * 256.0 - 0.5
        py_m = fy * 256.0 - 0.5
        x0 = math.floor(px_m)
        y0 = math.floor(py_m)
        tx_f = px_m - x0
        ty_f = py_m - y0
        h00 = fetch((x0 + 0.5) / 256.0, (y0 + 0.5) / 256.0)
        h10 = fetch((x0 + 1.5) / 256.0, (y0 + 0.5) / 256.0)
        h01 = fetch((x0 + 0.5) / 256.0, (y0 + 1.5) / 256.0)
        h11 = fetch((x0 + 1.5) / 256.0, (y0 + 1.5) / 256.0)
        if h00 is None:
            return None
        if h10 is None:
            h10 = h00
        if h01 is None:
            h01 = h00
        if h11 is None:
            h11 = h00
        return (h00 * (1.0 - tx_f) + h10 * tx_f) * (1.0 - ty_f) + (h01 * (1.0 - tx_f) + h11 * tx_f) * ty_f

    def _analytic_height_m(self, x: float, z: float) -> float:
        h = 5.0

        def hill(cx: float, cz: float, rx: float, rz: float, amp: float) -> float:
            d2 = ((x - cx) / rx) ** 2 + ((z - cz) / rz) ** 2
            return amp * math.exp(-d2)

        h += hill(37.0, -136.0, 56.0, 44.0, 1080.0)
        h += hill(-2.0, -144.0, 48.0, 38.0, 960.0)
        h += hill(14.0, -110.0, 42.0, 30.0, 520.0)
        h += hill(92.0, -108.0, 58.0, 42.0, 560.0)
        h += hill(82.0, -56.0, 34.0, 22.0, 240.0)
        h += hill(9.2, -34.2, 11.0, 6.5, 62.0)
        h += hill(62.0, 28.0, 22.0, 16.0, 170.0)
        h += hill(108.0, 36.0, 46.0, 38.0, 380.0)
        h += hill(138.0, 12.0, 48.0, 42.0, 420.0)
        h += hill(58.0, 86.0, 64.0, 38.0, 440.0)
        h += hill(-6.0, 92.0, 46.0, 32.0, 260.0)
        h += hill(-78.0, -78.0, 34.0, 30.0, 560.0)

        basin_d = math.hypot((x - 18.0) / 56.0, (z + 2.0) / 40.0)
        if basin_d < 1.0:
            blend = basin_d * basin_d
            h = 5.0 * (1.0 - blend) + h * blend
        return max(1.0, h)

    def sample_raw_meters(self, x: float, z: float) -> float:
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
                return (h00 * (1 - tx) + h10 * tx) * (1 - ty) + (h01 * (1 - tx) + h11 * tx) * ty

        if self.bare_grid is not None:
            if self.bare_x0 <= x <= self.bare_x1 and self.bare_z0 <= z <= self.bare_z1:
                fx = (x - self.bare_x0) / (self.bare_x1 - self.bare_x0) * (self.bare_nx - 1)
                fz = (z - self.bare_z0) / (self.bare_z1 - self.bare_z0) * (self.bare_nz - 1)
                i0 = max(0, min(self.bare_nx - 2, int(fx)))
                j0 = max(0, min(self.bare_nz - 2, int(fz)))
                tx = fx - i0
                tz = fz - j0
                g = self.bare_grid
                h00 = g[j0][i0]
                h10 = g[j0][i0 + 1]
                h01 = g[j0 + 1][i0]
                h11 = g[j0 + 1][i0 + 1]
                return (h00 * (1.0 - tx) + h10 * tx) * (1.0 - tz) + (h01 * (1.0 - tx) + h11 * tx) * tz

        if self.dem_tiles:
            lat, lon = world_xz_to_wgs84(x, z)
            h = self._sample_terrarium_m(lat, lon)
            if h is not None:
                return max(0.0, h)

        return self._analytic_height_m(x, z)

    def sample_y(self, x: float, z: float) -> float:
        """Return terrain height in world units (1 unit = 100 m) with gentle river channel carving."""
        h_m = self.sample_raw_meters(x, z)
        # Carve major river channels gently so SRTM canopy noise never buries Tamsui/Keelung/Xindian
        for pts, hw in MAJOR_RIVER_CHANNELS:
            for i in range(len(pts) - 1):
                ax, az = pts[i]
                bx, bz = pts[i + 1]
                d = _point_to_seg_dist(x, z, ax, az, bx, bz)
                if d < hw + 1.2:
                    t = max(0.0, min(1.0, (d - hw * 0.6) / (hw * 0.4 + 1.2)))
                    blend = t * t * (3.0 - 2.0 * t)
                    h_m = min(h_m, 2.0 * (1.0 - blend) + h_m * blend)
        return max(0.01, h_m / METERS_PER_UNIT)


def export_dem_grid(
    terrain: TerrainSampler,
    nx: int,
    nz: int,
    x0: float,
    x1: float,
    z0: float,
    z1: float,
) -> dict:
    """Export a compact quantized elevation grid (meters) for offline Web preview bundling."""
    heights: list[int] = []
    for iz in range(nz):
        z = z0 + (iz / (nz - 1)) * (z1 - z0)
        for ix in range(nx):
            x = x0 + (ix / (nx - 1)) * (x1 - x0)
            heights.append(int(round(terrain.sample_y(x, z) * METERS_PER_UNIT)))
    return {
        "nx": nx,
        "nz": nz,
        "bounds": [x0, x1, z0, z1],
        "source": terrain.mode,
        "heights_m": heights,
    }


@dataclass
class ElevatedRailWay:
    pts_xz: list[tuple[float, float]]
    layer: int
    width_m: float
    railway_type: str
    is_bridge: bool


@dataclass
class SkybridgeWay:
    pts_xz: list[tuple[float, float]]
    layer: int
    width_m: float
    covered: bool
    name: str


@dataclass
class FloodwallWay:
    pts_xz: list[tuple[float, float]]
    height_m: float
    width_m: float


def _poly_length_m(pts: list[tuple[float, float]]) -> float:
    tot = 0.0
    for i in range(len(pts) - 1):
        tot += math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1])
    return tot * METERS_PER_UNIT


def load_osm_elevated_rail(osm_dir: pathlib.Path) -> list[ElevatedRailWay]:
    """Load real OSM elevated rail/MRT viaduct ways (excluding underground tunnels)."""
    fp = osm_dir / "taipei_elevated_rail.json"
    if not fp.exists():
        return []
    data = json.loads(fp.read_text(encoding="utf-8"))
    out: list[ElevatedRailWay] = []
    seen: set[int] = set()
    for el in data.get("elements", []):
        if el.get("type") != "way":
            continue
        wid = int(el.get("id", -1))
        if wid >= 0:
            if wid in seen:
                continue
            seen.add(wid)
        tags = el.get("tags") or {}
        if str(tags.get("tunnel", "")).lower() in ("yes", "true", "1"):
            continue
        if str(tags.get("location", "")).lower() == "underground":
            continue
        geom = el.get("geometry")
        if not geom or len(geom) < 2:
            continue
        layer = 1
        raw_l = tags.get("layer")
        if raw_l is not None:
            ml = _NUM_RE.search(str(raw_l))
            if ml:
                layer = int(round(float(ml.group(1))))
        if layer <= 0:
            if str(tags.get("bridge", "")).lower() in ("yes", "viaduct", "true", "1"):
                layer = 1
            else:
                continue
        layer = max(1, min(3, layer))
        rw_type = str(tags.get("railway", "subway")).lower()
        tracks = 1
        raw_t = tags.get("tracks")
        if raw_t is not None:
            mt = _NUM_RE.search(str(raw_t))
            if mt:
                tracks = max(1, min(4, int(round(float(mt.group(1))))))
        width_m = 8.8 if tracks >= 2 else 5.2
        raw_w = tags.get("width")
        if raw_w is not None:
            mw = _NUM_RE.search(str(raw_w))
            if mw:
                wv = float(mw.group(1))
                if 3.0 <= wv <= 24.0:
                    width_m = wv
        pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
        if _poly_length_m(pts) < 12.0:
            continue
        out.append(ElevatedRailWay(pts_xz=pts, layer=layer, width_m=width_m, railway_type=rw_type, is_bridge=True))
    return out


def load_osm_skybridges(osm_dir: pathlib.Path) -> list[SkybridgeWay]:
    """Load real OSM pedestrian overpasses & covered Xinyi skywalk skybridges."""
    fp = osm_dir / "taipei_skybridges.json"
    if not fp.exists():
        return []
    data = json.loads(fp.read_text(encoding="utf-8"))
    out: list[SkybridgeWay] = []
    seen: set[int] = set()
    for el in data.get("elements", []):
        if el.get("type") != "way":
            continue
        wid = int(el.get("id", -1))
        if wid >= 0:
            if wid in seen:
                continue
            seen.add(wid)
        tags = el.get("tags") or {}
        if str(tags.get("tunnel", "")).lower() in ("yes", "building_passage", "true", "1"):
            continue
        if str(tags.get("bridge", "")).lower() in ("boardwalk", "no"):
            continue
        if str(tags.get("location", "")).lower() in ("underground", "roof"):
            continue
        geom = el.get("geometry")
        if not geom or len(geom) < 2:
            continue
        layer = 1
        raw_l = tags.get("layer")
        if raw_l is not None:
            ml = _NUM_RE.search(str(raw_l))
            if ml:
                layer = int(round(float(ml.group(1))))
        if layer <= 0:
            continue
        layer = max(1, min(3, layer))
        pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
        if _poly_length_m(pts) < 8.0:
            continue
        name = str(tags.get("name", ""))
        cov_tag = str(tags.get("covered", "")).lower()
        covered = (
            cov_tag in ("yes", "roof", "arcade")
            or str(tags.get("indoor", "")).lower() == "yes"
            or "roof:shape" in tags
            or ("空橋" in name)
        )
        width_m = 3.8 if covered else 2.8
        raw_w = tags.get("width")
        if raw_w is not None:
            mw = _NUM_RE.search(str(raw_w))
            if mw:
                wv = float(mw.group(1))
                if 1.5 <= wv <= 16.0:
                    width_m = wv
        out.append(SkybridgeWay(pts_xz=pts, layer=layer, width_m=width_m, covered=covered, name=name))
    return out


def load_osm_floodwalls(osm_dir: pathlib.Path) -> list[FloodwallWay]:
    """Load real OSM river floodwalls/levees/embankments (excluding highway ways)."""
    fp = osm_dir / "taipei_floodwalls.json"
    if not fp.exists():
        return []
    data = json.loads(fp.read_text(encoding="utf-8"))
    out: list[FloodwallWay] = []
    seen: set[int] = set()
    for el in data.get("elements", []):
        if el.get("type") != "way":
            continue
        wid = int(el.get("id", -1))
        if wid >= 0:
            if wid in seen:
                continue
            seen.add(wid)
        tags = el.get("tags") or {}
        if "highway" in tags or "railway" in tags:
            continue
        if str(tags.get("layer", "")).startswith("-"):
            continue
        geom = el.get("geometry")
        if not geom or len(geom) < 2:
            continue
        pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
        if _poly_length_m(pts) < 15.0:
            continue
        height_m = 6.0
        raw_h = tags.get("height")
        if raw_h is not None:
            mh = _NUM_RE.search(str(raw_h))
            if mh:
                hv = float(mh.group(1))
                if 2.0 <= hv <= 14.0:
                    height_m = hv
        out.append(FloodwallWay(pts_xz=pts, height_m=height_m, width_m=2.4))
    return out


@dataclass
class TransitNode:
    pos_xz: tuple[float, float]
    kind: str  # "mrt_station" | "mrt_entrance" | "bus_stop" | "bus_station"
    name: str
    has_shelter: bool
    is_elevated: bool
    ref: str = ""
    wheelchair: str = ""
    is_elevator: bool = False
    line_color: str = ""  # "brown" | "red" | "green" | "orange" | "blue" | "yellow" | ""


@dataclass
class UnderpassPortal:
    pos_xz: tuple[float, float]
    dir_xz: tuple[float, float]  # unit direction pointing OUTWARD from tunnel mouth onto sidewalk
    name: str = ""


@dataclass
class BuildingPassageWay:
    pts_xz: list[tuple[float, float]]
    width_m: float
    highway: str
    name: str = ""


# Taipei Metro official line colors for elevated & major interchange stations (when OSM lacks colour/line tags)
_TAIPEI_MRT_STATION_COLORS: dict[str, str] = {
    # Wenhu Line (BR - Brown)
    "動物園": "brown", "木柵": "brown", "萬芳社區": "brown", "萬芳醫院": "brown",
    "辛亥": "brown", "麟光": "brown", "六張犁": "brown", "科技大樓": "brown",
    "大安": "brown", "忠孝復興": "brown", "南京復興": "brown", "中山國中": "brown",
    "松山機場": "brown", "大直": "brown", "劍南路": "brown", "西湖": "brown",
    "港墘": "brown", "文德": "brown", "內湖": "brown", "大湖公園": "brown",
    "葫洲": "brown", "東湖": "brown", "南港軟體園區": "brown", "南港展覽館": "brown",
    # Tamsui-Xinyi Line (R - Red)
    "淡水": "red", "紅樹林": "red", "竹圍": "red", "關渡": "red", "忠義": "red",
    "復興崗": "red", "北投": "red", "新北投": "red", "奇岩": "red", "唭哩岸": "red",
    "石牌": "red", "明德": "red", "芝山": "red", "士林": "red", "劍潭": "red",
    "圓山": "red", "民權西路": "red", "雙連": "red", "中山": "red", "台北車站": "red",
    "臺北車站": "red", "台大醫院": "red", "臺大醫院": "red", "中正紀念堂": "red",
    "東門": "red", "大安森林公園": "red", "信義安和": "red", "台北101/世貿": "red",
    "象山": "red",
    # Songshan-Xindian Line (G - Green)
    "松山": "green", "南京三民": "green", "台北小巨蛋": "green", "松江南京": "green",
    "北門": "green", "西門": "green", "小南門": "green", "古亭": "green",
    "台電大樓": "green", "公館": "green", "萬隆": "green", "景美": "green",
    "大坪林": "green", "七張": "green", "小碧潭": "green", "新店區公所": "green", "新店": "green",
    # Zhonghe-Xinlu Line (O - Orange)
    "南勢角": "orange", "景安": "orange", "永安市場": "orange", "頂溪": "orange",
    "忠孝新生": "orange", "行天宮": "orange", "中山國小": "orange", "大橋頭": "orange",
    "台北橋": "orange", "菜寮": "orange", "三重": "orange", "先嗇宮": "orange",
    "頭前庄": "orange", "新莊": "orange", "輔大": "orange", "丹鳳": "orange",
    "迴龍": "orange", "三重國小": "orange", "三和國中": "orange", "徐匯中學": "orange",
    "三民高中": "orange", "蘆洲": "orange",
    # Bannan Line (BL - Blue)
    "南港": "blue", "昆陽": "blue", "後山埤": "blue", "永春": "blue", "市政府": "blue",
    "國父紀念館": "blue", "忠孝敦化": "blue", "善導寺": "blue", "龍山寺": "blue",
    "江子翠": "blue", "新埔": "blue", "板橋": "blue", "府中": "blue", "亞東醫院": "blue",
    "海山": "blue", "土城": "blue", "永寧": "blue", "頂埔": "blue",
    # Circular Line (Y - Yellow)
    "十四張": "yellow", "秀朗橋": "yellow", "景平": "yellow", "中和": "yellow",
    "橋和": "yellow", "中原": "yellow", "板新": "yellow", "新埔民生": "yellow",
    "幸福": "yellow", "新北產業園區": "yellow",
}


def _infer_mrt_line_color(tags: dict, name: str) -> str:
    col = str(tags.get("colour", "")).lower()
    line = str(tags.get("line", "")).lower()
    for token in (col, line):
        if "brown" in token or "wenhu" in token or "#c48c31" in token or "br" == token:
            return "brown"
        if "red" in token or "tamsui" in token or "xinyi" in token or "#e3002c" in token:
            return "red"
        if "green" in token or "songshan" in token or "xindian" in token or "#008659" in token:
            return "green"
        if "orange" in token or "zhonghe" in token or "xinlu" in token or "#f8b61c" in token:
            return "orange"
        if "blue" in token or "bannan" in token or "#0070bd" in token:
            return "blue"
        if "yellow" in token or "circular" in token or "#ffdb00" in token:
            return "yellow"
    clean = name.replace("捷運", "").replace("站", "").strip()
    if clean in _TAIPEI_MRT_STATION_COLORS:
        return _TAIPEI_MRT_STATION_COLORS[clean]
    for k, v in _TAIPEI_MRT_STATION_COLORS.items():
        if k in clean:
            return v
    return ""


def load_osm_transit(osm_dir: pathlib.Path) -> tuple[list[TransitNode], list[TransitNode], list[TransitNode], list[TransitNode]]:
    """Load deduplicated OSM MRT stations, subway entrances, bus stops, and bus stations."""
    fp = osm_dir / "taipei_transit.json"
    if not fp.exists():
        return [], [], [], []
    data = json.loads(fp.read_text(encoding="utf-8"))
    mrt_stations: list[TransitNode] = []
    mrt_entrances: list[TransitNode] = []
    bus_stops_raw: list[TransitNode] = []
    bus_stations: list[TransitNode] = []
    seen_ids: set[tuple[str, int]] = set()

    for el in data.get("elements", []):
        et = str(el.get("type", ""))
        eid = int(el.get("id", -1))
        if eid >= 0:
            if (et, eid) in seen_ids:
                continue
            seen_ids.add((et, eid))
        tags = el.get("tags") or {}
        if et == "node" and "lat" in el and "lon" in el:
            lat, lon = float(el["lat"]), float(el["lon"])
        elif "center" in el:
            lat, lon = float(el["center"]["lat"]), float(el["center"]["lon"])
        else:
            continue
        px, pz = wgs84_to_world_xz(lat, lon)
        name = str(tags.get("name", ""))
        name_en = str(tags.get("name:en", "")).lower()
        ref = str(tags.get("ref", ""))
        wheelchair = str(tags.get("wheelchair", "")).lower()
        rw = str(tags.get("railway", "")).lower()
        hw = str(tags.get("highway", "")).lower()
        am = str(tags.get("amenity", "")).lower()
        pt = str(tags.get("public_transport", "")).lower()
        has_shelter = str(tags.get("shelter", "")).lower() in ("yes", "true", "1")
        is_elev = (
            str(tags.get("layer", "")).strip() in ("1", "2", "3", "4")
            or str(tags.get("location", "")).lower() in ("overground", "elevated")
            or str(tags.get("station", "")).lower() == "light_rail"
        )
        is_elevator = ("電梯" in name or "elevator" in name_en or hw == "elevator")
        if rw == "station":
            lcol = _infer_mrt_line_color(tags, name)
            mrt_stations.append(TransitNode((px, pz), "mrt_station", name, True, is_elev, ref=ref, wheelchair=wheelchair, is_elevator=is_elevator, line_color=lcol))
        elif rw == "subway_entrance":
            mrt_entrances.append(TransitNode((px, pz), "mrt_entrance", name, True, False, ref=ref, wheelchair=wheelchair, is_elevator=is_elevator, line_color=_infer_mrt_line_color(tags, name)))
        elif am == "bus_station":
            bus_stations.append(TransitNode((px, pz), "bus_station", name, True, False))
        elif hw == "bus_stop" or (pt == "platform" and str(tags.get("bus", "")).lower() == "yes"):
            bus_stops_raw.append(TransitNode((px, pz), "bus_stop", name, has_shelter, False))

    # Propagate nearest MRT station's line_color to entrances within 250 m (2.5 world units)
    if mrt_stations and mrt_entrances:
        for ent in mrt_entrances:
            if ent.line_color:
                continue
            ex, ez = ent.pos_xz
            best_d = 2.50
            best_c = ""
            for st in mrt_stations:
                if not st.line_color:
                    continue
                d = math.hypot(ex - st.pos_xz[0], ez - st.pos_xz[1])
                if d < best_d:
                    best_d = d
                    best_c = st.line_color
            if best_c:
                ent.line_color = best_c

    # Deduplicate overlapping bus stop / platform nodes within 12 m (keep sheltered ones first)
    bus_stops_raw.sort(key=lambda n: (not n.has_shelter, n.name == ""))
    cell = 0.14
    grid: dict[tuple[int, int], list[tuple[float, float]]] = {}
    bus_stops: list[TransitNode] = []
    for n in bus_stops_raw:
        px, pz = n.pos_xz
        gx, gz = int(math.floor(px / cell)), int(math.floor(pz / cell))
        dup = False
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for ox, oz in grid.get((gx + dx, gz + dz), ()):
                    if math.hypot(px - ox, pz - oz) <= 0.12:
                        dup = True
                        break
                if dup:
                    break
            if dup:
                break
        if not dup:
            bus_stops.append(n)
            grid.setdefault((gx, gz), []).append((px, pz))

    return mrt_stations, mrt_entrances, bus_stops, bus_stations


def load_osm_underpasses(
    osm_dir: pathlib.Path,
    mrt_entrances: list[TransitNode] | None = None,
) -> list[UnderpassPortal]:
    """Load real OSM pedestrian underpass portals (人行地下道) from cached JSON files."""
    sources = (
        osm_dir / "taipei_underpasses.json",
        osm_dir / "taipei_skybridges.json",
        osm_dir / "taipei_cycleways.json",
    )
    raw_portals: list[UnderpassPortal] = []
    seen_ways: set[int] = set()
    seen_nodes: set[int] = set()

    for fp in sources:
        if not fp.exists():
            continue
        data = json.loads(fp.read_text(encoding="utf-8"))
        for el in data.get("elements", []):
            et = str(el.get("type", ""))
            eid = int(el.get("id", -1))
            tags = el.get("tags") or {}
            if "railway" in tags:
                continue
            tun = str(tags.get("tunnel", "")).lower()
            if tun == "building_passage":
                continue
            hw = str(tags.get("highway", "")).lower()
            name = str(tags.get("name", ""))
            layer_s = str(tags.get("layer", "")).strip()
            if et == "node" and "lat" in el and "lon" in el:
                if "地下道" in name and (tags.get("entrance") or hw == "steps"):
                    if eid >= 0:
                        if eid in seen_nodes:
                            continue
                        seen_nodes.add(eid)
                    px, pz = wgs84_to_world_xz(float(el["lat"]), float(el["lon"]))
                    raw_portals.append(UnderpassPortal((px, pz), (1.0, 0.0), name))
                continue
            if et != "way":
                continue
            if eid >= 0:
                if eid in seen_ways:
                    continue
                seen_ways.add(eid)
            if any(bad in name for bad in ("防火巷", "二樓", "三四樓", "登山步道", "下凹庭園", "轉乘通道")):
                continue
            is_ped_tun = (
                hw in ("footway", "pedestrian", "steps", "path", "cycleway")
                and (tun in ("yes", "passage") or (layer_s.startswith("-") and hw in ("footway", "pedestrian", "steps")))
            )
            if not is_ped_tun:
                continue
            geom = el.get("geometry")
            if not geom or len(geom) < 2:
                continue
            pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
            length_m = _poly_length_m(pts)
            if length_m < 8.0 or length_m > 220.0:
                continue
            # Emit both tunnel mouths with unit vector pointing OUTWARD from tunnel
            for (px, pz), (qx, qz) in ((pts[0], pts[1]), (pts[-1], pts[-2])):
                dx, dz = px - qx, pz - qz
                dl = math.hypot(dx, dz)
                if dl < 1e-6:
                    continue
                raw_portals.append(UnderpassPortal((px, pz), (dx / dl, dz / dl), name))

    # Deduplicate portals within 18 m (0.18 world units) and skip any within 18 m of an MRT subway_entrance
    cell = 0.22
    grid: dict[tuple[int, int], list[tuple[float, float]]] = {}
    if mrt_entrances:
        for ent in mrt_entrances:
            ex, ez = ent.pos_xz
            grid.setdefault((int(math.floor(ex / cell)), int(math.floor(ez / cell))), []).append((ex, ez))

    out: list[UnderpassPortal] = []
    for p in raw_portals:
        px, pz = p.pos_xz
        gx, gz = int(math.floor(px / cell)), int(math.floor(pz / cell))
        dup = False
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for ox, oz in grid.get((gx + dx, gz + dz), ()):
                    if math.hypot(px - ox, pz - oz) <= 0.18:
                        dup = True
                        break
                if dup:
                    break
            if dup:
                break
        if not dup:
            out.append(p)
            grid.setdefault((gx, gz), []).append((px, pz))
    return out


def load_osm_building_passages(osm_dir: pathlib.Path) -> list[BuildingPassageWay]:
    """Load real non-rail OSM ways tagged tunnel=building_passage for Phase 3a ThroughVoid carving."""
    sources: list[pathlib.Path] = [
        osm_dir / "taipei_underpasses.json",
        osm_dir / "taipei_skybridges.json",
        osm_dir / "taipei_cycleways.json",
        osm_dir / "taipei_roads_major.json",
        *sorted(osm_dir.glob("roads_*.json")),
    ]
    seen_ways: set[int] = set()
    out: list[BuildingPassageWay] = []
    for fp in sources:
        if not fp.exists():
            continue
        data = json.loads(fp.read_text(encoding="utf-8"))
        for el in data.get("elements", []):
            if el.get("type") != "way":
                continue
            tags = el.get("tags") or {}
            if "railway" in tags or str(tags.get("tunnel", "")).lower() != "building_passage":
                continue
            raw_layer = tags.get("layer")
            if raw_layer is not None:
                ml = _NUM_RE.search(str(raw_layer))
                if ml and float(ml.group(1)) < 0.0:
                    continue
            eid = int(el.get("id", -1))
            if eid >= 0:
                if eid in seen_ways:
                    continue
                seen_ways.add(eid)
            geom = el.get("geometry")
            if not geom or len(geom) < 2:
                continue
            pts = [wgs84_to_world_xz(float(g["lat"]), float(g["lon"])) for g in geom]
            length_m = _poly_length_m(pts)
            if length_m < 3.0 or length_m > 180.0:
                continue
            hw = str(tags.get("highway", "")).lower()
            width_m = 5.2 if hw in ("residential", "unclassified", "living_street", "service", "tertiary") else 3.6
            out.append(BuildingPassageWay(pts_xz=pts, width_m=width_m, highway=hw, name=str(tags.get("name", ""))))
    return out


def load_osm_cycleways(osm_dir: pathlib.Path) -> list[RoadWay]:
    """Load surface OSM cycleways & designated riverside bike paths as RoadWay(hw_class=8)."""
    fp = osm_dir / "taipei_cycleways.json"
    if not fp.exists():
        return []
    data = json.loads(fp.read_text(encoding="utf-8"))
    seen_ids: set[int] = set()
    out: list[RoadWay] = []
    for el in data.get("elements", []):
        if el.get("type") != "way":
            continue
        wid = int(el.get("id", -1))
        if wid >= 0:
            if wid in seen_ids:
                continue
            seen_ids.add(wid)
        tags = el.get("tags") or {}
        geom = el.get("geometry")
        if not geom or len(geom) < 2:
            continue
        tn = str(tags.get("tunnel", "")).lower()
        if tn in ("yes", "building_passage", "avalanche_protector", "1", "true"):
            continue
        br = str(tags.get("bridge", "")).lower()
        layer = 0
        raw_layer = tags.get("layer")
        if raw_layer is not None:
            ml = _NUM_RE.search(str(raw_layer))
            if ml:
                layer = int(round(float(ml.group(1))))
        if br in ("yes", "viaduct", "true", "1") or layer > 0 or layer < 0:
            continue
        width_m = 3.8
        raw_w = tags.get("width")
        if raw_w is not None:
            m = _NUM_RE.search(str(raw_w))
            if m:
                width_m = max(3.2, min(4.6, float(m.group(1))))
        pts = [wgs84_to_world_xz(g["lat"], g["lon"]) for g in geom]
        # Distinguish riverside/park asphalt bikeways (flags=0) vs urban brick-red bike lanes (flags=8)
        name_s = str(tags.get("name", ""))
        surf_s = str(tags.get("surface", "")).lower()
        near_rv = False
        for rpts, rhw in MAJOR_RIVER_CHANNELS:
            lim = rhw + 1.8
            for px, pz in pts[:: max(1, len(pts) // 4)]:
                for i in range(len(rpts) - 1):
                    ax, az = rpts[i]
                    bx, bz = rpts[i + 1]
                    dx, dz = bx - ax, bz - az
                    l2 = dx * dx + dz * dz
                    t = 0.0 if l2 < 1e-8 else max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / l2))
                    if math.hypot(px - (ax + t * dx), pz - (az + t * dz)) <= lim:
                        near_rv = True
                        break
                if near_rv:
                    break
            if near_rv:
                break
        is_riverside_path = near_rv or any(k in name_s for k in ("河濱", "基隆河", "淡水河", "新店溪"))
        cw_flags = 0 if is_riverside_path else 8
        out.append(RoadWay(hw_class=8, flags=cw_flags, width_m=width_m, pts_xz=pts, layer=0, is_tunnel=False))
    return out


@dataclass
class CivicPlaceNode:
    kind: str  # "church" | "underground_parking"
    name: str
    pos_xz: tuple[float, float]
    is_entrance: bool = False
    is_multi_storey: bool = False


def load_osm_civic_places(osm_dir: pathlib.Path) -> list[CivicPlaceNode]:
    """Load deduplicated real OSM Taipei underground/multi-storey parkings & Christian churches."""
    raw: list[CivicPlaceNode] = []
    fp = osm_dir / "taipei_civic_places.json"
    files = [fp] if fp.exists() else []
    # Also scan cached district building files for church buildings in case any weren't in taipei_civic_places.json
    for df in sorted(osm_dir.glob("*_full.json")):
        if not df.name.startswith(("taipei_", "new_taipei_")):
            files.append(df)

    for path in files:
        try:
            data = json.loads(path.read_text(encoding="utf-8"))
        except Exception:
            continue
        is_dedicated = (path == fp)
        for el in data.get("elements", []):
            tags = el.get("tags") or {}
            am = str(tags.get("amenity", "")).lower()
            bval = str(tags.get("building", "")).lower()
            rel = str(tags.get("religion", "")).lower()
            kind = ""
            is_ent = False
            is_ms = False
            if am == "parking_entrance":
                kind = "underground_parking"
                is_ent = True
            elif is_dedicated and am == "parking" and str(tags.get("parking", "")).lower() in ("underground", "multi-storey"):
                kind = "underground_parking"
                is_ms = (str(tags.get("parking", "")).lower() == "multi-storey")
            elif (rel == "christian" and am == "place_of_worship") or bval in ("church", "cathedral", "chapel"):
                kind = "church"
            if not kind:
                continue
            lat = el.get("lat")
            lon = el.get("lon")
            if lat is None or lon is None:
                c = el.get("center")
                if c:
                    lat, lon = c.get("lat"), c.get("lon")
                elif el.get("geometry"):
                    g = el["geometry"]
                    lat = sum(pt["lat"] for pt in g) / len(g)
                    lon = sum(pt["lon"] for pt in g) / len(g)
            if lat is None or lon is None:
                continue
            wx, wz = wgs84_to_world_xz(float(lat), float(lon))
            name = str(tags.get("name") or tags.get("name:zh") or tags.get("name:en") or "").strip()
            raw.append(CivicPlaceNode(kind=kind, name=name, pos_xz=(wx, wz), is_entrance=is_ent, is_multi_storey=is_ms))

    # Prefer named entries and parking_entrance nodes when deduplicating within 25 m (0.25 world units)
    raw.sort(key=lambda n: (0 if n.is_entrance else 1, 0 if n.name else 1))
    cell = 0.25
    grids: dict[str, dict[tuple[int, int], list[tuple[float, float]]]] = {
        "church": {},
        "underground_parking": {},
    }
    out: list[CivicPlaceNode] = []
    for node in raw:
        px, pz = node.pos_xz
        g = grids[node.kind]
        gx, gz = int(math.floor(px / cell)), int(math.floor(pz / cell))
        dup = False
        for dz in (-1, 0, 1):
            for dx in (-1, 0, 1):
                for ox, oz in g.get((gx + dx, gz + dz), ()):
                    if (px - ox) ** 2 + (pz - oz) ** 2 <= cell * cell:
                        dup = True
                        break
                if dup:
                    break
            if dup:
                break
        if not dup:
            g.setdefault((gx, gz), []).append((px, pz))
            out.append(node)
    return out
