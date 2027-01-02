"""Exact OSM node-ID road topology graph, elevated ramp height solver & vehicular tunnel extractor.

Why:
  All 20,004 OSM highway ways in Taipei carry exact `nodes` IDs. Previously `loaders.py` discarded
  node IDs, forcing downstream modules to guess intersections with 5 m/34 m spatial clustering,
  simplify polylines independently (drifting side streets off mainlines), and guess viaduct ramps
  with a 36x36 m box check. This module is the Single Source of Truth (SSOT) for exact OSM road
  connectivity across:
    - `ground_map.py` (junction-pinned RTG1 polyline simplification)
    - `road_network.py` (exact shared-node surface intersection graph)
    - `elevated_structures.py` (graph-solved viaduct & *_link ramp elevations + 3D vehicular tunnels)

Depends on:
  - `tools/taipei/loaders.py` (`RoadWay`)

Used by:
  - `tools/taipei/ground_map.py`, `tools/taipei/road_network.py`, `tools/taipei/elevated_structures.py`,
    `tools/taipei/build_city.py`
"""

from __future__ import annotations

from collections import defaultdict, deque
from dataclasses import dataclass, field
import math
from typing import Callable

from .loaders import RoadWay

# Standard layer deck heights above terrain in world units (1.0 unit = 100 m).
SURFACE_DECK_OFF = 0.0015  # 15 cm above DEM at surface tie-in
LAYER_HEIGHT_BY_LEVEL: dict[int, float] = {
    0: SURFACE_DECK_OFF,
    1: 0.070,
    2: 0.135,
    3: 0.195,
    4: 0.250,
    5: 0.300,
}

# Underground vehicular tunnel dimensions (Taipei standard 4.6 m clearance + 1.0 m structural cover).
TUNNEL_CLEAR_H = 0.046      # 4.6 m interior clear ceiling height
TUNNEL_COVER_DEPTH = 0.056  # 5.6 m below flat surface terrain for underpass floor
TROUGH_WALL_H = 0.009       # 0.9 m concrete parapet above terrain along open U-trough rim
MAX_TERRAIN_CUTOUTS = 512   # Locked budget-strategist cap for RTP1 "TCUT" chunk


def layer_deck_offset(layer: int) -> float:
    if layer <= 0:
        return SURFACE_DECK_OFF
    return LAYER_HEIGHT_BY_LEVEL.get(layer, 0.195 + max(0, layer - 3) * 0.055)


def is_elevated_road(rw: RoadWay) -> bool:
    """True for bridges / viaducts / elevated expressways (layer > 0 or bridge flag)."""
    return (not rw.is_tunnel) and rw.hw_class <= 6 and (rw.layer > 0 or (rw.flags & 1) != 0)


def is_surface_road(rw: RoadWay) -> bool:
    """True for grade-level surface roads (neither elevated nor tunnel)."""
    return (not rw.is_tunnel) and rw.hw_class <= 6 and rw.layer == 0 and (rw.flags & 1) == 0


def is_vehicular_tunnel(rw: RoadWay) -> bool:
    """True for real underground vehicular tunnels / underpasses (excludes building_passage)."""
    return (
        rw.is_tunnel
        and rw.hw_class <= 6
        and rw.tunnel_kind != "building_passage"
        and len(rw.pts_xz) >= 2
    )


def _poly_len(pts: list[tuple[float, float]]) -> float:
    return sum(
        math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1])
        for i in range(len(pts) - 1)
    )


def _cum_s(pts: list[tuple[float, float]]) -> list[float]:
    s = [0.0]
    for i in range(len(pts) - 1):
        s.append(s[-1] + math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]))
    return s


def _resample_polyline(pts: list[tuple[float, float]], max_step: float = 0.18) -> list[tuple[float, float]]:
    """Subdivide long segments so vertical ramp/tunnel curves stay smooth (<= max_step)."""
    if len(pts) < 2:
        return list(pts)
    out = [pts[0]]
    for i in range(len(pts) - 1):
        ax, az = pts[i]
        bx, bz = pts[i + 1]
        d = math.hypot(bx - ax, bz - az)
        if d < 1e-5:
            continue
        steps = max(1, int(math.ceil(d / max_step)))
        for k in range(1, steps + 1):
            t = k / steps
            out.append((ax + (bx - ax) * t, az + (bz - az) * t))
    return out


