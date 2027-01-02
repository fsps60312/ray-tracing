"""Wire-checked binary packer for RTW1 manifests and 2 km RTT1 world tiles.

Why: Single Python source of truth matching src/io/world_tile.h, src/io/rtp_loader.h,
     src/io/ground_gen.h, and src/ui/nav_overlay.cpp with struct.calcsize compile guards.
Depends on: Python stdlib (json, math, pathlib, struct, zlib) only.
Used by: tools/world/compile_pbf_tiles.py, tools/world/test_world_pipeline.py.
"""

from __future__ import annotations

import json
import math
import struct
import zlib
from dataclasses import dataclass, field
from pathlib import Path

# Wire format struct layouts (locked 1:1 with C++ static_asserts)
FMT_RTW_HEADER = "<4sIIfIIIIIIIiii2I"
FMT_RTW_DEFAULTS = "<3f6f3f2f4f"
FMT_RTW_TILE_ENTRY = "<iiIIII"
FMT_RTT_HEADER = "<4sIIiiIIIIIII"
FMT_RTT_CHUNK_HDR = "<4sII"
FMT_RTP_BP_COUNTS = "<8I"
FMT_GPU_MATERIAL = "<16f"
FMT_DISK_BLD_HDR = "<4f2iBBH"
FMT_RTG_HEADER = "<4sIII4f6I2I"
FMT_RTG_POLY = "<II"
FMT_RTG_RIVER = "<IIf"
FMT_RTG_ROAD = "<IHBBf"
FMT_RTPL_HDR = "<4sIII"
FMT_RTPL_REC = "<4f3I"

assert struct.calcsize(FMT_RTW_HEADER) == 64
assert struct.calcsize(FMT_RTW_DEFAULTS) == 72
assert struct.calcsize(FMT_RTW_TILE_ENTRY) == 24
assert struct.calcsize(FMT_RTT_HEADER) == 48
assert struct.calcsize(FMT_RTT_CHUNK_HDR) == 12
assert struct.calcsize(FMT_RTP_BP_COUNTS) == 32
assert struct.calcsize(FMT_GPU_MATERIAL) == 64
assert struct.calcsize(FMT_DISK_BLD_HDR) == 28
assert struct.calcsize(FMT_RTG_HEADER) == 64
assert struct.calcsize(FMT_RTG_POLY) == 8
assert struct.calcsize(FMT_RTG_RIVER) == 12
assert struct.calcsize(FMT_RTG_ROAD) == 12
assert struct.calcsize(FMT_RTPL_HDR) == 16
assert struct.calcsize(FMT_RTPL_REC) == 28

RTW_FLAG_COMPRESSED = 1
RTT_FLAG_COMPRESSED = 1
RTG_FLAG_ZLIB = 1

RTW_TILE_FLAG_BLUE = 1 << 0
RTW_TILE_FLAG_RTG = 1 << 1
RTW_TILE_FLAG_RTPL = 1 << 2
RTW_TILE_FLAG_RDNM = 1 << 3


@dataclass
class TileBuilding:
    poly_xz: list[tuple[float, float]]
    y_base: float
    y_top: float
    wall_mat: int
    roof_mat: int
    roof_shape: int = 0
    flags: int = 0
    uv_u: float = 0.45
    uv_v: float = 0.48


@dataclass
class TileRoad:
    pts: list[tuple[float, float]]
    hw_class: int
    width_m: float
    flags: int = 0  # bit0=bridge, bit1=oneway, bit2=has_median


@dataclass
class TileRiver:
    pts: list[tuple[float, float]]
    half_width: float


@dataclass
class TilePlace:
    x0: float
    z0: float
    x1: float
    z1: float
    addr: str
    store: str
    ascii_name: str


@dataclass
class TileRoadAnchor:
    name: str
    hw_class: int
    x: float
    z: float
    tx: float
    tz: float


@dataclass
class TileBuildData:
    tx: int
    tz: int
    buildings: list[TileBuilding] = field(default_factory=list)
    roads: list[TileRoad] = field(default_factory=list)
    parks: list[list[tuple[float, float]]] = field(default_factory=list)
    rivers: list[TileRiver] = field(default_factory=list)
    places: list[TilePlace] = field(default_factory=list)
    road_anchors: list[TileRoadAnchor] = field(default_factory=list)


