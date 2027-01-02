"""Pure-Python 2D ear-clipping triangulation, 3D prism extrusion, terrain meshing, and OBJ writer."""

from __future__ import annotations

import math
import pathlib
from typing import Callable


def signed_area_2d(pts: list[tuple[float, float]]) -> float:
    n = len(pts)
    if n < 3:
        return 0.0
    s = 0.0
    for i in range(n):
        x1, z1 = pts[i]
        x2, z2 = pts[(i + 1) % n]
        s += x1 * z2 - x2 * z1
    return 0.5 * s


def clean_polygon_2d(pts: list[tuple[float, float]], min_edge: float = 0.004) -> list[tuple[float, float]]:
    """Remove consecutive duplicates, closing vertex, and near-zero edges."""
    if len(pts) < 3:
        return []
    out: list[tuple[float, float]] = []
    for p in pts:
        if not out or math.hypot(p[0] - out[-1][0], p[1] - out[-1][1]) >= min_edge:
            out.append(p)
    if len(out) >= 2 and math.hypot(out[0][0] - out[-1][0], out[0][1] - out[-1][1]) < min_edge:
        out.pop()
    if len(out) < 3:
        return []
    # Remove strictly collinear consecutive vertices
    pruned: list[tuple[float, float]] = []
    n = len(out)
    for i in range(n):
        a = out[(i - 1) % n]
        b = out[i]
        c = out[(i + 1) % n]
        cross = (b[0] - a[0]) * (c[1] - b[1]) - (b[1] - a[1]) * (c[0] - b[0])
        if abs(cross) > 1e-9:
            pruned.append(b)
    if len(pruned) >= 3:
        out = pruned
    return out


def ensure_ccw_xz(pts: list[tuple[float, float]]) -> list[tuple[float, float]]:
    """Ensure polygon is CCW when viewed from +Y looking down (note +X East, +Z South).

    In (x, z) plane, negative signed area corresponds to +Y upward cross product
    for triangle (a, b, c): ((b-a) x (c-a)).y = (b.z-a.z)*(c.x-a.x) - (b.x-a.x)*(c.z-a.z).
    """
    if signed_area_2d(pts) > 0.0:
        return list(reversed(pts))
    return list(pts)