@dataclass(frozen=True)
class TerrainCutoutSpec:
    """Oriented 2D portal cutout rectangle packed into RTP1 trailing 'TCUT' chunk (32 B)."""
    cx: float
    cz: float
    ux: float      # unit axis along tunnel/trough length
    uz: float
    hl: float      # half-length (world units)
    hw: float      # half-width (world units)
    y_floor: float # reference floor elevation (world units)
    flags: int = 0 # bit0 = open underpass trough, bit1 = hillside bore mouth


@dataclass
class TunnelComplexPlan:
    """Resolved 3D geometry plan for one continuous vehicular tunnel bore + portal troughs/cutouts."""
    name: str
    width_m: float
    oneway: bool
    hw_class: int
    is_hillside: bool
    tube_pts3: list[tuple[float, float, float]] = field(default_factory=list)
    troughs_pts3: list[list[tuple[float, float, float]]] = field(default_factory=list)
    cutouts: list[TerrainCutoutSpec] = field(default_factory=list)


@dataclass
class ElevatedWayPlan:
    """One elevated viaduct or surface-to-elevated ramp way with exact per-vertex deck offsets."""
    road: RoadWay
    pts_xz: list[tuple[float, float]]
    deck_offs: list[float]  # height above terrain mesh_y at each vertex
    is_ramp_connector: bool = False


class RoadTopologyGraph:
    """Exact OSM shared-node road graph built once from `load_detailed_osm_roads()`."""

    def __init__(self, roads: list[RoadWay]) -> None:
        self.roads = roads
        self.node_ways: dict[int, list[int]] = defaultdict(list)
        self.node_pos: dict[int, tuple[float, float]] = {}
        self.surface_node_ways: dict[int, list[int]] = defaultdict(list)
        self.elev_node_ways: dict[int, list[int]] = defaultdict(list)
        self.tunnel_node_ways: dict[int, list[int]] = defaultdict(list)

        for idx, rw in enumerate(roads):
            if len(rw.node_ids) != len(rw.pts_xz) or not rw.node_ids:
                continue
            elev = is_elevated_road(rw)
            surf = is_surface_road(rw)
            tun = is_vehicular_tunnel(rw)
            for nid, pt in zip(rw.node_ids, rw.pts_xz):
                self.node_ways[nid].append(idx)
                if nid not in self.node_pos:
                    self.node_pos[nid] = pt
                if surf:
                    self.surface_node_ways[nid].append(idx)
                elif elev:
                    self.elev_node_ways[nid].append(idx)
                elif tun:
                    self.tunnel_node_ways[nid].append(idx)

        # Shared junction nodes on surface roads that MUST be pinned during RTG1 DP simplification.
        self.surface_pinned_nodes: set[int] = {
            nid for nid, wlist in self.surface_node_ways.items()
            if len(wlist) >= 2
        }
        # Also pin surface tie-in nodes that meet elevated ramps or tunnel portals.
        for nid in self.surface_node_ways:
            if nid in self.elev_node_ways or nid in self.tunnel_node_ways:
                self.surface_pinned_nodes.add(nid)

    def pinned_vertex_indices(self, rw: RoadWay) -> set[int]:
        """Return vertex indices along `rw` that share an OSM node with another road."""
        if not rw.node_ids or len(rw.node_ids) != len(rw.pts_xz):
            return {0, max(0, len(rw.pts_xz) - 1)}
        pinned: set[int] = {0, len(rw.pts_xz) - 1}
        for i, nid in enumerate(rw.node_ids):
            if nid in self.surface_pinned_nodes:
                pinned.add(i)
        return pinned