def clip_segment_to_box(
    x0: float, z0: float, x1: float, z1: float, bmin: float, bmax: float
) -> tuple[float, float, float, float] | None:
    """Liang-Barsky exact 2D segment clip against [bmin, bmax]^2 for shared border vertices."""
    dx = x1 - x0
    dz = z1 - z0
    t0, t1 = 0.0, 1.0
    for p, q in (
        (-dx, x0 - bmin),
        (dx, bmax - x0),
        (-dz, z0 - bmin),
        (dz, bmax - z0),
    ):
        if abs(p) < 1e-12:
            if q < 0.0:
                return None
        else:
            r = q / p
            if p < 0.0:
                if r > t1:
                    return None
                if r > t0:
                    t0 = r
            else:
                if r < t0:
                    return None
                if r < t1:
                    t1 = r
    return (x0 + t0 * dx, z0 + t0 * dz, x0 + t1 * dx, z0 + t1 * dz)


def clip_polyline_to_box(
    pts: list[tuple[float, float]], bmin: float, bmax: float
) -> list[list[tuple[float, float]]]:
    """Clips a polyline cleanly against [bmin, bmax]^2, splitting into contiguous runs."""
    runs: list[list[tuple[float, float]]] = []
    cur: list[tuple[float, float]] = []
    for i in range(len(pts) - 1):
        ax, az = pts[i]
        bx, bz = pts[i + 1]
        seg = clip_segment_to_box(ax, az, bx, bz, bmin, bmax)
        if seg is None:
            if len(cur) >= 2:
                runs.append(cur)
            cur = []
            continue
        cx0, cz0, cx1, cz1 = seg
        if math.hypot(cx1 - cx0, cz1 - cz0) < 1e-4:
            continue
        if not cur:
            cur = [(cx0, cz0), (cx1, cz1)]
        else:
            lx, lz = cur[-1]
            if math.hypot(cx0 - lx, cz0 - lz) < 1e-4:
                cur.append((cx1, cz1))
            else:
                if len(cur) >= 2:
                    runs.append(cur)
                cur = [(cx0, cz0), (cx1, cz1)]
    if len(cur) >= 2:
        runs.append(cur)
    return runs


def pack_rtg1(
    x0: float,
    x1: float,
    z0: float,
    z1: float,
    dem_nx: int,
    dem_nz: int,
    dem_dm: list[int],
    parks: list[list[tuple[float, float]]],
    rivers: list[TileRiver],
    roads: list[TileRoad],
    compress: bool = True,
) -> bytes:
    """Packs an RTG1 vector ground binary matching src/io/ground_gen.cpp."""
    assert len(dem_dm) == dem_nx * dem_nz
    span_x = max(x1 - x0, 1e-6)
    span_z = max(z1 - z0, 1e-6)
    pts_q: list[int] = []

    def push_pts(pts: list[tuple[float, float]]) -> tuple[int, int]:
        off = len(pts_q) // 2
        for px, pz in pts:
            qx = max(0, min(65535, round(((px - x0) / span_x) * 65535.0)))
            qz = max(0, min(65535, round(((pz - z0) / span_z) * 65535.0)))
            pts_q.append(qx)
            pts_q.append(qz)
        return off, len(pts)

    park_recs: list[tuple[int, int]] = []
    for poly in parks:
        if len(poly) >= 3:
            park_recs.append(push_pts(poly))

    river_recs: list[tuple[int, int, float]] = []
    for rv in rivers:
        if len(rv.pts) >= 2:
            off, cnt = push_pts(rv.pts)
            river_recs.append((off, cnt, rv.half_width))

    road_recs: list[tuple[int, int, int, int, float]] = []
    for rd in roads:
        if len(rd.pts) >= 2:
            off, cnt = push_pts(rd.pts[:65535])
            road_recs.append((off, cnt, rd.hw_class, rd.flags, rd.width_m))

    payload = bytearray()
    payload += struct.pack(f"<{len(dem_dm)}H", *(max(0, min(65535, v)) for v in dem_dm))
    for off, cnt in park_recs:
        payload += struct.pack(FMT_RTG_POLY, off, cnt)
    for off, cnt, hw in river_recs:
        payload += struct.pack(FMT_RTG_RIVER, off, cnt, hw)
    for off, cnt, cls, flg, wm in road_recs:
        payload += struct.pack(FMT_RTG_ROAD, off, cnt, cls, flg, wm)
    if pts_q:
        payload += struct.pack(f"<{len(pts_q)}H", *pts_q)

    raw_bytes = bytes(payload)
    body = zlib.compress(raw_bytes, 6) if compress else raw_bytes
    hdr = struct.pack(
        FMT_RTG_HEADER,
        b"RTG1",
        1,
        RTG_FLAG_ZLIB if compress else 0,
        len(raw_bytes),
        x0,
        x1,
        z0,
        z1,
        dem_nx,
        dem_nz,
        len(park_recs),
        len(river_recs),
        len(road_recs),
        len(pts_q) // 2,
        0,
        0,
    )
    return hdr + body


