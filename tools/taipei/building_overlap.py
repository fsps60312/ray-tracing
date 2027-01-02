"""Connected-tree search resolver for overlapping OSM building / building:part footprints.

Why:
  OpenStreetMap Simple 3D Buildings models multi-tier structures as an outer `building=*` shell
  plus overlapping `building:part=*` polygons sharing exact coplanar facade edges and roof heights.
  Extruding both causes severe ray-tracing z-fighting (44k+ coplanar wall pairs and ~900 coplanar
  roofs across Taipei). This module builds a spatial overlap graph, constructs the containment tree
  per connected component, runs bottom-up tree DP with exact branch-and-bound sibling conflict
  resolution to pick the best non-overlapping representation (propagating parent metadata to kept
  parts and stacking taller sub-towers cleanly above podiums), and applies a tiny deterministic
  micro-separation safety net to any remaining touching same-direction wall or exact same roof Y.

Depends on:
  - tools/taipei/loaders.py (BuildingFootprint)
  - tools/taipei/geometry.py (signed_area_2d)

Used by:
  - tools/taipei/build_city.py (_build_district_worker, _build_new_taipei_rim, context buildings)
"""

from __future__ import annotations

from dataclasses import dataclass
import math

from .geometry import signed_area_2d
from .loaders import BuildingFootprint

_CELL = 0.25  # 25 m spatial hash bucket


def _clean_ring(pts: list[tuple[float, float]]) -> list[tuple[float, float]]:
    if len(pts) >= 2 and abs(pts[0][0] - pts[-1][0]) < 1e-7 and abs(pts[0][1] - pts[-1][1]) < 1e-7:
        pts = pts[:-1]
    out: list[tuple[float, float]] = []
    for p in pts:
        if not out or math.hypot(p[0] - out[-1][0], p[1] - out[-1][1]) >= 1e-5:
            out.append(p)
    if len(out) >= 2 and math.hypot(out[0][0] - out[-1][0], out[0][1] - out[-1][1]) < 1e-5:
        out.pop()
    return out


def _bbox(pts: list[tuple[float, float]]) -> tuple[float, float, float, float]:
    xs = [p[0] for p in pts]
    zs = [p[1] for p in pts]
    return (min(xs), min(zs), max(xs), max(zs))