def simplify_dp_pinned(
    pts: list[tuple[float, float]],
    eps: float,
    pinned_indices: set[int] | None = None,
) -> list[tuple[float, float]]:
    """Douglas-Peucker simplification that NEVER drops pinned OSM junction vertices."""
    n = len(pts)
    if n <= 2:
        return list(pts)
    if not pinned_indices:
        pinned_sorted = [0, n - 1]
    else:
        ps = set(i for i in pinned_indices if 0 <= i < n)
        ps.add(0)
        ps.add(n - 1)
        pinned_sorted = sorted(ps)

    keep = [False] * n
    for pi in pinned_sorted:
        keep[pi] = True

    eps2 = eps * eps
    for seg_k in range(len(pinned_sorted) - 1):
        stack = [(pinned_sorted[seg_k], pinned_sorted[seg_k + 1])]
        while stack:
            a, b = stack.pop()
            if b - a <= 1:
                continue
            ax, az = pts[a]
            bx, bz = pts[b]
            dx, dz = bx - ax, bz - az
            l2 = dx * dx + dz * dz
            best_d2 = -1.0
            best_i = -1
            for i in range(a + 1, b):
                px, pz = pts[i]
                if l2 < 1e-12:
                    d2 = (px - ax) ** 2 + (pz - az) ** 2
                else:
                    t = max(0.0, min(1.0, ((px - ax) * dx + (pz - az) * dz) / l2))
                    d2 = (px - (ax + t * dx)) ** 2 + (pz - (az + t * dz)) ** 2
                if d2 > best_d2:
                    best_d2 = d2
                    best_i = i
            if best_d2 > eps2 and best_i > a:
                keep[best_i] = True
                stack.append((a, best_i))
                stack.append((best_i, b))
    return [pts[i] for i in range(n) if keep[i]]


def find_lifted_ramp_indices(topo: RoadTopologyGraph) -> set[int]:
    """Return way indices of layer=0 *_link / trunk ramp connectors that bridge surface roads to elevated decks."""
    elev_nodes: set[int] = set(topo.elev_node_ways.keys())
    lifted: set[int] = set()
    for idx, rw in enumerate(topo.roads):
        if not is_surface_road(rw) or not rw.node_ids:
            continue
        if not (rw.is_link or rw.hw_class >= 5):
            continue
        n0, n1 = rw.node_ids[0], rw.node_ids[-1]
        if not (n0 in elev_nodes or n1 in elev_nodes):
            continue
        plen = _poly_len(rw.pts_xz)
        if 0.04 <= plen <= 2.40:
            lifted.add(idx)
    return lifted


