"""Single source of truth for concave building edge canonicalization, attachment planes,
and Phase 2 Xinyi Colonnade2F / SkybridgeDoor overpass docking.

Why: Shares exact edge-index parity with C++ clean_poly_xz(min_edge=0.004f) and exposes the
     three concave prop attachment planes (-depth inner wall, 0 outer line, [-depth, 0] covered
     floor) plus SkybridgeDoor dock anchors so build_city.py, elevated_structures.py, and (Phase 4)
     street_detail.py never diverge or duplicate road/edge math.
Depends on: tools.taipei.geometry (signed_area_2d), tools.taipei.loaders (BuildingFootprint, SkybridgeWay).
Used by: tools/taipei/build_city.py, tools/taipei/elevated_structures.py.
"""

from __future__ import annotations

from dataclasses import dataclass
import math

from tools.taipei.geometry import signed_area_2d
from tools.taipei.loaders import BuildingFootprint, SkybridgeWay

VALID_RECESS_KINDS = frozenset({"arcade1f", "colonnade2f", "balcony", "parking", "skybridge", "passage"})
MAX_RECESSES_PER_EDGE = 4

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

DockKey = tuple[int, int, int, int]


def canonicalize_building_poly_xz(
    raw_pts: list[tuple[float, float]],
    min_edge: float = 0.0045,
) -> list[tuple[float, float]]:
    """Round to .3f, filter consecutive edges < min_edge (> C++ 0.004f), and force CCW winding.

    Why: Guarantees emitted .scene polygon vertex indices match C++ clean_poly_xz() 1:1 so
         recess edge_index tokens never shift after text serialization/parsing.
    """
    if len(raw_pts) < 3:
        return []
    out: list[tuple[float, float]] = []
    for px, pz in raw_pts:
        rp = (round(px, 3), round(pz, 3))
        if not out or math.hypot(rp[0] - out[-1][0], rp[1] - out[-1][1]) >= min_edge:
            out.append(rp)
    if len(out) >= 2 and math.hypot(out[0][0] - out[-1][0], out[0][1] - out[-1][1]) < min_edge:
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


def match_skybridge_docks(
    skybridges: list[SkybridgeWay],
    buildings: list[BuildingFootprint],
    max_dist: float = 0.065,
) -> tuple[dict[tuple[int, int], SkybridgeDock], dict[DockKey, list[SkybridgeDock]]]:
    """Match free skybridge endpoints to valid host building edges via O(k) spatial hashes."""
    if not skybridges or not buildings:
        return {}, {}

    # 1. Build vertex grid of all skybridges to skip endpoints joined to another skybridge.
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

    # 2. Spatial hash (cell=1.0) of eligible host building edges using canonicalized CCW rings.
    # Entry: (b_key, height_m, edge_idx, ax, az, bx, bz, elen, out_nx, out_nz)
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
                # Ensure approach faces the wall (or endpoint already sits nearly flush on the wall).
                align = abs(dir_x * out_nx + dir_z * out_nz)
                into_wall = dir_x * (-out_nx) + dir_z * (-out_nz)
                if d > 0.015 and (align < 0.35 or into_wall < 0.15):
                    continue
                half_u = max(0.02, min(0.45, (width_w * 0.5 + 0.008) / elen))
                u_c = max(half_u + 0.01, min(1.0 - half_u - 0.01, t))
                if u_c - half_u < 0.0 or u_c + half_u > 1.0:
                    continue
                # Snap dock wall anchor to clamped u_c so skybridge deck seats centered inside the doorway.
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

    # 1. Docked skybridge edges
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
        # Group by layer and merge overlapping dock intervals along the edge.
        merged: list[tuple[float, float, float, int]] = []  # (u0, u1, deck_off, layer)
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
        # Single layer-1 dock on a commercial/mall/station podium gets flanking Colonnade2F + guardrail gap.
        if (
            len(merged) == 1
            and merged[0][3] <= 1
            and area >= 0.10
            and elen >= 0.14
            and (is_mall or b.kind == "commercial" or b.osm_building_tag.lower() in ("retail", "mall", "commercial", "department_store", "train_station"))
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

    # 2. Undocked Xinyi major mall edges: up to 2 longest edges >= 20 m get open-air Colonnade2F.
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
