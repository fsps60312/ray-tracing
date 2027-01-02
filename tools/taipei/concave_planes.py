"""Single source of truth for concave building edge canonicalization, attachment planes,
and Phase 2/3/4 concave modifier synthesis (Colonnade2F, SkybridgeDoor, ThroughVoid,
BalconyGrid, and Arcade1F).

Why: Shares exact edge-index parity with C++ clean_poly_xz(min_edge=0.004f), enforces
     budget-strategist Balanced caps city-wide in one place (<= 1.0 MB raw CONC), and
     exposes the 3 concave prop attachment planes (-depth inner wall, 0 outer line,
     [-depth, 0] covered floor) plus SkybridgeDoor dock anchors so build_city.py,
     elevated_structures.py, and street_detail.py share exact edge geometry.
Depends on: tools.taipei.geometry (signed_area_2d, point_in_poly_2d),
            tools.taipei.loaders (BuildingFootprint, BuildingPassageWay, RoadWay, SkybridgeWay).
Used by: tools/taipei/build_city.py, tools/taipei/elevated_structures.py, tools/taipei/street_detail.py.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import math
from typing import Callable

from tools.taipei.geometry import point_in_poly_2d, signed_area_2d
from tools.taipei.loaders import BuildingFootprint, BuildingPassageWay, RoadWay, SkybridgeWay

VALID_RECESS_KINDS = frozenset({"arcade1f", "colonnade2f", "balcony", "parking", "skybridge", "passage"})
MAX_RECESSES_PER_EDGE = 4

# Budget-strategist locked Balanced caps (CONC raw <= 1,000 KB; Web concave <= 65k tris @ 1.6*q/1.2*q).
MAX_PASSAGE_VOIDS = 88
MAX_BALCONY_BLDGS = 8000
MAX_BALCONY_EDGES = 12000
MAX_DORM_WIND_VOIDS = 600
MAX_ARCADE_BLDGS = 6000
MAX_ARCADE_EDGES = 8500

_XY_MALL_KEYWORDS = (
    "新光三越",
    "微風",
    "寶麗",
    "BELLAVITA",
    "ATT",
    "誠品",
    "統一時代",
    "遠百",
    "101",
    "世界貿易",
    "置地",
)

_DORM_KEYWORDS = ("宿舍", "男宿", "女宿", "學舍", "學生會館")
_NO_ARCADE_CIVIC = frozenset({"church", "school", "police", "fire_station", "parking"})

DockKey = tuple[int, int, int, int]


def _det_hash(a: int, b: int, c: int = 0) -> int:
    x = ((a * 73856093) ^ (b * 19349663) ^ (c * 83492791)) & 0xFFFFFFFF
    x = ((x ^ (x >> 16)) * 0x45D9F3B) & 0xFFFFFFFF
    return (x ^ (x >> 16)) & 0xFFFFFFFF


def canonicalize_building_poly_xz(
    raw_pts: list[tuple[float, float]],
    min_edge: float = 0.0045,
) -> list[tuple[float, float]]:
    """Round to .3f, filter consecutive edges < min_edge (> C++ 0.004f), and force CCW winding.

    Why: Guarantees emitted .scene polygon vertex indices match C++ clean_poly_xz() 1:1 so
         recess/void edge_index tokens never shift after text serialization/parsing.
    """
    if len(raw_pts) < 3:
        return []
    out: list[tuple[float, float]] = []
    for px, pz in raw_pts:
        rp = (round(px, 3), round(pz, 3))
        if not out or math.hypot(rp[0] - out[-1][0], rp[1] - out[-1][1]) >= min_edge:
            out.append(rp)
    while len(out) >= 2 and math.hypot(out[0][0] - out[-1][0], out[0][1] - out[-1][1]) < min_edge:
        out.pop()
    if len(out) < 3:
        return []
    if signed_area_2d(out) > 0.0:
        out.reverse()
    return out


def building_dock_key(b: BuildingFootprint, canon_pts: list[tuple[float, float]]) -> DockKey:
    """Stable cross-stage key matching all_osm_blds (main) with filtered district workers."""
    return (
        int(b.osm_id),
        int(round(b.center_xz[0] * 100.0)),
        int(round(b.center_xz[1] * 100.0)),
        len(canon_pts),
    )


@dataclass(frozen=True)
class ConcaveRecessSpec:
    kind: str
    edge_index: int
    u0_frac: float
    u1_frac: float
    y0_rel: float
    y1_rel: float
    depth: float
    flags: int = 0

    def to_scene_token(self) -> str:
        if self.kind not in VALID_RECESS_KINDS:
            raise ValueError(f"Unknown recess kind: {self.kind!r}")
        if not (0.0 <= self.u0_frac < self.u1_frac <= 1.0):
            raise ValueError(f"Invalid recess u range: [{self.u0_frac}, {self.u1_frac}]")
        if self.y1_rel <= self.y0_rel + 0.005:
            raise ValueError(f"Invalid recess y range: [{self.y0_rel}, {self.y1_rel}]")
        if self.depth <= 0.002:
            raise ValueError(f"Invalid recess depth: {self.depth}")
        return (
            f"recess {self.kind} {self.edge_index} "
            f"{self.u0_frac:.4f} {self.u1_frac:.4f} "
            f"{self.y0_rel:.4f} {self.y1_rel:.4f} "
            f"{self.depth:.4f} {self.flags}"
        )


@dataclass(frozen=True)
class ConcaveVoidSpec:
    edge_a: int
    u0_a: float
    u1_a: float
    edge_b: int
    u0_b: float
    u1_b: float
    y0_rel: float
    y1_rel: float
    flags: int = 0  # bit0 = guardrail

    def to_scene_token(self) -> str:
        if self.edge_a == self.edge_b or self.edge_a < 0 or self.edge_b < 0:
            raise ValueError(f"Invalid void edges: {self.edge_a}, {self.edge_b}")
        if not (0.0 <= self.u0_a < self.u1_a <= 1.0 and 0.0 <= self.u0_b < self.u1_b <= 1.0):
            raise ValueError("Invalid void u range")
        if self.y1_rel <= self.y0_rel + 0.005:
            raise ValueError(f"Invalid void y range: [{self.y0_rel}, {self.y1_rel}]")
        return (
            f"void {self.edge_a} {self.u0_a:.4f} {self.u1_a:.4f} "
            f"{self.edge_b} {self.u0_b:.4f} {self.u1_b:.4f} "
            f"{self.y0_rel:.4f} {self.y1_rel:.4f} {self.flags}"
        )


@dataclass(frozen=True)
class ConcaveAttachmentPlane:
    """Explicit 3-plane attachment frame along one recessed CCW building edge (docs/CONCAVE_BUILDINGS.md §4)."""

    p0: tuple[float, float]
    p1: tuple[float, float]
    u_hat: tuple[float, float]
    in_n: tuple[float, float]
    out_n: tuple[float, float]
    span_w: float
    y0_world: float
    y1_world: float
    depth: float

    def _point_at(self, t_frac: float, out_offset: float) -> tuple[float, float]:
        t = max(0.0, min(1.0, t_frac))
        bx = self.p0[0] + (self.p1[0] - self.p0[0]) * t
        bz = self.p0[1] + (self.p1[1] - self.p0[1]) * t
        return (bx + self.out_n[0] * out_offset, bz + self.out_n[1] * out_offset)

    def point_on_inner_wall(self, t_frac: float, extra_out: float = 0.004) -> tuple[float, float]:
        """Plane 1 (-depth): storefront glazing, doors, interior signage, ATMs."""
        return self._point_at(t_frac, -self.depth + extra_out)

    def point_on_outer_line(self, t_frac: float, extra_out: float = 0.004) -> tuple[float, float]:
        """Plane 2 (0): hanging arcade fascias, vertical blades, green doorplates."""
        return self._point_at(t_frac, extra_out)

    def point_on_covered_floor(self, t_frac: float, depth_frac: float = 0.5) -> tuple[float, float]:
        """Plane 3 ([-depth, 0]): parked scooters, potted plants, directory boards under soffit."""
        df = max(0.0, min(1.0, depth_frac))
        return self._point_at(t_frac, -self.depth * df)

    def skybridge_dock_anchor(self, inset: float = 0.006) -> tuple[float, float]:
        """Plane 4: midpoint tucked `inset` inside outer wall for flush Skybridge deck docking."""
        return self._point_at(0.5, -inset)

    def nearest_bay_center_t(self, t_hint: float) -> float:
        """Snap `t_hint` to the center of the nearest inter-column arcade bay (matching C++ col_n spacing)."""
        col_n = max(2, int(round(self.span_w / 0.050)) + 1)
        bays = max(1, col_n - 1)
        bi = min(bays - 1, max(0, int(math.floor(max(0.0, min(0.9999, t_hint)) * bays))))
        return (bi + 0.5) / bays

    def nearest_bay_index(self, t_hint: float) -> int:
        col_n = max(2, int(round(self.span_w / 0.050)) + 1)
        bays = max(1, col_n - 1)
        return min(bays - 1, max(0, int(math.floor(max(0.0, min(0.9999, t_hint)) * bays))))

    def nearest_column_t(self, t_hint: float) -> float:
        """Snap `t_hint` to the nearest perimeter arcade column center (matching C++ col_n spacing)."""
        col_n = max(2, int(round(self.span_w / 0.050)) + 1)
        ci = min(col_n - 1, max(0, int(round(max(0.0, min(1.0, t_hint)) * (col_n - 1)))))
        return ci / float(col_n - 1)


def compute_attachment_plane(
    canon_pts: list[tuple[float, float]],
    recess: ConcaveRecessSpec,
    y_base: float,
) -> ConcaveAttachmentPlane | None:
    n = len(canon_pts)
    if recess.edge_index < 0 or recess.edge_index >= n:
        return None
    a = canon_pts[recess.edge_index]
    c = canon_pts[(recess.edge_index + 1) % n]
    ex = c[0] - a[0]
    ez = c[1] - a[1]
    elen = math.hypot(ex, ez)
    if elen < 1e-4:
        return None
    u_hat = (ex / elen, ez / elen)
    # In +Y-up XZ, CCW outer ring (signed_area < 0) has inward normal (ez/elen, -ex/elen).
    in_n = (ez / elen, -ex / elen)
    out_n = (-ez / elen, ex / elen)
    p0 = (a[0] + ex * recess.u0_frac, a[1] + ez * recess.u0_frac)
    p1 = (a[0] + ex * recess.u1_frac, a[1] + ez * recess.u1_frac)
    return ConcaveAttachmentPlane(
        p0=p0,
        p1=p1,
        u_hat=u_hat,
        in_n=in_n,
        out_n=out_n,
        span_w=elen * (recess.u1_frac - recess.u0_frac),
        y0_world=y_base + recess.y0_rel,
        y1_world=y_base + recess.y1_rel,
        depth=recess.depth,
    )


@dataclass(frozen=True)
class SkybridgeDock:
    sb_idx: int
    end_idx: int
    building_key: DockKey
    edge_index: int
    u_center: float
    half_u: float
    deck_off: float
    width_w: float
    dock_xz: tuple[float, float]
    wall_xz: tuple[float, float]
    out_n: tuple[float, float]
    covered: bool
    layer: int


@dataclass
class BuildingConcavePlan:
    recesses: list[ConcaveRecessSpec] = field(default_factory=list)
    voids: list[ConcaveVoidSpec] = field(default_factory=list)
    arcade_planes: dict[int, ConcaveAttachmentPlane] = field(default_factory=dict)
    balcony_edges: set[int] = field(default_factory=set)
    n_verts: int = 0


def skybridge_deck_off(layer: int) -> float:
    return 0.054 if layer <= 1 else 0.092


def is_skybridge_host_building(b: BuildingFootprint, min_h_m: float) -> bool:
    if b.osm_building_tag.lower() == "roof":
        return False
    if b.min_height_m > 0.5:
        return False
    if b.height_m < min_h_m:
        return False
    return abs(signed_area_2d(b.poly_xz)) >= 0.04


def is_xinyi_major_mall(b: BuildingFootprint) -> bool:
    cx, cz = b.center_xz
    if not (46.5 <= cx <= 52.5 and 7.5 <= cz <= 16.0):
        return False
    if b.osm_building_tag.lower() == "roof" or b.min_height_m > 0.5:
        return False
    if b.height_m < 16.0:
        return False
    if abs(signed_area_2d(b.poly_xz)) < 0.12:
        return False
    tag = b.osm_building_tag.lower()
    if b.kind == "commercial" or tag in ("retail", "mall", "commercial", "department_store"):
        return True
    name = b.name or ""
    return any(kw in name for kw in _XY_MALL_KEYWORDS)


def is_dorm_or_univ_building(b: BuildingFootprint) -> bool:
    if b.osm_building_tag.lower() == "roof" or b.min_height_m > 0.5:
        return False
    tag = b.osm_building_tag.lower()
    if tag in ("dormitory", "university"):
        return True
    name = b.name or ""
    return any(kw in name for kw in _DORM_KEYWORDS)


def match_skybridge_docks(
    skybridges: list[SkybridgeWay],
    buildings: list[BuildingFootprint],
    max_dist: float = 0.065,
) -> tuple[dict[tuple[int, int], SkybridgeDock], dict[DockKey, list[SkybridgeDock]]]:
    """Match free skybridge endpoints to valid host building edges via O(k) spatial hashes."""
    if not skybridges or not buildings:
        return {}, {}

    sb_cell = 0.10
    sb_vgrid: dict[tuple[int, int], list[tuple[int, float, float]]] = {}
    for sb_idx, sb in enumerate(skybridges):
        for vx, vz in sb.pts_xz:
            key = (int(math.floor(vx / sb_cell)), int(math.floor(vz / sb_cell)))
            sb_vgrid.setdefault(key, []).append((sb_idx, vx, vz))

    def _is_sb_joined(sb_idx: int, px: float, pz: float) -> bool:
        gx, gz = int(math.floor(px / sb_cell)), int(math.floor(pz / sb_cell))
        for dz_i in (-1, 0, 1):
            for dx_i in (-1, 0, 1):
                for osid, ovx, ovz in sb_vgrid.get((gx + dx_i, gz + dz_i), ()):
                    if osid != sb_idx and math.hypot(px - ovx, pz - ovz) <= 0.06:
                        return True
        return False

    EdgeEnt = tuple[DockKey, float, int, float, float, float, float, float, float, float]
    edge_grid: dict[tuple[int, int], list[EdgeEnt]] = {}
    for b in buildings:
        if not is_skybridge_host_building(b, min_h_m=9.0):
            continue
        canon = canonicalize_building_poly_xz(b.poly_xz)
        n = len(canon)
        if n < 3:
            continue
        bkey = building_dock_key(b, canon)
        for ei in range(n):
            ax, az = canon[ei]
            bx, bz = canon[(ei + 1) % n]
            ex, ez = bx - ax, bz - az
            elen = math.hypot(ex, ez)
            if elen < 0.045:
                continue
            out_nx, out_nz = -ez / elen, ex / elen
            ent: EdgeEnt = (bkey, b.height_m, ei, ax, az, bx, bz, elen, out_nx, out_nz)
            x0, x1 = min(ax, bx) - max_dist, max(ax, bx) + max_dist
            z0, z1 = min(az, bz) - max_dist, max(az, bz) + max_dist
            for gz in range(int(math.floor(z0)), int(math.floor(z1)) + 1):
                for gx in range(int(math.floor(x0)), int(math.floor(x1)) + 1):
                    edge_grid.setdefault((gx, gz), []).append(ent)

    by_sb_end: dict[tuple[int, int], SkybridgeDock] = {}
    by_bldg: dict[DockKey, list[SkybridgeDock]] = {}
    for sb_idx, sb in enumerate(skybridges):
        if len(sb.pts_xz) < 2:
            continue
        deck_off = skybridge_deck_off(sb.layer)
        min_h_m = deck_off * 100.0 + 3.6
        width_w = max(0.038 if sb.covered else 0.028, sb.width_m / 100.0)
        for end_idx, (ep, nbr) in enumerate(((sb.pts_xz[0], sb.pts_xz[1]), (sb.pts_xz[-1], sb.pts_xz[-2]))):
            px, pz = ep
            if _is_sb_joined(sb_idx, px, pz):
                continue
            dx_in, dz_in = px - nbr[0], pz - nbr[1]
            in_len = math.hypot(dx_in, dz_in)
            if in_len < 1e-5:
                continue
            dir_x, dir_z = dx_in / in_len, dz_in / in_len
            best_d = max_dist + 1e-6
            best_dock: SkybridgeDock | None = None
            for ent in edge_grid.get((int(math.floor(px)), int(math.floor(pz))), ()):
                bkey, bh_m, ei, ax, az, bx, bz, elen, out_nx, out_nz = ent
                if bh_m < min_h_m:
                    continue
                ex, ez = bx - ax, bz - az
                t = max(0.0, min(1.0, ((px - ax) * ex + (pz - az) * ez) / (elen * elen)))
                wx = ax + ex * t
                wz = az + ez * t
                d = math.hypot(px - wx, pz - wz)
                if d >= best_d or d > max_dist:
                    continue
                align = abs(dir_x * out_nx + dir_z * out_nz)
                into_wall = dir_x * (-out_nx) + dir_z * (-out_nz)
                if d > 0.015 and (align < 0.35 or into_wall < 0.15):
                    continue
                half_u = max(0.02, min(0.45, (width_w * 0.5 + 0.008) / elen))
                u_c = max(half_u + 0.01, min(1.0 - half_u - 0.01, t))
                if u_c - half_u < 0.0 or u_c + half_u > 1.0:
                    continue
                wx = ax + ex * u_c
                wz = az + ez * u_c
                dock_xz = (wx - out_nx * 0.008, wz - out_nz * 0.008)
                best_d = d
                best_dock = SkybridgeDock(
                    sb_idx=sb_idx,
                    end_idx=end_idx,
                    building_key=bkey,
                    edge_index=ei,
                    u_center=u_c,
                    half_u=half_u,
                    deck_off=deck_off,
                    width_w=width_w,
                    dock_xz=dock_xz,
                    wall_xz=(wx, wz),
                    out_n=(out_nx, out_nz),
                    covered=sb.covered,
                    layer=sb.layer,
                )
            if best_dock is not None:
                by_sb_end[(sb_idx, end_idx)] = best_dock
                by_bldg.setdefault(best_dock.building_key, []).append(best_dock)
    return by_sb_end, by_bldg


def _seg_intersect_2d(
    p0: tuple[float, float],
    p1: tuple[float, float],
    q0: tuple[float, float],
    q1: tuple[float, float],
) -> tuple[float, float] | None:
    """Return (s, t) in [0, 1]x[0, 1] where p0+s*(p1-p0) == q0+t*(q1-q0), else None."""
    rx, rz = p1[0] - p0[0], p1[1] - p0[1]
    sx, sz = q1[0] - q0[0], q1[1] - q0[1]
    denom = rx * sz - rz * sx
    if abs(denom) < 1e-10:
        return None
    qpx, qpz = q0[0] - p0[0], q0[1] - p0[1]
    s = (qpx * sz - qpz * sx) / denom
    t = (qpx * rz - qpz * rx) / denom
    if 0.0 <= s <= 1.0 and 0.0 <= t <= 1.0:
        return (s, t)
    return None


def match_building_passages(
    passages: list[BuildingPassageWay],
    buildings: list[BuildingFootprint],
) -> dict[DockKey, list[tuple[int, float, float, int, float, float]]]:
    """Phase 3a: Intersect real OSM tunnel=building_passage ways with host buildings for ThroughVoid carving."""
    if not passages or not buildings:
        return {}

    # Spatial grid of passage bounding boxes (cell=1.0)
    p_grid: dict[tuple[int, int], list[int]] = {}
    ext_passages: list[tuple[list[tuple[float, float]], float]] = []
    for pi, pw in enumerate(passages):
        pts = list(pw.pts_xz)
        # Extend first/last segments by 3 m so wall-snapped OSM endpoints cross outer building edges cleanly.
        if len(pts) >= 2:
            d0x, d0z = pts[0][0] - pts[1][0], pts[0][1] - pts[1][1]
            l0 = math.hypot(d0x, d0z)
            if l0 > 1e-5:
                pts[0] = (pts[0][0] + d0x / l0 * 0.03, pts[0][1] + d0z / l0 * 0.03)
            d1x, d1z = pts[-1][0] - pts[-2][0], pts[-1][1] - pts[-2][1]
            l1 = math.hypot(d1x, d1z)
            if l1 > 1e-5:
                pts[-1] = (pts[-1][0] + d1x / l1 * 0.03, pts[-1][1] + d1z / l1 * 0.03)
        ext_passages.append((pts, pw.width_m / 100.0))
        xs = [q[0] for q in pts]
        zs = [q[1] for q in pts]
        for gz in range(int(math.floor(min(zs))), int(math.floor(max(zs))) + 1):
            for gx in range(int(math.floor(min(xs))), int(math.floor(max(xs))) + 1):
                p_grid.setdefault((gx, gz), []).append(pi)

    out: dict[DockKey, list[tuple[int, float, float, int, float, float]]] = {}
    total_matched = 0
    for b in buildings:
        if total_matched >= MAX_PASSAGE_VOIDS:
            break
        if b.osm_building_tag.lower() == "roof" or b.min_height_m > 0.5 or b.height_m < 7.5:
            continue
        canon = canonicalize_building_poly_xz(b.poly_xz)
        n = len(canon)
        if n < 3 or abs(signed_area_2d(canon)) < 0.03:
            continue
        xs = [q[0] for q in canon]
        zs = [q[1] for q in canon]
        cand_ps: set[int] = set()
        for gz in range(int(math.floor(min(zs))), int(math.floor(max(zs))) + 1):
            for gx in range(int(math.floor(min(xs))), int(math.floor(max(xs))) + 1):
                for pi in p_grid.get((gx, gz), ()):
                    cand_ps.add(pi)
        if not cand_ps:
            continue

        bkey = building_dock_key(b, canon)
        for pi in sorted(cand_ps):
            if total_matched >= MAX_PASSAGE_VOIDS:
                break
            ppts, w_world = ext_passages[pi]
            hits: list[tuple[float, int, float, float]] = []  # (cum_s, edge_idx, t_edge, elen)
            s_acc = 0.0
            for si in range(len(ppts) - 1):
                pa, pb = ppts[si], ppts[si + 1]
                slen = math.hypot(pb[0] - pa[0], pb[1] - pa[1])
                if slen < 1e-5:
                    continue
                for ei in range(n):
                    qa, qb = canon[ei], canon[(ei + 1) % n]
                    elen = math.hypot(qb[0] - qa[0], qb[1] - qa[1])
                    if elen < 0.045:
                        continue
                    res = _seg_intersect_2d(pa, pb, qa, qb)
                    if res is not None:
                        hits.append((s_acc + res[0] * slen, ei, res[1], elen))
                s_acc += slen
            if len(hits) < 2:
                continue
            hits.sort(key=lambda h: h[0])
            # Pick first pair of distinct edges crossed by the passage whose chord passes INSIDE the footprint
            chosen_pair = None
            for idx_a in range(len(hits)):
                h0 = hits[idx_a]
                ea0, ta0 = h0[1], h0[2]
                qa0, qb0 = canon[ea0], canon[(ea0 + 1) % n]
                x0 = qa0[0] + (qb0[0] - qa0[0]) * ta0
                z0 = qa0[1] + (qb0[1] - qa0[1]) * ta0
                for idx_b in range(idx_a + 1, len(hits)):
                    h1 = hits[idx_b]
                    if h1[1] == ea0 or (h1[0] - h0[0]) < 0.04:
                        continue
                    ea1, ta1 = h1[1], h1[2]
                    qa1, qb1 = canon[ea1], canon[(ea1 + 1) % n]
                    x1 = qa1[0] + (qb1[0] - qa1[0]) * ta1
                    z1 = qa1[1] + (qb1[1] - qa1[1]) * ta1
                    if point_in_poly_2d(0.5 * (x0 + x1), 0.5 * (z0 + z1), canon):
                        chosen_pair = (h0, h1)
                        break
                if chosen_pair is not None:
                    break
            if chosen_pair is None:
                continue
            h0, h1 = chosen_pair
            _, ea, ta, ela = h0
            _, eb, tb, elb = h1
            ha = max(0.04, min(0.38, (w_world * 0.5) / ela))
            hb = max(0.04, min(0.38, (w_world * 0.5) / elb))
            u0a = max(0.04, min(0.92, ta - ha))
            u1a = min(0.96, max(u0a + 0.04, ta + ha))
            u0b = max(0.04, min(0.92, tb - hb))
            u1b = min(0.96, max(u0b + 0.04, tb + hb))
            if u1a > u0a + 0.02 and u1b > u0b + 0.02:
                out.setdefault(bkey, []).append((ea, u0a, u1a, eb, u0b, u1b))
                total_matched += 1
                break
    return out


def synthesize_phase2_recesses(
    b: BuildingFootprint,
    canon_pts: list[tuple[float, float]],
    ground_y: float,
    y_base: float,
    y_top: float,
    docks_for_b: list[SkybridgeDock],
) -> list[ConcaveRecessSpec]:
    """Emit Phase 2 SkybridgeDoor + flanking/Xinyi Colonnade2F specs in y_base-relative coords."""
    n = len(canon_pts)
    if n < 3:
        return []
    bh = y_top - y_base
    ground_rel = ground_y - y_base  # +0.16 for standard buildings seated 16 m below DEM
    area = abs(signed_area_2d(canon_pts))
    is_mall = is_xinyi_major_mall(b)
    recesses: list[ConcaveRecessSpec] = []
    used_edges: set[int] = set()

    docks_by_edge: dict[int, list[SkybridgeDock]] = {}
    for dk in docks_for_b:
        if 0 <= dk.edge_index < n:
            docks_by_edge.setdefault(dk.edge_index, []).append(dk)

    for ei, edocks in sorted(docks_by_edge.items()):
        a = canon_pts[ei]
        c = canon_pts[(ei + 1) % n]
        elen = math.hypot(c[0] - a[0], c[1] - a[1])
        if elen < 0.045:
            continue
        used_edges.add(ei)
        merged: list[tuple[float, float, float, int]] = []
        for dk in sorted(edocks, key=lambda d: (d.layer, d.u_center - d.half_u)):
            u0 = max(0.04, dk.u_center - dk.half_u)
            u1 = min(0.96, dk.u_center + dk.half_u)
            if u1 <= u0 + 1e-3:
                continue
            if merged and merged[-1][3] == dk.layer and u0 <= merged[-1][1] + 0.02:
                pu0, pu1, poff, ply = merged[-1]
                merged[-1] = (pu0, max(pu1, u1), poff, ply)
            else:
                merged.append((u0, u1, dk.deck_off, dk.layer))

        edge_count = 0
        if (
            len(merged) == 1
            and merged[0][3] <= 1
            and area >= 0.10
            and elen >= 0.14
            and (
                is_mall
                or b.kind == "commercial"
                or b.osm_building_tag.lower() in ("retail", "mall", "commercial", "department_store", "train_station")
            )
        ):
            u_d0, u_d1, poff, _ = merged[0]
            y0_r = ground_rel + poff - 0.002
            y1_r = y0_r + 0.038
            if y0_r >= 0.002 and y1_r <= bh - 0.012:
                recesses.append(ConcaveRecessSpec("skybridge", ei, u_d0, u_d1, y0_r, y1_r, 0.036, flags=0))
                edge_count += 1
                if (u_d0 - 0.06) * elen >= 0.05 and edge_count < MAX_RECESSES_PER_EDGE:
                    recesses.append(ConcaveRecessSpec("colonnade2f", ei, 0.06, u_d0, y0_r, y1_r, 0.034, flags=2))
                    edge_count += 1
                if (0.94 - u_d1) * elen >= 0.05 and edge_count < MAX_RECESSES_PER_EDGE:
                    recesses.append(ConcaveRecessSpec("colonnade2f", ei, u_d1, 0.94, y0_r, y1_r, 0.034, flags=2))
                    edge_count += 1
            continue

        for u0, u1, poff, _ in merged:
            if edge_count >= MAX_RECESSES_PER_EDGE:
                break
            y0_r = ground_rel + poff - 0.002
            y1_r = y0_r + 0.034
            if y0_r >= 0.002 and y1_r <= bh - 0.012:
                recesses.append(ConcaveRecessSpec("skybridge", ei, u0, u1, y0_r, y1_r, 0.032, flags=0))
                edge_count += 1

    if is_mall:
        y0_c = ground_rel + 0.052
        y1_c = ground_rel + 0.092
        if y0_c >= 0.002 and y1_c <= bh - 0.012:
            cands: list[tuple[float, int]] = []
            for ei in range(n):
                if ei in used_edges:
                    continue
                a = canon_pts[ei]
                c = canon_pts[(ei + 1) % n]
                elen = math.hypot(c[0] - a[0], c[1] - a[1])
                if elen >= 0.20:
                    cands.append((elen, ei))
            cands.sort(key=lambda t: -t[0])
            for _, ei in cands[:2]:
                recesses.append(ConcaveRecessSpec("colonnade2f", ei, 0.08, 0.92, y0_c, y1_c, 0.034, flags=2))

    return recesses


def _build_arterial_road_grid(
    roads: list[RoadWay],
    cell: float = 0.60,
) -> dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]]:
    """Spatial hash of surface hw_class >= 2 road segments for Phase 4 Arcade1F edge matching."""
    grid: dict[tuple[int, int], list[tuple[float, float, float, float, float, float]]] = {}
    for rw in roads:
        if rw.is_tunnel or rw.layer > 0 or rw.hw_class < 2 or len(rw.pts_xz) < 2:
            continue
        hw_r = max(0.035, rw.width_m / 200.0)
        pts = rw.pts_xz
        for i in range(len(pts) - 1):
            ax, az = pts[i]
            bx, bz = pts[i + 1]
            dx, dz = bx - ax, bz - az
            l2 = dx * dx + dz * dz
            if l2 < 1e-8:
                continue
            ent = (ax, az, dx, dz, 1.0 / l2, hw_r)
            pad = hw_r + 0.22
            x0, x1 = min(ax, bx) - pad, max(ax, bx) + pad
            z0, z1 = min(az, bz) - pad, max(az, bz) + pad
            for gz in range(int(math.floor(z0 / cell)), int(math.floor(z1 / cell)) + 1):
                for gx in range(int(math.floor(x0 / cell)), int(math.floor(x1 / cell)) + 1):
                    grid.setdefault((gx, gz), []).append(ent)
    return grid


def _find_dorm_wind_void(
    canon_pts: list[tuple[float, float]],
    used_edges: set[int],
    ground_rel: float,
    bh: float,
    height_m: float,
) -> ConcaveVoidSpec | None:
    """Phase 3c: Pick opposite parallel walls for a mid-tower ventilation wind-hole (flags=1 guardrail)."""
    n = len(canon_pts)
    if n < 4 or height_m < 16.0:
        return None
    h_world = height_m * 0.01
    y0_r = ground_rel + max(0.065, h_world * 0.50)
    y1_r = y0_r + 0.040
    if y1_r > bh - 0.020:
        return None

    edges: list[tuple[int, float, float, float, float, float, float]] = []
    for ei in range(n):
        if ei in used_edges:
            continue
        ax, az = canon_pts[ei]
        bx, bz = canon_pts[(ei + 1) % n]
        ex, ez = bx - ax, bz - az
        elen = math.hypot(ex, ez)
        if elen < 0.14:
            continue
        nx, nz = -ez / elen, ex / elen
        edges.append((ei, 0.5 * (ax + bx), 0.5 * (az + bz), nx, nz, elen, 0.0))

    best_score = -1.0
    best_pair: tuple[int, int] | None = None
    for i in range(len(edges)):
        eia, mxa, mza, nxa, nza, la, _ = edges[i]
        for j in range(i + 1, len(edges)):
            eib, mxb, mzb, nxb, nzb, lb, _ = edges[j]
            if nxa * nxb + nza * nzb > -0.88:
                continue
            dx_m, dz_m = mxb - mxa, mzb - mza
            dist = math.hypot(dx_m, dz_m)
            if not (0.07 <= dist <= 0.30):
                continue
            # Require edge_b to lie genuinely inward behind edge_a and laterally aligned (reject stepped wings).
            inward_proj = dx_m * (-nxa) + dz_m * (-nza)
            if inward_proj < 0.06:
                continue
            lat_off = abs(dx_m * (-nza) + dz_m * nxa)
            if lat_off > 0.35 * min(la, lb):
                continue
            # Ensure midpoint between opposite edges lies inside the footprint (rejects U-wings across air).
            if not point_in_poly_2d(0.5 * (mxa + mxb), 0.5 * (mza + mzb), canon_pts):
                continue
            score = min(la, lb) / max(dist, 0.05)
            if score > best_score:
                best_score = score
                best_pair = (eia, eib)
    if best_pair is None:
        return None
    ea, eb = best_pair
    return ConcaveVoidSpec(ea, 0.30, 0.70, eb, 0.30, 0.70, y0_r, y1_r, flags=1)


def compute_city_concave_map(
    buildings: list[BuildingFootprint],
    roads: list[RoadWay],
    docks_by_bldg: dict[DockKey, list[SkybridgeDock]],
    passages_by_bldg: dict[DockKey, list[tuple[int, float, float, int, float, float]]],
    sample_ground_y: Callable[[float, float], float],
) -> tuple[dict[DockKey, BuildingConcavePlan], dict[int, BuildingConcavePlan], dict[str, int]]:
    """Compute all Phase 2 + 3 + 4 concave modifiers once city-wide under locked Balanced budgets."""
    road_cell = 0.60
    road_grid = _build_arterial_road_grid(roads, cell=road_cell)

    by_key: dict[DockKey, BuildingConcavePlan] = {}
    by_oid: dict[int, BuildingConcavePlan] = {}
    stats: dict[str, int] = {
        "p2_colonnade2f": 0,
        "p2_skybridge_doors": 0,
        "p3a_passage_voids": 0,
        "p3b_balcony_bldgs": 0,
        "p3b_balcony_edges": 0,
        "p3c_dorm_winds": 0,
        "p4_arcade_bldgs": 0,
        "p4_arcade_edges": 0,
    }

    # Deterministic building order prioritizing commercial/dorm/landmark cores evenly across all 12 districts.
    indexed = list(enumerate(buildings))
    indexed.sort(
        key=lambda t: (
            0 if (t[1].kind == "commercial" or is_dorm_or_univ_building(t[1])) else 1,
            _det_hash(int(round(t[1].center_xz[0] * 100.0)), int(round(t[1].center_xz[1] * 100.0)), t[0]),
        )
    )

    for bi, b in indexed:
        if b.source == "infill" or b.osm_building_tag.lower() == "roof":
            continue
        canon = canonicalize_building_poly_xz(b.poly_xz)
        n = len(canon)
        if n < 3:
            continue
        cx, cz = b.center_xz
        ground_y = sample_ground_y(cx, cz)
        is_elev = b.min_height_m > 0.5
        y_base = ground_y + (b.min_height_m * 0.01 if is_elev else -0.16)
        y_top = ground_y + b.height_m * 0.01
        bh = y_top - y_base
        if bh <= 0.05:
            continue
        ground_rel = ground_y - y_base
        bkey = building_dock_key(b, canon)
        h_val = _det_hash(bkey[1], bkey[2], n)

        plan = BuildingConcavePlan(n_verts=n)
        used_edges: set[int] = set()

        # --- Phase 2: SkybridgeDoor + Colonnade2F ---
        p2_recs = synthesize_phase2_recesses(b, canon, ground_y, y_base, y_top, docks_by_bldg.get(bkey, []))
        for rc in p2_recs:
            plan.recesses.append(rc)
            used_edges.add(rc.edge_index)
            if rc.kind == "colonnade2f":
                stats["p2_colonnade2f"] += 1
            elif rc.kind == "skybridge":
                stats["p2_skybridge_doors"] += 1

        # --- Phase 3a: Real OSM tunnel=building_passage ThroughVoid ---
        if not is_elev:
            for ea, u0a, u1a, eb, u0b, u1b in passages_by_bldg.get(bkey, ()):
                if ea >= n or eb >= n or ea == eb or ea in used_edges or eb in used_edges:
                    continue
                y0_v = ground_rel
                y1_v = ground_rel + 0.042
                if y0_v >= 0.002 and y1_v <= bh - 0.018:
                    plan.voids.append(ConcaveVoidSpec(ea, u0a, u1a, eb, u0b, u1b, y0_v, y1_v, flags=0))
                    used_edges.add(ea)
                    used_edges.add(eb)
                    stats["p3a_passage_voids"] += 1

        # --- Phase 3c: Student Dorm / University Ventilation Wind-Hole ---
        if (
            not is_elev
            and stats["p3c_dorm_winds"] < MAX_DORM_WIND_VOIDS
            and is_dorm_or_univ_building(b)
            and not b.holes_xz
            and b.height_m >= 16.0
            and abs(signed_area_2d(canon)) >= 0.04
            and (h_val % 100) < 55
        ):
            wv = _find_dorm_wind_void(canon, used_edges, ground_rel, bh, b.height_m)
            if wv is not None:
                plan.voids.append(wv)
                used_edges.add(wv.edge_a)
                used_edges.add(wv.edge_b)
                stats["p3c_dorm_winds"] += 1

        # --- Phase 4: Carved 1F Arcade (騎樓) on arterial commercial/mixed-use edges ---
        area = abs(signed_area_2d(canon))
        if (
            not is_elev
            and stats["p4_arcade_bldgs"] < MAX_ARCADE_BLDGS
            and stats["p4_arcade_edges"] < MAX_ARCADE_EDGES
            and 8.0 <= b.height_m <= 52.0
            and b.civic_role not in _NO_ARCADE_CIVIC
            and (b.kind == "commercial" or area <= 0.085)
        ):
            prob = 48 if b.kind == "commercial" else 22
            if (h_val % 100) < prob:
                max_e = 2 if b.kind == "commercial" else 1
                arcade_cands: list[tuple[float, int]] = []
                for ei in range(n):
                    if ei in used_edges:
                        continue
                    ax, az = canon[ei]
                    bx, bz = canon[(ei + 1) % n]
                    ex, ez = bx - ax, bz - az
                    elen = math.hypot(ex, ez)
                    if not (0.085 <= elen <= 0.55):
                        continue
                    out_nx, out_nz = -ez / elen, ex / elen
                    mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
                    segs = road_grid.get((int(math.floor(mx / road_cell)), int(math.floor(mz / road_cell))))
                    if not segs:
                        continue
                    best_dot = -1.0
                    for rax, raz, rdx, rdz, inv_l2, hw_r in segs:
                        t = ((mx - rax) * rdx + (mz - raz) * rdz) * inv_l2
                        if t < 0.0:
                            t = 0.0
                        elif t > 1.0:
                            t = 1.0
                        rx_q = (rax + t * rdx) - mx
                        rz_q = (raz + t * rdz) - mz
                        d2 = rx_q * rx_q + rz_q * rz_q
                        lim = hw_r + 0.18
                        if 1e-8 < d2 < lim * lim:
                            dot = (rx_q * out_nx + rz_q * out_nz) / math.sqrt(d2)
                            if dot > 0.42 and dot > best_dot:
                                best_dot = dot
                    if best_dot > 0.42:
                        # Ensure building is deep enough inward for 3.6 m recess
                        probe_x = mx - out_nx * 0.042
                        probe_z = mz - out_nz * 0.042
                        if point_in_poly_2d(probe_x, probe_z, canon):
                            arcade_cands.append((elen * best_dot, ei))
                if arcade_cands:
                    arcade_cands.sort(key=lambda t: -t[0])
                    y0_a = ground_rel
                    y1_a = ground_rel + 0.0385
                    added_arc = 0
                    if y0_a >= 0.002 and y1_a <= bh - 0.015:
                        for _, ei in arcade_cands[:max_e]:
                            if stats["p4_arcade_edges"] >= MAX_ARCADE_EDGES:
                                break
                            rc = ConcaveRecessSpec("arcade1f", ei, 0.04, 0.96, y0_a, y1_a, 0.036, flags=0)
                            plane = compute_attachment_plane(canon, rc, y_base)
                            if plane is not None:
                                plan.recesses.append(rc)
                                plan.arcade_planes[ei] = plane
                                used_edges.add(ei)
                                added_arc += 1
                                stats["p4_arcade_edges"] += 1
                    if added_arc > 0:
                        stats["p4_arcade_bldgs"] += 1

        # --- Phase 3b: Residential Mid-Rise BalconyGrid (<= 2 edges, <= 6 bays/bldg) ---
        if (
            not is_elev
            and stats["p3b_balcony_bldgs"] < MAX_BALCONY_BLDGS
            and stats["p3b_balcony_edges"] < MAX_BALCONY_EDGES
            and b.kind == "residential"
            and 12.0 <= b.height_m <= 34.0
            and area >= 0.016
            and (h_val % 100) < 26
        ):
            bal_cands: list[tuple[float, int]] = []
            for ei in range(n):
                if ei in used_edges:
                    continue
                ax, az = canon[ei]
                bx, bz = canon[(ei + 1) % n]
                ex, ez = bx - ax, bz - az
                elen = math.hypot(ex, ez)
                if 0.08 <= elen <= 0.36:
                    out_nx, out_nz = -ez / elen, ex / elen
                    mx, mz = 0.5 * (ax + bx), 0.5 * (az + bz)
                    if point_in_poly_2d(mx - out_nx * 0.025, mz - out_nz * 0.025, canon):
                        bal_cands.append((elen, ei))
            if bal_cands:
                bal_cands.sort(key=lambda t: -t[0])
                pick_n = min(2, len(bal_cands), MAX_BALCONY_EDGES - stats["p3b_balcony_edges"])
                max_bays_per_edge = 3 if pick_n == 2 else 6
                y0_b = ground_rel + 0.042
                avail_h = (bh - 0.015) - y0_b
                bays = min(max_bays_per_edge, int(math.floor(avail_h / 0.031)))
                if bays >= 2:
                    y1_b = y0_b + bays * 0.031
                    added_bal = 0
                    for _, ei in bal_cands[:pick_n]:
                        plan.recesses.append(ConcaveRecessSpec("balcony", ei, 0.14, 0.86, y0_b, y1_b, 0.018, flags=0))
                        plan.balcony_edges.add(ei)
                        used_edges.add(ei)
                        added_bal += 1
                        stats["p3b_balcony_edges"] += 1
                    if added_bal > 0:
                        stats["p3b_balcony_bldgs"] += 1

        if plan.recesses or plan.voids:
            by_key[bkey] = plan
            if b.osm_id:
                by_oid.setdefault(int(b.osm_id), plan)

    return by_key, by_oid, stats