def footprint_to_obb_xz(raw_pts: list[tuple[float, float]]) -> list[tuple[float, float]]:
    """Compute the minimum-area oriented bounding box (4 CCW corners) for an XZ footprint."""
    pts = clean_polygon_2d(raw_pts)
    n = len(pts)
    if n <= 4:
        return ensure_ccw_xz(pts)
    best_area = float("inf")
    best_quad: list[tuple[float, float]] = []
    # Sample up to 16 edge angles so very detailed polygons stay fast
    step = max(1, n // 16)
    for i in range(0, n, step):
        ax, az = pts[i]
        bx, bz = pts[(i + 1) % n]
        ex, ez = bx - ax, bz - az
        elen = math.hypot(ex, ez)
        if elen < 1e-5:
            continue
        ux, uz = ex / elen, ez / elen
        vx, vz = -uz, ux
        min_u = min_v = float("inf")
        max_u = max_v = -float("inf")
        for px, pz in pts:
            du = px * ux + pz * uz
            dv = px * vx + pz * vz
            if du < min_u: min_u = du
            if du > max_u: max_u = du
            if dv < min_v: min_v = dv
            if dv > max_v: max_v = dv
        area = (max_u - min_u) * (max_v - min_v)
        if area < best_area:
            best_area = area
            best_quad = [
                (min_u * ux + min_v * vx, min_u * uz + min_v * vz),
                (max_u * ux + min_v * vx, max_u * uz + min_v * vz),
                (max_u * ux + max_v * vx, max_u * uz + max_v * vz),
                (min_u * ux + max_v * vx, min_u * uz + max_v * vz),
            ]
    if not best_quad:
        xs = [p[0] for p in pts]
        zs = [p[1] for p in pts]
        best_quad = [(min(xs), min(zs)), (max(xs), min(zs)), (max(xs), max(zs)), (min(xs), max(zs))]
    return ensure_ccw_xz(best_quad)


def _point_in_tri_2d(px: float, pz: float, ax: float, az: float, bx: float, bz: float, cx: float, cz: float) -> bool:
    def sign(x1: float, z1: float, x2: float, z2: float, x3: float, z3: float) -> float:
        return (x1 - x3) * (z2 - z3) - (x2 - x3) * (z1 - z3)

    d1 = sign(px, pz, ax, az, bx, bz)
    d2 = sign(px, pz, bx, bz, cx, cz)
    d3 = sign(px, pz, cx, cz, ax, az)
    has_neg = (d1 < -1e-9) or (d2 < -1e-9) or (d3 < -1e-9)
    has_pos = (d1 > 1e-9) or (d2 > 1e-9) or (d3 > 1e-9)
    return not (has_neg and has_pos)


def triangulate_polygon_xz(raw_pts: list[tuple[float, float]]) -> tuple[list[tuple[float, float]], list[tuple[int, int, int]]]:
    """Triangulate a simple (possibly concave) polygon using ear-clipping.

    Returns (ccw_vertices_xz, triangle_indices) where each triangle has +Y upward normal.
    """
    pts = ensure_ccw_xz(clean_polygon_2d(raw_pts))
    n = len(pts)
    if n < 3:
        return [], []
    if n == 3:
        return pts, [(0, 1, 2)]

    # Cap pathological ultra-detailed rings in pure Python
    if n > 200:
        step = max(1, n // 120)
        pts = pts[::step]
        pts = ensure_ccw_xz(clean_polygon_2d(pts))
        n = len(pts)
        if n < 3:
            return [], []

    indices = list(range(n))
    tris: list[tuple[int, int, int]] = []
    guard = 0
    max_guard = n * n * 2 + 16

    while len(indices) > 3 and guard < max_guard:
        guard += 1
        clipped = False
        m = len(indices)
        for i in range(m):
            ia = indices[(i - 1) % m]
            ib = indices[i]
            ic = indices[(i + 1) % m]
            ax, az = pts[ia]
            bx, bz = pts[ib]
            cx, cz = pts[ic]
            # Upward (+Y) normal check for (a, b, c)
            ny = (bz - az) * (cx - ax) - (bx - ax) * (cz - az)
            if ny <= 1e-9:
                continue
            inside = False
            for j in range(m):
                ij = indices[j]
                if ij in (ia, ib, ic):
                    continue
                px, pz = pts[ij]
                if _point_in_tri_2d(px, pz, ax, az, bx, bz, cx, cz):
                    inside = True
                    break
            if not inside:
                tris.append((ia, ib, ic))
                indices.pop(i)
                clipped = True
                break
        if not clipped:
            # Degenerate self-intersecting ring fallback: triangle fan
            tris = [(0, i, i + 1) for i in range(1, n - 1)]
            return pts, tris

    if len(indices) == 3:
        tris.append((indices[0], indices[1], indices[2]))
    return pts, tris


class ObjBuilder:
    """Lightweight Wavefront .obj mesh builder with material grouping."""

    def __init__(
        self,
        mtl_filename: str = "taipei_city.mtl",
        xz_decimals: int = 2,
        y_decimals: int = 3,
    ) -> None:
        self.mtl_filename = mtl_filename
        self.xz_decimals = xz_decimals
        self.y_decimals = y_decimals
        self._xz_scale = 10 ** xz_decimals
        self._y_scale = 10 ** y_decimals
        self.verts: list[tuple[float, float, float]] = []
        self.uvs: list[tuple[float, float]] = []
        self.norms: list[tuple[float, float, float]] = []
        self.faces: list[tuple[str, list[tuple[int, int, int]]]] = []
        self._norm_cache: dict[tuple[int, int, int], int] = {}
        self._vert_cache: dict[tuple[int, int, int], int] = {}
        self._uv_cache: dict[tuple[int, int], int] = {}

    def _add_vert(self, x: float, y: float, z: float) -> int:
        key = (
            round(x * self._xz_scale),
            round(y * self._y_scale),
            round(z * self._xz_scale),
        )
        cached = self._vert_cache.get(key)
        if cached is not None:
            return cached
        idx = len(self.verts) + 1
        self.verts.append((x, y, z))
        self._vert_cache[key] = idx
        return idx

    def _add_uv(self, u: float, v: float) -> int:
        key = (round(u * 1000), round(v * 1000))
        cached = self._uv_cache.get(key)
        if cached is not None:
            return cached
        idx = len(self.uvs) + 1
        self.uvs.append((u, v))
        self._uv_cache[key] = idx
        return idx

    def _add_norm(self, nx: float, ny: float, nz: float) -> int:
        nl = math.sqrt(nx * nx + ny * ny + nz * nz)
        if nl < 1e-15:
            nx, ny, nz = 0.0, 1.0, 0.0
        else:
            nx, ny, nz = nx / nl, ny / nl, nz / nl
        key = (round(nx * 1000), round(ny * 1000), round(nz * 1000))
        cached = self._norm_cache.get(key)
        if cached is not None:
            return cached
        idx = len(self.norms) + 1
        self.norms.append((nx, ny, nz))
        self._norm_cache[key] = idx
        return idx

    def add_tri(
        self,
        mat: str,
        p0: tuple[float, float, float],
        p1: tuple[float, float, float],
        p2: tuple[float, float, float],
        uv0: tuple[float, float] = (0.0, 0.0),
        uv1: tuple[float, float] = (1.0, 0.0),
        uv2: tuple[float, float] = (0.0, 1.0),
        normal: tuple[float, float, float] | None = None,
        normals: tuple[
            tuple[float, float, float],
            tuple[float, float, float],
            tuple[float, float, float],
        ] | None = None,
    ) -> None:
        e1x, e1y, e1z = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
        e2x, e2y, e2z = p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]
        cx = e1y * e2z - e1z * e2y
        cy = e1z * e2x - e1x * e2z
        cz = e1x * e2y - e1y * e2x
        if cx * cx + cy * cy + cz * cz < 1e-22:
            return
        v0 = self._add_vert(*p0)
        v1 = self._add_vert(*p1)
        v2 = self._add_vert(*p2)
        t0 = self._add_uv(*uv0)
        t1 = self._add_uv(*uv1)
        t2 = self._add_uv(*uv2)
        if normals is not None:
            n0 = self._add_norm(*normals[0])
            n1 = self._add_norm(*normals[1])
            n2 = self._add_norm(*normals[2])
            self.faces.append((mat, [(v0, t0, n0), (v1, t1, n1), (v2, t2, n2)]))
        else:
            ni = self._add_norm(*(normal if normal is not None else (cx, cy, cz)))
            self.faces.append((mat, [(v0, t0, ni), (v1, t1, ni), (v2, t2, ni)]))

    def add_quad(
        self,
        mat: str,
        p0: tuple[float, float, float],
        p1: tuple[float, float, float],
        p2: tuple[float, float, float],
        p3: tuple[float, float, float],
        uv0: tuple[float, float] = (0.0, 0.0),
        uv1: tuple[float, float] = (1.0, 0.0),
        uv2: tuple[float, float] = (1.0, 1.0),
        uv3: tuple[float, float] = (0.0, 1.0),
        normal: tuple[float, float, float] | None = None,
        normals: tuple[
            tuple[float, float, float],
            tuple[float, float, float],
            tuple[float, float, float],
            tuple[float, float, float],
        ] | None = None,
    ) -> None:
        e1x, e1y, e1z = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
        e2x, e2y, e2z = p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2]
        e3x, e3y, e3z = p3[0] - p0[0], p3[1] - p0[1], p3[2] - p0[2]
        c1x = e1y * e2z - e1z * e2y
        c1y = e1z * e2x - e1x * e2z
        c1z = e1x * e2y - e1y * e2x
        c2x = e2y * e3z - e2z * e3y
        c2y = e2z * e3x - e2x * e3z
        c2z = e2x * e3y - e2y * e3x
        ok1 = (c1x * c1x + c1y * c1y + c1z * c1z) >= 1e-22
        ok2 = (c2x * c2x + c2y * c2y + c2z * c2z) >= 1e-22
        if ok1 and ok2:
            v0 = self._add_vert(*p0)
            v1 = self._add_vert(*p1)
            v2 = self._add_vert(*p2)
            v3 = self._add_vert(*p3)
            t0 = self._add_uv(*uv0)
            t1 = self._add_uv(*uv1)
            t2 = self._add_uv(*uv2)
            t3 = self._add_uv(*uv3)
            if normals is not None:
                n0 = self._add_norm(*normals[0])
                n1 = self._add_norm(*normals[1])
                n2 = self._add_norm(*normals[2])
                n3 = self._add_norm(*normals[3])
                self.faces.append((mat, [(v0, t0, n0), (v1, t1, n1), (v2, t2, n2), (v3, t3, n3)]))
            else:
                if normal is not None:
                    n = normal
                else:
                    n = (c1x + c2x, c1y + c2y, c1z + c2z)
                    if n[0] * n[0] + n[1] * n[1] + n[2] * n[2] < 1e-22:
                        n = (c1x, c1y, c1z)
                ni = self._add_norm(*n)
                self.faces.append((mat, [(v0, t0, ni), (v1, t1, ni), (v2, t2, ni), (v3, t3, ni)]))
        elif ok1:
            n_tri = (normals[0], normals[1], normals[2]) if normals is not None else None
            self.add_tri(mat, p0, p1, p2, uv0, uv1, uv2, normal, normals=n_tri)
        elif ok2:
            n_tri = (normals[0], normals[2], normals[3]) if normals is not None else None
            self.add_tri(mat, p0, p2, p3, uv0, uv2, uv3, normal, normals=n_tri)

    def add_box(
        self,
        mat: str,
        cx: float,
        y0: float,
        cz: float,
        hx: float,
        height: float,
        hz: float,
        roof_mat: str | None = None,
        uv_tile_u: float = 0.25,
        uv_tile_v: float = 0.25,
    ) -> None:
        y1 = y0 + height
        su = max(0.5, (2.0 * hx) / uv_tile_u)
        sw = max(0.5, (2.0 * hz) / uv_tile_u)
        sv = max(0.5, height / uv_tile_v)
        # +Z (south), -Z (north), +X (east), -X (west)
        self.add_quad(mat, (cx - hx, y0, cz + hz), (cx + hx, y0, cz + hz), (cx + hx, y1, cz + hz), (cx - hx, y1, cz + hz), (0, 0), (su, 0), (su, sv), (0, sv), (0, 0, 1))
        self.add_quad(mat, (cx + hx, y0, cz - hz), (cx - hx, y0, cz - hz), (cx - hx, y1, cz - hz), (cx + hx, y1, cz - hz), (0, 0), (su, 0), (su, sv), (0, sv), (0, 0, -1))
        self.add_quad(mat, (cx + hx, y0, cz + hz), (cx + hx, y0, cz - hz), (cx + hx, y1, cz - hz), (cx + hx, y1, cz + hz), (0, 0), (sw, 0), (sw, sv), (0, sv), (1, 0, 0))
        self.add_quad(mat, (cx - hx, y0, cz - hz), (cx - hx, y0, cz + hz), (cx - hx, y1, cz + hz), (cx - hx, y1, cz - hz), (0, 0), (sw, 0), (sw, sv), (0, sv), (-1, 0, 0))
        self.add_quad(roof_mat or mat, (cx - hx, y1, cz + hz), (cx + hx, y1, cz + hz), (cx + hx, y1, cz - hz), (cx - hx, y1, cz - hz), (0, 0), (1, 0), (1, 1), (0, 1), (0, 1, 0))

    def add_extruded_polygon(
        self,
        raw_pts_xz: list[tuple[float, float]],
        y_base: float,
        y_top: float,
        wall_mat: str,
        roof_mat: str | None = None,
        roof_shape: str = "flat",
        uv_scale_u: float = 0.25,
        uv_scale_v: float = 0.28,
        add_crown: bool = False,
        simplify_obb: bool = False,
        cap_bottom: bool = False,
    ) -> int:
        if y_top <= y_base + 0.005:
            return 0
        if simplify_obb:
            pts = footprint_to_obb_xz(raw_pts_xz)
            tris = [(0, 1, 2), (0, 2, 3)] if len(pts) == 4 else []
        else:
            pts, tris = triangulate_polygon_xz(raw_pts_xz)
        if len(pts) < 3 or not tris:
            return 0

        height = y_top - y_base
        sv = max(0.35, height / uv_scale_v)
        n = len(pts)
        added = 0

        # Vertical walls (note pts are CCW viewed from +Y, so outward normal is right-hand of edge a->b)
        for i in range(n):
            ax, az = pts[i]
            bx, bz = pts[(i + 1) % n]
            ex, ez = bx - ax, bz - az
            elen = math.hypot(ex, ez)
            if elen < 1e-4:
                continue
            # For CCW in +Y-up XZ plane (signed_area < 0), outward normal of (ax,az)->(bx,bz) is (-ez, 0, ex)
            nx, nz = -ez / elen, ex / elen
            su = max(0.25, elen / uv_scale_u)
            p0 = (ax, y_base, az)
            p1 = (bx, y_base, bz)
            p2 = (bx, y_top, bz)
            p3 = (ax, y_top, az)
            # Ensure wall winding matches outward normal: (p1-p0)x(p2-p0) = (ex,0,ez)x(0,h,0) = (-h*ez, 0, h*ex)
            self.add_quad(wall_mat, p0, p1, p2, p3, (0.0, 0.0), (su, 0.0), (su, sv), (0.0, sv), (nx, 0.0, nz))
            added += 2

        rm = roof_mat or wall_mat
        if not simplify_obb and roof_shape in ("pyramidal", "hipped", "dome") and n >= 3:
            cx = sum(p[0] for p in pts) / n
            cz = sum(p[1] for p in pts) / n
            peak_h = min(height * 0.25, 0.14) if roof_shape != "dome" else min(height * 0.35, 0.22)
            apex = (cx, y_top + peak_h, cz)
            for i in range(n):
                ax, az = pts[i]
                bx, bz = pts[(i + 1) % n]
                self.add_tri(rm, (ax, y_top, az), (bx, y_top, bz), apex, (0, 0), (1, 0), (0.5, 1))
                added += 1
        elif simplify_obb and n == 4:
            self.add_quad(
                rm,
                (pts[0][0], y_top, pts[0][1]),
                (pts[1][0], y_top, pts[1][1]),
                (pts[2][0], y_top, pts[2][1]),
                (pts[3][0], y_top, pts[3][1]),
                (0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0),
                (0.0, 1.0, 0.0),
            )
            added += 2
        else:
            for ia, ib, ic in tris:
                ax, az = pts[ia]
                bx, bz = pts[ib]
                cx, cz = pts[ic]
                self.add_tri(
                    rm,
                    (ax, y_top, az),
                    (bx, y_top, bz),
                    (cx, y_top, cz),
                    (ax * 0.25, az * 0.25),
                    (bx * 0.25, bz * 0.25),
                    (cx * 0.25, cz * 0.25),
                    (0.0, 1.0, 0.0),
                )
                added += 1

        # Optional bottom soffit cap for cantilevered skybridges / min_height volumes
        if cap_bottom:
            if simplify_obb and n == 4:
                self.add_quad(
                    rm,
                    (pts[3][0], y_base, pts[3][1]),
                    (pts[2][0], y_base, pts[2][1]),
                    (pts[1][0], y_base, pts[1][1]),
                    (pts[0][0], y_base, pts[0][1]),
                    (0.0, 0.0), (1.0, 0.0), (1.0, 1.0), (0.0, 1.0),
                    (0.0, -1.0, 0.0),
                )
                added += 2
            else:
                for ia, ib, ic in tris:
                    ax, az = pts[ia]
                    bx, bz = pts[ib]
                    cx, cz = pts[ic]
                    self.add_tri(
                        rm,
                        (ax, y_base, az),
                        (cx, y_base, cz),
                        (bx, y_base, bz),
                        (ax * 0.25, az * 0.25),
                        (cx * 0.25, cz * 0.25),
                        (bx * 0.25, bz * 0.25),
                        (0.0, -1.0, 0.0),
                    )
                    added += 1

        # LOD2 rooftop mechanical penthouse / tower setback crown
        if add_crown and height >= 0.26 and n >= 4:
            cx = sum(p[0] for p in pts) / n
            cz = sum(p[1] for p in pts) / n
            span_x = max(p[0] for p in pts) - min(p[0] for p in pts)
            span_z = max(p[1] for p in pts) - min(p[1] for p in pts)
            if span_x >= 0.14 and span_z >= 0.14:
                hx = min(0.28, span_x * 0.24)
                hz = min(0.28, span_z * 0.24)
                ch = min(0.08, height * 0.12)
                self.add_box(rm, cx, y_top, cz, hx, ch, hz, roof_mat=rm)
                added += 10
        return added

    def add_flat_polygon(
        self,
        raw_pts_xz: list[tuple[float, float]],
        sample_y: Callable[[float, float], float],
        mat: str,
        y_offset: float = 0.0,
        uv_scale: float = 0.05,
    ) -> int:
        pts, tris = triangulate_polygon_xz(raw_pts_xz)
        if not tris:
            return 0
        for ia, ib, ic in tris:
            ax, az = pts[ia]
            bx, bz = pts[ib]
            cx, cz = pts[ic]
            p0 = (ax, sample_y(ax, az) + y_offset, az)
            p1 = (bx, sample_y(bx, bz) + y_offset, bz)
            p2 = (cx, sample_y(cx, cz) + y_offset, cz)
            self.add_tri(
                mat,
                p0,
                p1,
                p2,
                (ax * uv_scale, az * uv_scale),
                (bx * uv_scale, bz * uv_scale),
                (cx * uv_scale, cz * uv_scale),
            )
        return len(tris)

    def write(self, path: pathlib.Path, comment: str = "") -> int:
        path.parent.mkdir(parents=True, exist_ok=True)
        lines: list[str] = []
        if comment:
            lines.append(f"# {comment}")
        lines.append(f"mtllib {self.mtl_filename}")
        for vx, vy, vz in self.verts:
            lines.append(
                f"v {vx:.{self.xz_decimals}f} {vy:.{self.y_decimals}f} {vz:.{self.xz_decimals}f}"
            )
        for u, v in self.uvs:
            lines.append(f"vt {u:.3f} {v:.3f}")
        for nx, ny, nz in self.norms:
            lines.append(f"vn {nx:.2f} {ny:.2f} {nz:.2f}")
        grouped: dict[str, list[list[tuple[int, int, int]]]] = {}
        for mat, face in self.faces:
            grouped.setdefault(mat, []).append(face)
        tri_count = 0
        for mat, flist in grouped.items():
            lines.append(f"usemtl {mat}")
            for face in flist:
                toks = [f"{vi}/{ti}/{ni}" for vi, ti, ni in face]
                lines.append("f " + " ".join(toks))
                tri_count += len(face) - 2
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return tri_count


def point_in_poly_2d(px: float, pz: float, poly: list[tuple[float, float]]) -> bool:
    """Ray-casting 2D point-in-polygon in world XZ (safe abs(dz) guard)."""
    inside = False
    n = len(poly)
    if n < 3:
        return False
    j = n - 1
    for i in range(n):
        x1, z1 = poly[i]
        x2, z2 = poly[j]
        if (z1 > pz) != (z2 > pz):
            dz = z2 - z1
            if abs(dz) > 1e-12 and px < (x2 - x1) * (pz - z1) / dz + x1:
                inside = not inside
        j = i
    return inside