def pack_rtpl(places: list[TilePlace]) -> bytes:
    """Packs an RTPL place/address index matching PlaceIndex::load_from_rtpl."""
    if not places:
        return b""
    pool = bytearray(b"\x00")
    str_map: dict[str, int] = {"": 0}

    def add_str(s: str) -> int:
        if not s:
            return 0
        off = str_map.get(s)
        if off is None:
            off = len(pool)
            pool.extend(s.encode("utf-8"))
            pool.append(0)
            str_map[s] = off
        return off

    recs = bytearray()
    for pl in places:
        recs += struct.pack(
            FMT_RTPL_REC,
            pl.x0,
            pl.z0,
            pl.x1,
            pl.z1,
            add_str(pl.addr),
            add_str(pl.store),
            add_str(pl.ascii_name),
        )
    hdr = struct.pack(FMT_RTPL_HDR, b"RTPL", 1, len(places), 0)
    return hdr + bytes(recs) + struct.pack("<I", len(pool)) + bytes(pool)


def pack_rdnm_json(anchors: list[TileRoadAnchor]) -> bytes:
    """Packs a version-2 RoadLabelIndex JSON matching src/ui/nav_overlay.cpp."""
    if not anchors:
        return b""
    names: list[list[str]] = []
    name_map: dict[str, int] = {}
    flat_anchors: list[int] = []
    for a in anchors:
        nid = name_map.get(a.name)
        if nid is None:
            nid = len(names)
            names.append([a.name, a.name])
            name_map[a.name] = nid
        flat_anchors.extend([
            nid,
            a.hw_class,
            round(a.x * 100.0),
            round(a.z * 100.0),
            round(a.tx * 100.0),
            round(a.tz * 100.0),
        ])
    return json.dumps({"version": 2, "names": names, "anchors": flat_anchors}, separators=(",", ":")).encode("utf-8")


def pack_blue_chunk(buildings: list[TileBuilding]) -> bytes:
    """Packs an RTT1 'BLUE' chunk matching read_rtp_blueprint_body() in src/io/rtp_loader.cpp."""
    buf = bytearray()
    buf += struct.pack(FMT_RTP_BP_COUNTS, 0, 0, 0, len(buildings), 0, 0, 0, 0)
    for b in buildings:
        pts = b.poly_xz[:65535]
        buf += struct.pack(
            FMT_DISK_BLD_HDR,
            b.y_base,
            b.y_top,
            b.uv_u,
            b.uv_v,
            b.wall_mat,
            b.roof_mat,
            b.roof_shape,
            b.flags,
            len(pts),
        )
        for px, pz in pts:
            buf += struct.pack("<2f", px, pz)
    return bytes(buf)