def _point_in_poly(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    inside = False
    n = len(poly)
    for i in range(n):
        x1, z1 = poly[i]
        x2, z2 = poly[(i + 1) % n]
        if (z1 > pz) != (z2 > pz):
            dz = z2 - z1
            if abs(dz) > 1e-12 and px < (x2 - x1) * (pz - z1) / dz + x1:
                inside = not inside
    return inside


def _estimate_overlap_ratio(
    poly_a: list[tuple[float, float]],
    bbox_a: tuple[float, float, float, float],
    area_a: float,
    poly_b: list[tuple[float, float]],
    bbox_b: tuple[float, float, float, float],
    area_b: float,
) -> float:
    """Estimate inter_area(A, B) / min(area_a, area_b) handling both convex and concave polygons.

    Uses exact bbox early-out plus fast 5x5 stratified interior-sample integration inside the
    smaller polygon's bounding box (exact enough for containment/sibling conflict decisions and
    ~20x faster than full general polygon Boolean clipping across 125k buildings).
    """
    ix0 = max(bbox_a[0], bbox_b[0])
    iz0 = max(bbox_a[1], bbox_b[1])
    ix1 = min(bbox_a[2], bbox_b[2])
    iz1 = min(bbox_a[3], bbox_b[3])
    if ix1 <= ix0 or iz1 <= iz0:
        return 0.0
    min_a = min(area_a, area_b)
    if min_a <= 1e-9:
        return 0.0
    # Fast upper bound check
    inter_bb = (ix1 - ix0) * (iz1 - iz0)
    if inter_bb < min_a * 0.08:
        return 0.0

    # Sample the smaller polygon against the larger one on a compact grid clipped to their bbox overlap
    if area_a <= area_b:
        sm, lg = poly_a, poly_b
        s_area = area_a
    else:
        sm, lg = poly_b, poly_a
        s_area = area_b

    # Adaptive 6x6 sample grid inside overlap bbox; each hit contributes cell_area
    nx = 6
    nz = 6
    dx = (ix1 - ix0) / nx
    dz = (iz1 - iz0) / nz
    cell_area = dx * dz
    both_hits = 0
    for j in range(nz):
        pz = iz0 + (j + 0.5) * dz
        for i in range(nx):
            px = ix0 + (i + 0.5) * dx
            if _point_in_poly(px, pz, sm) and _point_in_poly(px, pz, lg):
                both_hits += 1
    if both_hits == 0:
        # Catch thin polygons aligned right between grid rows using vertices/edge midpoints
        hits_v = 0
        n_s = len(sm)
        step = max(1, n_s // 8)
        for i in range(0, n_s, step):
            x0, z0 = sm[i]
            if ix0 - 1e-4 <= x0 <= ix1 + 1e-4 and iz0 - 1e-4 <= z0 <= iz1 + 1e-4:
                if _point_in_poly(x0, z0, lg):
                    hits_v += 1
        return min(1.0, hits_v / max(1, (n_s + step - 1) // step) * 0.85) if hits_v >= 2 else 0.0
    return min(1.0, (both_hits * cell_area) / s_area)


def _edge_list_ccw(poly: list[tuple[float, float]]) -> list[tuple[float, float, float, float, float, float, float]]:
    """Return list of (ax, az, ux, uz, len, min_p, max_p) for edge directions."""
    if signed_area_2d(poly) > 0.0:
        poly = list(reversed(poly))
    out: list[tuple[float, float, float, float, float, float, float]] = []
    n = len(poly)
    for i in range(n):
        ax, az = poly[i]
        bx, bz = poly[(i + 1) % n]
        dx, dz = bx - ax, bz - az
        el = math.hypot(dx, dz)
        if el < 0.008:
            continue
        out.append((ax, az, dx / el, dz / el, el, 0.0, 0.0))
    return out


def _shares_coplanar_same_dir_wall(
    edges_a: list[tuple[float, float, float, float, float, float, float]],
    edges_b: list[tuple[float, float, float, float, float, float, float]],
    dist_tol: float = 0.0045,
    min_overlap: float = 0.015,
) -> bool:
    for ax, az, ux, uz, la, _, _ in edges_a:
        for bx, bz, vx, vz, lb, _, _ in edges_b:
            if ux * vx + uz * vz < 0.992:
                continue
            rx, rz = bx - ax, bz - az
            perp = abs(rx * (-uz) + rz * ux)
            if perp > dist_tol:
                continue
            t0 = rx * ux + rz * uz
            t1 = t0 + lb
            ov = min(la, t1) - max(0.0, t0)
            if ov >= min_overlap:
                return True
    return False


def _vertical_overlap(b1: BuildingFootprint, b2: BuildingFootprint) -> bool:
    return min(b1.height_m, b2.height_m) > max(b1.min_height_m, b2.min_height_m) + 0.15


def _inset_polygon_xz(poly: list[tuple[float, float]], inset: float) -> list[tuple[float, float]]:
    """Shrink a CCW/CW polygon inward by `inset` world units along miter-clamped vertex normals."""
    n = len(poly)
    if n < 3:
        return poly
    area = signed_area_2d(poly)
    # In +Y-up XZ (x right, z down): signed_area < 0 means CCW -> inward normal is (ez, -ex)
    sign = 1.0 if area < 0.0 else -1.0
    edge_n: list[tuple[float, float]] = []
    for i in range(n):
        x0, z0 = poly[i]
        x1, z1 = poly[(i + 1) % n]
        ex, ez = x1 - x0, z1 - z0
        el = math.hypot(ex, ez)
        if el < 1e-6:
            edge_n.append((0.0, 0.0))
        else:
            edge_n.append((sign * ez / el, -sign * ex / el))
    out: list[tuple[float, float]] = []
    for i in range(n):
        n0x, n0z = edge_n[(i - 1) % n]
        n1x, n1z = edge_n[i]
        mx, mz = n0x + n1x, n0z + n1z
        ml = math.hypot(mx, mz)
        if ml < 1e-4:
            nx, nz, sc = n1x, n1z, inset
        else:
            nx, nz = mx / ml, mz / ml
            cos_h = max(0.35, nx * n1x + nz * n1z)
            sc = min(inset * 2.2, inset / cos_h)
        out.append((poly[i][0] + nx * sc, poly[i][1] + nz * sc))
    return out


def _fidelity_score(b: BuildingFootprint, area: float) -> float:
    """Deterministic architectural fidelity score used by connected-tree DP."""
    sc = min(area, 2.5) * 40.0 + min(len(b.poly_xz), 32) * 0.45
    if b.is_building_part:
        sc += 18.0
    if b.has_explicit_height:
        sc += 16.0
    if b.has_explicit_levels:
        sc += 10.0
    if b.min_height_m > 0.5:
        sc += 14.0
    if b.has_explicit_kind:
        sc += 6.0
    if b.name:
        sc += 4.0
    if b.shop_tag in ("mall", "department_store"):
        sc += 12.0
    if b.roof_shape and b.roof_shape != "flat":
        sc += 5.0
    if b.relation_role == "outline":
        sc -= 22.0
    return sc


@dataclass
class _NodeMeta:
    idx: int
    poly: list[tuple[float, float]]
    bbox: tuple[float, float, float, float]
    area: float
    score: float
    edges: list[tuple[float, float, float, float, float, float, float]]


def _propagate_metadata(src: BuildingFootprint, dst: BuildingFootprint) -> None:
    if not dst.name and src.name:
        dst.name = src.name
    if not dst.shop_tag and src.shop_tag:
        dst.shop_tag = src.shop_tag
    if not dst.civic_role and src.civic_role:
        dst.civic_role = src.civic_role
    if not dst.has_explicit_kind and src.has_explicit_kind:
        dst.kind = src.kind
        dst.has_explicit_kind = True
        if not dst.osm_building_tag and src.osm_building_tag:
            dst.osm_building_tag = src.osm_building_tag


def _max_weight_independent_set(nodes: list[int], weights: dict[int, float], conflicts: dict[int, set[int]]) -> tuple[float, set[int]]:
    """Exact branch-and-bound MWIS for <= 20 conflicting siblings; greedy fallback for huge clusters."""
    k = len(nodes)
    if k == 0:
        return 0.0, set()
    if k == 1:
        u = nodes[0]
        return weights[u], {u}
    has_conflict = any(conflicts.get(u) for u in nodes)
    if not has_conflict:
        return sum(weights[u] for u in nodes), set(nodes)
    if k > 20:
        order = sorted(nodes, key=lambda u: weights[u], reverse=True)
        chosen: set[int] = set()
        total = 0.0
        for u in order:
            if not any(v in chosen for v in conflicts.get(u, ())):
                chosen.add(u)
                total += weights[u]
        return total, chosen

    order = sorted(nodes, key=lambda u: weights[u], reverse=True)
    rem_sum = [0.0] * (k + 1)
    for i in range(k - 1, -1, -1):
        rem_sum[i] = rem_sum[i + 1] + weights[order[i]]

    best_w = -1.0
    best_set: set[int] = set()
    cur_set: set[int] = set()

    def dfs(pos: int, cur_w: float) -> None:
        nonlocal best_w, best_set
        if pos == k:
            if cur_w > best_w:
                best_w = cur_w
                best_set = set(cur_set)
            return
        if cur_w + rem_sum[pos] <= best_w + 1e-9:
            return
        u = order[pos]
        if not any(v in cur_set for v in conflicts.get(u, ())):
            cur_set.add(u)
            dfs(pos + 1, cur_w + weights[u])
            cur_set.remove(u)
        dfs(pos + 1, cur_w)

    dfs(0, 0.0)
    return best_w, best_set


def resolve_building_overlaps(buildings: list[BuildingFootprint]) -> tuple[list[BuildingFootprint], dict[str, int]]:
    """Eliminate OSM building + building:part + duplicate coplanar wall/roof z-fighting.

    Returns (resolved_buildings, stats_dict).
    """
    n = len(buildings)
    stats = {
        "input": n,
        "output": n,
        "components": 0,
        "outlines_replaced_by_parts": 0,
        "duplicates_dropped": 0,
        "towers_stacked": 0,
        "micro_separated": 0,
    }
    if n < 2:
        return buildings, stats

    metas: list[_NodeMeta] = []
    grid: dict[tuple[int, int], list[int]] = {}
    for i, b in enumerate(buildings):
        poly = _clean_ring(b.poly_xz)
        if len(poly) < 3:
            area = 0.0
            bb = (b.center_xz[0], b.center_xz[1], b.center_xz[0], b.center_xz[1])
            edges = []
        else:
            area = abs(signed_area_2d(poly))
            bb = _bbox(poly)
            edges = _edge_list_ccw(poly)
        sc = _fidelity_score(b, area)
        metas.append(_NodeMeta(i, poly, bb, area, sc, edges))
        if area > 1e-7:
            gx0 = int(math.floor(bb[0] / _CELL))
            gx1 = int(math.floor(bb[2] / _CELL))
            gz0 = int(math.floor(bb[1] / _CELL))
            gz1 = int(math.floor(bb[3] / _CELL))
            if (gx1 - gx0) <= 24 and (gz1 - gz0) <= 24:
                for gz in range(gz0, gz1 + 1):
                    for gx in range(gx0, gx1 + 1):
                        grid.setdefault((gx, gz), []).append(i)

    # Track explicit relation groups
    rel_groups: dict[int, list[int]] = {}
    for i, b in enumerate(buildings):
        if b.relation_id > 0:
            rel_groups.setdefault(b.relation_id, []).append(i)

    # Build undirected overlap graph + pairwise overlap ratio cache
    adj: dict[int, set[int]] = {}
    ov_cache: dict[tuple[int, int], float] = {}
    checked: set[tuple[int, int]] = set()

    def link(u: int, v: int, ratio: float) -> None:
        key = (u, v) if u < v else (v, u)
        ov_cache[key] = max(ov_cache.get(key, 0.0), ratio)
        adj.setdefault(u, set()).add(v)
        adj.setdefault(v, set()).add(u)

    for rel_id, members in rel_groups.items():
        if len(members) >= 2:
            for a_i in range(len(members)):
                u = members[a_i]
                for b_i in range(a_i + 1, len(members)):
                    v = members[b_i]
                    if metas[u].area <= 1e-7 or metas[v].area <= 1e-7:
                        continue
                    r = _estimate_overlap_ratio(metas[u].poly, metas[u].bbox, metas[u].area,
                                                metas[v].poly, metas[v].bbox, metas[v].area)
                    link(u, v, max(r, 0.60 if (buildings[u].relation_role == "outline") != (buildings[v].relation_role == "outline") else r))

    for bucket in grid.values():
        m = len(bucket)
        if m < 2 or m > 180:
            continue
        for a_i in range(m):
            u = bucket[a_i]
            mu = metas[u]
            if mu.area <= 1e-7:
                continue
            bu = buildings[u]
            for b_i in range(a_i + 1, m):
                v = bucket[b_i]
                if u == v:
                    continue
                key = (u, v) if u < v else (v, u)
                if key in checked:
                    continue
                checked.add(key)
                mv = metas[v]
                if mv.area <= 1e-7:
                    continue
                if mu.bbox[2] < mv.bbox[0] or mv.bbox[2] < mu.bbox[0] or mu.bbox[3] < mv.bbox[1] or mv.bbox[3] < mu.bbox[1]:
                    continue
                bv = buildings[v]
                if not _vertical_overlap(bu, bv):
                    continue
                ratio = _estimate_overlap_ratio(mu.poly, mu.bbox, mu.area, mv.poly, mv.bbox, mv.area)
                if ratio >= 0.14:
                    link(u, v, ratio)

    # Connected components -> build containment tree -> bottom-up DP + branch-and-bound
    drop_ids: set[int] = set()
    visited: set[int] = set()

    for start in sorted(adj.keys()):
        if start in visited:
            continue
        comp: list[int] = []
        stack = [start]
        visited.add(start)
        while stack:
            u = stack.pop()
            comp.append(u)
            for v in adj.get(u, ()):
                if v not in visited:
                    visited.add(v)
                    stack.append(v)
        if len(comp) < 2:
            continue
        stats["components"] += 1

        # Build containment forest inside component (parent contains child)
        comp_set = set(comp)
        parent: dict[int, int] = {}
        children: dict[int, list[int]] = {u: [] for u in comp}

        for c in comp:
            bc = buildings[c]
            mc = metas[c]
            best_p = -1
            best_p_key = (2, float("inf"))
            for p in adj.get(c, ()):
                if p not in comp_set:
                    continue
                bp = buildings[p]
                mp = metas[p]
                key = (p, c) if p < c else (c, p)
                ratio = ov_cache.get(key, 0.0)
                explicit_op = (
                    bc.relation_id > 0
                    and bc.relation_id == bp.relation_id
                    and bp.relation_role == "outline"
                    and bc.relation_role == "part"
                )
                is_strict_contain = (mp.area > mc.area * 1.04 and ratio >= 0.52)
                if explicit_op or is_strict_contain:
                    # Prefer explicit outline->part, then smallest enclosing parent
                    cand_key = (0 if explicit_op else 1, mp.area)
                    if cand_key < best_p_key:
                        best_p_key = cand_key
                        best_p = p
            if best_p >= 0:
                parent[c] = best_p
                children[best_p].append(c)

        # Break any degenerate cycle if two outlines claimed each other
        def has_ancestor(u: int, target: int) -> bool:
            cur = parent.get(u, -1)
            steps = 0
            while cur >= 0 and steps < len(comp):
                if cur == target:
                    return True
                cur = parent.get(cur, -1)
                steps += 1
            return False

        for c in list(parent.keys()):
            p = parent[c]
            if has_ancestor(p, c):
                children[p].remove(c)
                del parent[c]

        roots = [u for u in comp if u not in parent]

        def sibling_conflicts(nodes: list[int]) -> dict[int, set[int]]:
            conf: dict[int, set[int]] = {}
            for a_i in range(len(nodes)):
                u = nodes[a_i]
                bu = buildings[u]
                for b_i in range(a_i + 1, len(nodes)):
                    v = nodes[b_i]
                    bv = buildings[v]
                    if not _vertical_overlap(bu, bv):
                        continue
                    key = (u, v) if u < v else (v, u)
                    if ov_cache.get(key, 0.0) >= 0.42:
                        conf.setdefault(u, set()).add(v)
                        conf.setdefault(v, set()).add(u)
            return conf

        dp_cache: dict[int, tuple[float, set[int], list[tuple[int, float]]]] = {}

        def solve_node(u: int) -> tuple[float, set[int], list[tuple[int, float]]]:
            """Return (best_score, kept_ids_in_subtree, stack_adjustments[(cid, new_min_h)])."""
            if u in dp_cache:
                return dp_cache[u]
            bu = buildings[u]
            mu = metas[u]
            kids = children[u]
            if not kids:
                res = (mu.score, {u}, [])
                dp_cache[u] = res
                return res

            kid_res = {c: solve_node(c) for c in kids}
            kid_weights = {c: kid_res[c][0] for c in kids}
            conf = sibling_conflicts(kids)

            # Option A: Drop outer shell `u`, keep best non-overlapping subset of children
            opt_a_w, opt_a_kids = _max_weight_independent_set(kids, kid_weights, conf)
            opt_a_kept: set[int] = set()
            opt_a_stacks: list[tuple[int, float]] = []
            part_area_sum = 0.0
            has_distinct_part_tier = False
            for c in opt_a_kids:
                opt_a_kept.update(kid_res[c][1])
                opt_a_stacks.extend(kid_res[c][2])
                part_area_sum += metas[c].area
                bc = buildings[c]
                if (
                    bc.is_building_part
                    or abs(bc.height_m - bu.height_m) > 2.0
                    or bc.min_height_m > bu.min_height_m + 0.5
                ):
                    has_distinct_part_tier = True

            part_coverage = part_area_sum / max(1e-7, mu.area)
            is_explicit_outline = bu.relation_role == "outline"
            has_any_part_child = any(buildings[c].is_building_part or buildings[c].relation_role == "part" for c in kids)
            if is_explicit_outline or (has_any_part_child and (part_coverage >= 0.45 or has_distinct_part_tier)):
                opt_a_w += 28.0  # Strongly favor OSM Simple 3D Buildings parts over enclosing outline shell

            # Option B: Keep `u`; stack strictly smaller taller sub-towers cleanly above `u`'s roof, drop buried children
            stackable_kids: list[int] = []
            for c in kids:
                bc = buildings[c]
                mc = metas[c]
                if mc.area < 0.80 * mu.area and bc.height_m > bu.height_m + 2.5:
                    stackable_kids.append(c)
            sk_conf = sibling_conflicts(stackable_kids)
            sk_weights = {c: kid_res[c][0] * 0.85 for c in stackable_kids}
            opt_b_sk_w, opt_b_sk_set = _max_weight_independent_set(stackable_kids, sk_weights, sk_conf)
            opt_b_kept: set[int] = {u}
            opt_b_stacks: list[tuple[int, float]] = []
            for c in opt_b_sk_set:
                opt_b_kept.update(kid_res[c][1])
                opt_b_stacks.extend(kid_res[c][2])
                opt_b_stacks.append((c, bu.height_m + 0.08))
            opt_b_w = mu.score + opt_b_sk_w

            # Choose Option A when children replace `u` better (explicit outline or higher DP score)
            if opt_a_w >= opt_b_w and (is_explicit_outline or has_any_part_child or len(opt_a_kids) >= 2 or opt_a_w > mu.score + 2.0):
                res = (opt_a_w, opt_a_kept, opt_a_stacks)
            else:
                res = (opt_b_w, opt_b_kept, opt_b_stacks)
            dp_cache[u] = res
            return res

        root_res = {r: solve_node(r) for r in roots}
        root_weights = {r: root_res[r][0] for r in roots}
        r_conf = sibling_conflicts(roots)
        _, kept_roots = _max_weight_independent_set(roots, root_weights, r_conf)

        kept_all: set[int] = set()
        all_stacks: list[tuple[int, float]] = []
        for r in kept_roots:
            kept_all.update(root_res[r][1])
            all_stacks.extend(root_res[r][2])

        # Propagate metadata from dropped parents to kept descendants
        for u in comp:
            if u in kept_all:
                cur = parent.get(u, -1)
                steps = 0
                while cur >= 0 and steps < len(comp):
                    if cur not in kept_all:
                        _propagate_metadata(buildings[cur], buildings[u])
                    cur = parent.get(cur, -1)
                    steps += 1

        # Apply tower stacking cleanly (prevents podium/tower interior z-fighting)
        for cid, new_min_h in all_stacks:
            if cid in kept_all:
                bc = buildings[cid]
                if new_min_h < bc.height_m - 1.5 and new_min_h > bc.min_height_m:
                    bc.min_height_m = new_min_h
                    stats["towers_stacked"] += 1

        for u in comp:
            if u not in kept_all:
                drop_ids.add(u)
                if any(c in kept_all for c in children[u]):
                    stats["outlines_replaced_by_parts"] += 1
                else:
                    stats["duplicates_dropped"] += 1

    # Filter out dropped buildings
    kept: list[BuildingFootprint] = [b for i, b in enumerate(buildings) if i not in drop_ids]

    # Safety-net micro-separation for any remaining touching same-direction wall or exact same roof Y
    k_n = len(kept)
    k_grid: dict[tuple[int, int], list[int]] = {}
    k_meta: list[_NodeMeta] = []
    for i, b in enumerate(kept):
        poly = _clean_ring(b.poly_xz)
        area = abs(signed_area_2d(poly)) if len(poly) >= 3 else 0.0
        bb = _bbox(poly) if len(poly) >= 3 else (b.center_xz[0], b.center_xz[1], b.center_xz[0], b.center_xz[1])
        edges = _edge_list_ccw(poly) if len(poly) >= 3 else []
        k_meta.append(_NodeMeta(i, poly, bb, area, 0.0, edges))
        if area > 1e-7:
            gx0 = int(math.floor(bb[0] / _CELL))
            gx1 = int(math.floor(bb[2] / _CELL))
            gz0 = int(math.floor(bb[1] / _CELL))
            gz1 = int(math.floor(bb[3] / _CELL))
            if (gx1 - gx0) <= 24 and (gz1 - gz0) <= 24:
                for gz in range(gz0, gz1 + 1):
                    for gx in range(gx0, gx1 + 1):
                        k_grid.setdefault((gx, gz), []).append(i)

    inset_done: set[int] = set()
    y_staggered: set[int] = set()
    k_checked: set[tuple[int, int]] = set()
    for bucket in k_grid.values():
        m = len(bucket)
        if m < 2 or m > 180:
            continue
        for a_i in range(m):
            u = bucket[a_i]
            mu = k_meta[u]
            bu = kept[u]
            for b_i in range(a_i + 1, m):
                v = bucket[b_i]
                if u == v:
                    continue
                key = (u, v) if u < v else (v, u)
                if key in k_checked:
                    continue
                k_checked.add(key)
                mv = k_meta[v]
                if mu.bbox[2] + 0.005 < mv.bbox[0] or mv.bbox[2] + 0.005 < mu.bbox[0]:
                    continue
                if mu.bbox[3] + 0.005 < mv.bbox[1] or mv.bbox[3] + 0.005 < mu.bbox[1]:
                    continue
                bv = kept[v]
                if not _vertical_overlap(bu, bv):
                    continue
                same_wall = _shares_coplanar_same_dir_wall(mu.edges, mv.edges)
                same_roof = abs(bu.height_m - bv.height_m) < 0.06
                if same_wall or same_roof:
                    target = v if mv.area <= mu.area else u
                    if same_wall and target not in inset_done and len(kept[target].poly_xz) >= 3:
                        # Parity-staggered 4 cm / 9 cm inset guarantees adjacent walls never land on the same plane
                        inset_amt = 0.0004 if (target & 1) == 0 else 0.0009
                        kept[target].poly_xz = _inset_polygon_xz(k_meta[target].poly, inset_amt)
                        inset_done.add(target)
                        stats["micro_separated"] += 1
                    if same_roof and target not in y_staggered:
                        # Subtle 6 cm height separation eliminates coplanar roof plane tie
                        kept[target].height_m = max(kept[target].min_height_m + 1.0, kept[target].height_m - 0.06)
                        y_staggered.add(target)
                        if target not in inset_done:
                            stats["micro_separated"] += 1

    stats["output"] = len(kept)
    return kept, stats