def solve_elevated_way_plans(
    topo: RoadTopologyGraph,
    max_ramp_step: float = 0.24,
) -> list[ElevatedWayPlan]:
    """Solve smooth, exact-node-connected deck offsets for all elevated expressways & *_link ramps.

    Fixes three major road-connection bugs at once:
      1. Eliminates fake spatial `touches_surface()` dives (only true OSM shared surface nodes drop to 0).
      2. Lifts `layer=0` `*_link` / short connector ramps that join surface roads to `layer >= 1` decks
         and solves smooth Laplace grades between fixed surface & elevated endpoints (no mid-air cliffs).
      3. Smoothly interpolates `layer=1 <-> layer=2` (and higher) vertical junctions at shared OSM nodes
         without pulling mainline elevated decks down.
    """
    roads = topo.roads

    ramp_connector_indices: set[int] = find_lifted_ramp_indices(topo)
    elev_way_indices: set[int] = {idx for idx, rw in enumerate(roads) if is_elevated_road(rw)}
    elev_way_indices |= ramp_connector_indices
    elev_nodes: set[int] = set(topo.elev_node_ways.keys())

    # Determine per-node fixed boundary heights:
    # - node_fixed_surf: true grade tie-in nodes shared with a non-ramp surface street (SURFACE_DECK_OFF)
    # - node_fixed_elev: interior elevated mainline nodes (exact layer deck height, not pulled down by ramps)
    node_target_off: dict[int, float] = {}
    node_fixed_surf: set[int] = set()
    node_fixed_elev: set[int] = set()

    for idx in elev_way_indices:
        rw = roads[idx]
        if not rw.node_ids:
            continue
        is_rc = idx in ramp_connector_indices
        w_off = SURFACE_DECK_OFF if is_rc else layer_deck_offset(max(1, rw.layer))
        for nid in rw.node_ids:
            has_true_surface = any(
                (sw not in ramp_connector_indices)
                for sw in topo.surface_node_ways.get(nid, ())
            )
            if has_true_surface and not is_rc:
                node_target_off[nid] = SURFACE_DECK_OFF
                node_fixed_surf.add(nid)
            elif has_true_surface and is_rc and (nid not in elev_nodes):
                node_target_off[nid] = SURFACE_DECK_OFF
                node_fixed_surf.add(nid)
            elif not is_rc:
                prev = node_target_off.get(nid)
                if nid not in node_fixed_surf:
                    node_target_off[nid] = w_off if prev is None else max(prev, w_off)
                    node_fixed_elev.add(nid)
            else:
                # Interior node of a lifted layer=0 ramp connector: free to solve via Laplace interpolation
                node_target_off.setdefault(nid, SURFACE_DECK_OFF)

    # Build elevated-node adjacency for grade propagation & Laplace smoothing.
    adj: dict[int, list[tuple[int, float]]] = defaultdict(list)
    for idx in elev_way_indices:
        rw = roads[idx]
        if len(rw.node_ids) != len(rw.pts_xz):
            continue
        for i in range(len(rw.node_ids) - 1):
            a, b = rw.node_ids[i], rw.node_ids[i + 1]
            pa, pb = rw.pts_xz[i], rw.pts_xz[i + 1]
            d = max(1e-4, math.hypot(pb[0] - pa[0], pb[1] - pa[1]))
            adj[a].append((b, d))
            adj[b].append((a, d))

    # Multi-source shortest path from surface tie-in nodes along elevated ways (for direct viaduct abutments).
    dist_from_surf: dict[int, float] = {}
    q: deque[int] = deque()
    for nid in node_fixed_surf:
        dist_from_surf[nid] = 0.0
        q.append(nid)
    max_ramp_dist = 0.75
    while q:
        u = q.popleft()
        du = dist_from_surf[u]
        if du >= max_ramp_dist:
            continue
        for v, w_d in adj.get(u, ()):
            nd = du + w_d
            if nd < max_ramp_dist and nd < dist_from_surf.get(v, 1e9):
                dist_from_surf[v] = nd
                q.append(v)

    # Initialize per-node height:
    # - Surface tie-ins pinned at SURFACE_DECK_OFF.
    # - Direct bridge abutments smoothly climb over ramp_len from surface.
    # - Interior lifted-ramp nodes start at midpoint and solve cleanly via harmonic Laplace relaxation
    #   between fixed surface tie-ins and fixed elevated mainline decks!
    node_off: dict[int, float] = {}
    ramp_free_nodes: set[int] = set()
    for nid, target in node_target_off.items():
        if nid in node_fixed_surf:
            node_off[nid] = SURFACE_DECK_OFF
        elif nid not in node_fixed_elev:
            node_off[nid] = 0.5 * (SURFACE_DECK_OFF + layer_deck_offset(1))
            ramp_free_nodes.add(nid)
        elif nid in dist_from_surf:
            ramp_len = max(0.32, min(0.68, (target - SURFACE_DECK_OFF) / 0.14))
            t = max(0.0, min(1.0, dist_from_surf[nid] / ramp_len))
            f = t * t * (3.0 - 2.0 * t)
            node_off[nid] = SURFACE_DECK_OFF + (target - SURFACE_DECK_OFF) * f
        else:
            node_off[nid] = target

    # Solve exact harmonic linear grade on interior lifted-ramp nodes (keeping both ends fixed!).
    for _ in range(28):
        for u in ramp_free_nodes:
            nbrs = adj.get(u)
            if not nbrs:
                continue
            wsum = 0.0
            vsum = 0.0
            for v, d in nbrs:
                wt = 1.0 / max(d, 0.02)
                wsum += wt
                vsum += wt * node_off.get(v, SURFACE_DECK_OFF)
            if wsum > 0.0:
                node_off[u] = vsum / wsum

    # Gentle relaxation ONLY on elevated mainline nodes straddling layer transitions (e.g. layer 1 <-> layer 2)
    layer_boundary_nodes: set[int] = set()
    for u in node_fixed_elev:
        ou = node_off.get(u, SURFACE_DECK_OFF)
        for v, _ in adj.get(u, ()):
            if v in node_fixed_elev and abs(ou - node_off.get(v, SURFACE_DECK_OFF)) > 0.025:
                layer_boundary_nodes.add(u)
                layer_boundary_nodes.add(v)
    relax_set = set(layer_boundary_nodes)
    for _ in range(2):
        nxt = set(relax_set)
        for u in relax_set:
            for v, _ in adj.get(u, ()):
                if v in node_fixed_elev:
                    nxt.add(v)
        relax_set = nxt
    relax_set -= node_fixed_surf

    for _ in range(5):
        updates: dict[int, float] = {}
        for u in relax_set:
            nbrs = [(v, d) for v, d in adj.get(u, ()) if v in node_fixed_elev or v in node_fixed_surf]
            if not nbrs:
                continue
            wsum = 0.0
            vsum = 0.0
            for v, d in nbrs:
                wt = 1.0 / max(d, 0.05)
                wsum += wt
                vsum += wt * node_off.get(v, SURFACE_DECK_OFF)
            if wsum > 0.0:
                updates[u] = 0.55 * (vsum / wsum) + 0.45 * node_off[u]
        node_off.update(updates)

    # Emit ElevatedWayPlan with dense-enough sampling along ramps for smooth vertical curves.
    plans: list[ElevatedWayPlan] = []
    for idx in sorted(elev_way_indices):
        rw = roads[idx]
        if len(rw.pts_xz) < 2:
            continue
        is_rc = idx in ramp_connector_indices
        default_off = SURFACE_DECK_OFF if is_rc else layer_deck_offset(max(1, rw.layer))
        if len(rw.node_ids) == len(rw.pts_xz):
            raw_offs = [node_off.get(nid, default_off) for nid in rw.node_ids]
        else:
            raw_offs = [default_off] * len(rw.pts_xz)

        # Subdivide segments where elevation changes sharply (ramps) so vertical curve is smooth
        out_pts: list[tuple[float, float]] = [rw.pts_xz[0]]
        out_offs: list[float] = [raw_offs[0]]
        for i in range(len(rw.pts_xz) - 1):
            ax, az = rw.pts_xz[i]
            bx, bz = rw.pts_xz[i + 1]
            oa, ob = raw_offs[i], raw_offs[i + 1]
            slen = math.hypot(bx - ax, bz - az)
            if slen < 1e-5:
                continue
            has_slope = abs(ob - oa) > 0.004
            step = max_ramp_step if has_slope else 1.20
            steps = max(1, int(math.ceil(slen / step)))
            for k in range(1, steps + 1):
                t = k / steps
                ft = t * t * (3.0 - 2.0 * t) if (has_slope and steps >= 2) else t
                out_pts.append((ax + (bx - ax) * t, az + (bz - az) * t))
                out_offs.append(oa + (ob - oa) * ft)
        if len(out_pts) >= 2:
            plans.append(ElevatedWayPlan(road=rw, pts_xz=out_pts, deck_offs=out_offs, is_ramp_connector=is_rc))
    return plans