def write_rtt1(
    path: Path,
    tx: int,
    tz: int,
    blue_bytes: bytes,
    rtg_bytes: bytes,
    rtpl_bytes: bytes,
    rdnm_bytes: bytes,
    bld_count: int,
    compress: bool = True,
) -> tuple[int, int]:
    """Writes a compressed RTT1 tile file and returns (flags_mask, file_size)."""
    chunks: list[tuple[bytes, bytes]] = []
    tflags = 0
    if blue_bytes:
        chunks.append((b"BLUE", blue_bytes))
        tflags |= RTW_TILE_FLAG_BLUE
    if rtg_bytes:
        chunks.append((b"RTG1", rtg_bytes))
        tflags |= RTW_TILE_FLAG_RTG
    if rtpl_bytes:
        chunks.append((b"RTPL", rtpl_bytes))
        tflags |= RTW_TILE_FLAG_RTPL
    if rdnm_bytes:
        chunks.append((b"RDNM", rdnm_bytes))
        tflags |= RTW_TILE_FLAG_RDNM

    raw = bytearray()
    for tag, data in chunks:
        raw += struct.pack(FMT_RTT_CHUNK_HDR, tag, len(data), 0)
        raw += data
    raw_bytes = bytes(raw)
    body = zlib.compress(raw_bytes, 6) if compress else raw_bytes
    hdr = struct.pack(
        FMT_RTT_HEADER,
        b"RTT1",
        1,
        RTT_FLAG_COMPRESSED if compress else 0,
        tx,
        tz,
        len(chunks),
        len(raw_bytes),
        bld_count,
        0,
        0,
        0,
        0,
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    blob = hdr + body
    path.write_bytes(blob)
    return tflags, len(blob)


def pack_gpu_material(
    albedo: tuple[float, float, float],
    mat_type: float = 0.0,
    roughness: float = 0.85,
    ior: float = 1.5,
    emission: float = 0.0,
    tex_flags: float = 0.0,
    tex_rect: tuple[float, float, float, float] = (0.0, 0.0, 0.0, 0.0),
) -> bytes:
    return struct.pack(
        FMT_GPU_MATERIAL,
        albedo[0], albedo[1], albedo[2], mat_type,
        roughness, ior, emission, tex_flags,
        tex_rect[0], tex_rect[1], tex_rect[2], tex_rect[3],
        0.0, 0.0, 0.0, 0.0,
    )


def write_rtw1(
    path: Path,
    tile_entries: list[tuple[int, int, int, int, int]],  # (tx, tz, flags, file_size, bld_count)
    materials: list[bytes],
    atlas_w: int,
    atlas_h: int,
    atlas_rgba: bytes,
    defaults: tuple,
    ground_mat_index: int = 0,
    default_origin: tuple[int, int] = (0, 0),
    macro_rtg_bytes: bytes = b"",
) -> int:
    """Writes an RTW1 world manifest matching load_rtw_bytes() in src/io/world_tile.cpp."""
    assert len(atlas_rgba) == atlas_w * atlas_h * 4
    payload = bytearray()
    payload += struct.pack(FMT_RTW_DEFAULTS, *defaults)
    for m in materials:
        assert len(m) == 64
        payload += m
    if macro_rtg_bytes:
        payload += struct.pack(FMT_RTT_CHUNK_HDR, b"MRTG", len(macro_rtg_bytes), 0)
        payload += macro_rtg_bytes

    sorted_entries = sorted(tile_entries, key=lambda e: (e[1], e[0]))
    entries_bin = bytearray()
    for tx, tz, flg, fsz, bc in sorted_entries:
        entries_bin += struct.pack(FMT_RTW_TILE_ENTRY, tx, tz, flg, fsz, bc, 0)

    hdr = struct.pack(
        FMT_RTW_HEADER,
        b"RTW1",
        1,
        0,  # uncompressed atlas + payload (keeps zero-dep PNG encoder optional & fast)
        20.0,
        len(sorted_entries),
        len(materials),
        0,
        atlas_w,
        atlas_h,
        len(atlas_rgba),
        len(payload),
        ground_mat_index,
        default_origin[0],
        default_origin[1],
        0,
        0,
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    blob = hdr + bytes(entries_bin) + atlas_rgba + bytes(payload)
    path.write_bytes(blob)
    return len(blob)