def _trim_surface_approach_from_portal(
    topo: RoadTopologyGraph,
    portal_nid: int,
    tunnel_tan_out: tuple[float, float],
    want_len: float,
) -> list[tuple[float, float]] | None:
    """Walk outward along the best connected surface road from `portal_nid` for up to `want_len`."""
    cands = topo.surface_node_ways.get(portal_nid, ())
    if not cands:
        return None
    best_pts: list[tuple[float, float]] | None = None
    best_dot = -1.0
    for wi in cands:
        rw = topo.roads[wi]
        if len(rw.node_ids) != len(rw.pts_xz) or len(rw.pts_xz) < 2:
            continue
        try:
            pos_i = rw.node_ids.index(portal_nid)
        except ValueError:
            continue
        # Try forward and backward directions from portal_nid
        for seq in (rw.pts_xz[pos_i:], list(reversed(rw.pts_xz[: pos_i + 1]))):
            if len(seq) < 2:
                continue
            dx = seq[1][0] - seq[0][0]
            dz = seq[1][1] - seq[0][1]
            l = math.hypot(dx, dz)
            if l < 1e-5:
                continue
            dot = (dx / l) * tunnel_tan_out[0] + (dz / l) * tunnel_tan_out[1]
            if dot > best_dot:
                best_dot = dot
                best_pts = seq
    if best_pts is None or best_dot < 0.35:
        return None

    # Truncate at `want_len` from portal_nid
    out = [best_pts[0]]
    acc = 0.0
    for i in range(len(best_pts) - 1):
        ax, az = best_pts[i]
        bx, bz = best_pts[i + 1]
        d = math.hypot(bx - ax, bz - az)
        if d < 1e-5:
            continue
        if acc + d >= want_len:
            t = (want_len - acc) / d
            out.append((ax + (bx - ax) * t, az + (bz - az) * t))
            break
        out.append((bx, bz))
        acc += d
    return out if len(out) >= 2 and _poly_len(out) >= 0.08 else None


def extract_vehicular_tunnel_plans(
    topo: RoadTopologyGraph,
    sample_ground_y: Callable[[float, float], float],
) -> list[TunnelComplexPlan]:
    """Extract all real Taipei vehicular tunnels (`146` OSM ways) into 3D tube + U-trough + DEM cutout plans."""
    tun_indices = [i for i, rw in enumerate(topo.roads) if is_vehicular_tunnel(rw)]
    if not tun_indices:
        return []

    # Chain consecutive vehicular tunnel ways sharing exact OSM node IDs & compatible direction/width
    used: set[int] = set()
    chains: list[tuple[RoadWay, list[tuple[float, float]], list[int]]] = []

    def can_chain(a: RoadWay, b: RoadWay) -> bool:
        if abs(a.width_m - b.width_m) > 4.5:
            return False
        if (a.flags & 2) != (b.flags & 2):
            return False
        return True

    for start_i in tun_indices:
        if start_i in used:
            continue
        base = topo.roads[start_i]
        if len(base.node_ids) != len(base.pts_xz):
            used.add(start_i)
            chains.append((base, list(base.pts_xz), []))
            continue
        used.add(start_i)
        pts = list(base.pts_xz)
        nids = list(base.node_ids)
        is_ow = (base.flags & 2) != 0

        # Extend forward from tail (_pass==0), then backward from head (_pass==1) respecting one-way flow!
        for _pass in range(2):
            changed = True
            while changed:
                changed = False
                tail_nid = nids[-1]
                # Stop chaining at a true tunnel junction (degree >= 3) or surface portal
                if tail_nid in topo.surface_node_ways:
                    break
                nbrs = [j for j in topo.tunnel_node_ways.get(tail_nid, ()) if j not in used]
                if len(nbrs) != 1:
                    break
                cand_i = nbrs[0]
                cand = topo.roads[cand_i]
                if not can_chain(base, cand) or len(cand.node_ids) != len(cand.pts_xz):
                    break
                if _pass == 0:
                    # Extending forward in travel direction: successor starts at tail_nid
                    if cand.node_ids[0] == tail_nid:
                        used.add(cand_i)
                        pts.extend(cand.pts_xz[1:])
                        nids.extend(cand.node_ids[1:])
                        changed = True
                    elif (not is_ow) and cand.node_ids[-1] == tail_nid:
                        used.add(cand_i)
                        pts.extend(list(reversed(cand.pts_xz))[1:])
                        nids.extend(list(reversed(cand.node_ids))[1:])
                        changed = True
                else:
                    # Extending backward (pts/nids currently reversed): predecessor ENDS at tail_nid
                    if cand.node_ids[-1] == tail_nid:
                        used.add(cand_i)
                        pts.extend(list(reversed(cand.pts_xz))[1:])
                        nids.extend(list(reversed(cand.node_ids))[1:])
                        changed = True
                    elif (not is_ow) and cand.node_ids[0] == tail_nid:
                        used.add(cand_i)
                        pts.extend(cand.pts_xz[1:])
                        nids.extend(cand.node_ids[1:])
                        changed = True
            if _pass == 0:
                pts.reverse()
                nids.reverse()
        pts.reverse()
        nids.reverse()
        chains.append((base, pts, nids))

    plans: list[TunnelComplexPlan] = []
    cutout_budget = MAX_TERRAIN_CUTOUTS

    for base, raw_pts, nids in chains:
        pts = _resample_polyline(raw_pts, max_step=0.18)
        s_cum = _cum_s(pts)
        tot = s_cum[-1]
        if tot < 0.08:
            continue
        w_m = max(6.0, min(18.0, base.width_m))
        hw_w = (w_m * 0.5) * 0.01

        y_start_surf = sample_ground_y(pts[0][0], pts[0][1])
        y_end_surf = sample_ground_y(pts[-1][0], pts[-1][1])
        # Probe max terrain overburden above the straight grade chord connecting the two portals
        max_overburden = 0.0
        for i, (px, pz) in enumerate(pts):
            t = s_cum[i] / tot
            y_chord = y_start_surf + (y_end_surf - y_start_surf) * t
            over = sample_ground_y(px, pz) - y_chord
            if over > max_overburden:
                max_overburden = over

        # Hillside/mountain bore (e.g. Xinhai / Xiangshan / Jinlong / Huai'en) vs flat-basin underpass
        is_hillside = max_overburden >= 0.045  # >= 4.5 m mountain overburden
        plan = TunnelComplexPlan(
            name=base.name,
            width_m=w_m,
            oneway=(base.flags & 2) != 0,
            hw_class=base.hw_class,
            is_hillside=is_hillside,
        )

        if is_hillside:
            # Road stays near portal surface grade at ends and runs straight through hillside underground
            for i, (px, pz) in enumerate(pts):
                t = s_cum[i] / tot
                y_road = y_start_surf + (y_end_surf - y_start_surf) * t + 0.0010
                # Ensure roof stays safely below DEM interior where overburden exists
                gy = sample_ground_y(px, pz)
                if 0.08 < t < 0.92 and gy - y_road < TUNNEL_CLEAR_H + 0.008:
                    y_road = min(y_road, gy - (TUNNEL_CLEAR_H + 0.008))
                plan.tube_pts3.append((px, y_road, pz))
            # Emit hillside portal mouth cutouts extending inward until mountain overburden clears tunnel roof
            for end_idx in (0, 1):
                if cutout_budget <= 0:
                    break
                seq = plan.tube_pts3 if end_idx == 0 else list(reversed(plan.tube_pts3))
                p0 = (seq[0][0], seq[0][2])
                p1 = (seq[min(len(seq) - 1, 1)][0], seq[min(len(seq) - 1, 1)][2])
                dx, dz = p1[0] - p0[0], p1[1] - p0[1]
                l = math.hypot(dx, dz)
                if l < 1e-5:
                    continue
                ux, uz = dx / l, dz / l
                # Measure how far inward along the bore DEM remains below roof clearance
                cut_len = 0.08
                acc = 0.0
                for ki in range(len(seq) - 1):
                    xa, ya, za = seq[ki]
                    xb, yb, zb = seq[ki + 1]
                    seg_d = math.hypot(xb - xa, zb - za)
                    acc += seg_d
                    if sample_ground_y(xb, zb) - yb >= TUNNEL_CLEAR_H + 0.008:
                        cut_len = max(0.08, min(0.32, acc))
                        break
                    if acc >= 0.32:
                        cut_len = 0.32
                        break
                cut_len = min(cut_len, tot * 0.35)
                hl = cut_len * 0.5
                cx, cz = p0[0] + ux * hl, p0[1] + uz * hl
                plan.cutouts.append(
                    TerrainCutoutSpec(cx=cx, cz=cz, ux=ux, uz=uz, hl=hl, hw=hw_w + 0.004, y_floor=seq[0][1], flags=2)
                )
                cutout_budget -= 1
        else:
            # Flat-basin vehicular underpass (e.g. Keelung Rd, Zhongxiao W., Songjiang-Minsheng, Gongguan)
            # Underground barrel sits at surface - TUNNEL_COVER_DEPTH (5.6 m below grade).
            for px, pz in pts:
                gy = sample_ground_y(px, pz)
                plan.tube_pts3.append((px, gy - TUNNEL_COVER_DEPTH, pz))

            # Build descending open-top U-trough approach ramps at both portals!
            ramp_want = 0.55  # 55 m (~10% grade for 5.6 m drop)
            for end_idx in (0, 1):
                if end_idx == 0:
                    p_portal = pts[0]
                    p_in = pts[min(len(pts) - 1, 1)]
                    portal_nid = nids[0] if nids else -1
                    y_portal_floor = plan.tube_pts3[0][1]
                else:
                    p_portal = pts[-1]
                    p_in = pts[max(0, len(pts) - 2)]
                    portal_nid = nids[-1] if nids else -1
                    y_portal_floor = plan.tube_pts3[-1][1]
                dx_out = p_portal[0] - p_in[0]
                dz_out = p_portal[1] - p_in[1]
                lo = math.hypot(dx_out, dz_out)
                if lo < 1e-5:
                    continue
                ux_out, uz_out = dx_out / lo, dz_out / lo
                # Prefer real connected OSM surface approach polyline; fall back to tangent extension
                app_pts = (
                    _trim_surface_approach_from_portal(topo, portal_nid, (ux_out, uz_out), ramp_want)
                    if portal_nid > 0
                    else None
                )
                if app_pts is None:
                    app_pts = [
                        p_portal,
                        (p_portal[0] + ux_out * 0.42, p_portal[1] + uz_out * 0.42),
                    ]
                app_dense = _resample_polyline(app_pts, max_step=0.10)
                app_s = _cum_s(app_dense)
                app_tot = app_s[-1]
                if app_tot < 0.08:
                    continue
                # Order from surface top -> depressed portal floor so trough flows naturally into tube
                app_dense.reverse()
                app_s_rev = [app_tot - sv for sv in reversed(app_s)]
                trough3: list[tuple[float, float, float]] = []
                for k, (ax, az) in enumerate(app_dense):
                    t = app_s_rev[k] / app_tot  # 0 at surface top -> 1 at portal mouth
                    f = t * t * (3.0 - 2.0 * t)
                    gy = sample_ground_y(ax, az)
                    y_top_surf = gy + 0.0010
                    y_bot = gy - TUNNEL_COVER_DEPTH
                    y_cur = y_top_surf + (y_bot - y_top_surf) * f
                    if k == len(app_dense) - 1:
                        y_cur = y_portal_floor
                    trough3.append((ax, y_cur, az))
                plan.troughs_pts3.append(trough3)

                # Emit oriented terrain cutout OBBs covering the open U-trough (subdivide gently on curves)
                if cutout_budget > 0:
                    # Group trough into 1–2 straight OBB spans so curved approaches stay watertight
                    n_t = len(app_dense)
                    spans = [(0, n_t - 1)] if n_t <= 5 else [(0, n_t // 2), (n_t // 2, n_t - 1)]
                    for sa, sb in spans:
                        if cutout_budget <= 0:
                            break
                        pa, pb = app_dense[sa], app_dense[sb]
                        cdx, cdz = pb[0] - pa[0], pb[1] - pa[1]
                        clen = math.hypot(cdx, cdz)
                        if clen < 0.04:
                            continue
                        cux, cuz = cdx / clen, cdz / clen
                        # Keep cutout strictly inside the trough (inset 30 cm from grade entry, flush at portal mouth)
                        trim_a = 0.003 if sa == 0 else 0.0
                        trim_b = 0.0
                        eff_len = clen - trim_a - trim_b
                        if eff_len < 0.04:
                            continue
                        mid_off = 0.5 * (trim_a - trim_b)
                        plan.cutouts.append(
                            TerrainCutoutSpec(
                                cx=0.5 * (pa[0] + pb[0]) + cux * mid_off,
                                cz=0.5 * (pa[1] + pb[1]) + cuz * mid_off,
                                ux=cux,
                                uz=cuz,
                                hl=eff_len * 0.5,
                                hw=hw_w + 0.002,
                                y_floor=y_portal_floor,
                                flags=1,
                            )
                        )
                        cutout_budget -= 1

        plans.append(plan)

    return plans
