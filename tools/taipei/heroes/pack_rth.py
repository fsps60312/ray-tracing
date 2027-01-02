#!/usr/bin/env python3
"""Zero-dependency RTH1 binary packer for streamable hero buildings.

Wire format (1:1 parity with `src/io/hero_loader.h`):
  - RthHeader (48 B): <4sIIII3f3fII
      magic = b"RTH1", version = 1,
      flags: bit0 = zlib-compressed payload, bit1 = u32 triangle indices
  - Payload (raw or zlib): repeated `lod_count` times (LOD0 finest, optional LOD1):
      - RthLodHdr (16 B): <IIII (vert_count, tri_count, bvh_count, reserved=0)
      - RthVertex[vert_count] (16 B each): <HHHbbbbhh (quantized pos, int8 normal*127, int16 uv*512)
      - RthTri16[tri_count] (8 B each): <HHHh  OR  RthTri32[tri_count] (16 B each): <IIIi
      - GpuBvhNode[bvh_count] (32 B each, optional; 0 => runtime builds BLAS BVH)

Why: Cuts hero asset transfers ~15-25x vs ASCII OBJ so 500+ heroes stream lazily over HTTP/disk.
Depends on: Python stdlib only (`argparse`, `dataclasses`, `math`, `pathlib`, `struct`, `zlib`).
Used by: tools/taipei/heroes/validate.py, hero asset build pipeline.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
import math
import pathlib
import struct
import zlib

_HDR_FMT = "<4sIIII3f3fI"
_LOD_FMT = "<IIII"
_VTX_FMT = "<HHHHbbbbhh"
_TRI16_FMT = "<HHHh"
_TRI32_FMT = "<IIIi"

assert struct.calcsize(_HDR_FMT) == 48
assert struct.calcsize(_LOD_FMT) == 16
assert struct.calcsize(_VTX_FMT) == 16
assert struct.calcsize(_TRI16_FMT) == 8
assert struct.calcsize(_TRI32_FMT) == 16

RTH_FLAG_ZLIB = 1 << 0
RTH_FLAG_U32_IDX = 1 << 1


@dataclass(slots=True)
class LodMeshInput:
    """Indexed triangle mesh for a single hero LOD level."""

    positions: list[tuple[float, float, float]]
    normals: list[tuple[float, float, float]]
    uvs: list[tuple[float, float]]
    triangles: list[tuple[int, int, int, int]]  # (i0, i1, i2, mat_idx)


def _clamp(v: float, lo: float, hi: float) -> float:
    return lo if v < lo else (hi if v > hi else v)


def _quant_u16(v: float, lo: float, span: float) -> int:
    if span <= 1e-12:
        return 0
    return int(round(_clamp((v - lo) / span, 0.0, 1.0) * 65535.0))


def _quant_i8_norm(v: float) -> int:
    return int(round(_clamp(v, -1.0, 1.0) * 127.0))


def _quant_i16_uv(v: float) -> int:
    return int(round(_clamp(v * 512.0, -32767.0, 32767.0)))


def pack_rth_bytes(
    hero_id: int,
    lods: list[LodMeshInput],
    *,
    compress: bool = True,
) -> bytes:
    """Packs 1 or 2 indexed LOD meshes into an RTH1 binary buffer."""
    if not (1 <= hero_id <= 65535):
        raise ValueError(f"hero_id {hero_id} out of range 1..65535")
    if not (1 <= len(lods) <= 2):
        raise ValueError("RTH1 requires 1 or 2 LOD levels")

    mn = [1e30, 1e30, 1e30]
    mx = [-1e30, -1e30, -1e30]
    use_u32 = False
    for lod in lods:
        if not lod.positions or not lod.triangles:
            raise ValueError("Each LOD must have at least 1 vertex and 1 triangle")
        if len(lod.normals) != len(lod.positions) or len(lod.uvs) != len(lod.positions):
            raise ValueError("positions, normals, and uvs must have identical lengths")
        if len(lod.positions) > 65535:
            use_u32 = True
        for _, _, _, mat_idx in lod.triangles:
            if mat_idx < -32768 or mat_idx > 32767:
                use_u32 = True
        for px, py, pz in lod.positions:
            if px < mn[0]: mn[0] = px
            if py < mn[1]: mn[1] = py
            if pz < mn[2]: mn[2] = pz
            if px > mx[0]: mx[0] = px
            if py > mx[1]: mx[1] = py
            if pz > mx[2]: mx[2] = pz

    span = [max(1e-6, mx[i] - mn[i]) for i in range(3)]
    payload = bytearray()
    tri_packer = struct.Struct(_TRI32_FMT if use_u32 else _TRI16_FMT)
    vtx_packer = struct.Struct(_VTX_FMT)

    for lod in lods:
        nv = len(lod.positions)
        nt = len(lod.triangles)
        payload += struct.pack(_LOD_FMT, nv, nt, 0, 0)
        for (px, py, pz), (nx, ny, nz), (u, v) in zip(lod.positions, lod.normals, lod.uvs):
            nl = math.sqrt(nx * nx + ny * ny + nz * nz)
            if nl > 1e-8:
                nx, ny, nz = nx / nl, ny / nl, nz / nl
            else:
                # Preserve (0,0,0) sentinel so C++ load_rth_bytes computes exact geometric face normals.
                nx, ny, nz = 0.0, 0.0, 0.0
            payload += vtx_packer.pack(
                _quant_u16(px, mn[0], span[0]),
                _quant_u16(py, mn[1], span[1]),
                _quant_u16(pz, mn[2], span[2]),
                0,
                _quant_i8_norm(nx),
                _quant_i8_norm(ny),
                _quant_i8_norm(nz),
                0,
                _quant_i16_uv(u),
                _quant_i16_uv(v),
            )
        for i0, i1, i2, mat_idx in lod.triangles:
            if not (0 <= i0 < nv and 0 <= i1 < nv and 0 <= i2 < nv):
                raise ValueError(f"Triangle index ({i0},{i1},{i2}) out of range 0..{nv-1}")
            payload += tri_packer.pack(i0, i1, i2, mat_idx)

    raw_bytes = bytes(payload)
    flags = RTH_FLAG_U32_IDX if use_u32 else 0
    if compress:
        body = zlib.compress(raw_bytes, level=6)
        flags |= RTH_FLAG_ZLIB
    else:
        body = raw_bytes

    hdr = struct.pack(
        _HDR_FMT,
        b"RTH1",
        1,
        flags,
        hero_id,
        len(lods),
        mn[0], mn[1], mn[2],
        mx[0], mx[1], mx[2],
        len(raw_bytes),
    )
    return hdr + body


def read_rth_header(data: bytes) -> dict[str, object]:
    """Parses and validates an RTH1 header (48 bytes)."""
    if len(data) < 48:
        raise ValueError("Truncated RTH1 header")
    magic, version, flags, hero_id, lod_count, bx0, by0, bz0, bx1, by1, bz1, raw_sz = struct.unpack(
        _HDR_FMT, data[:48]
    )
    if magic != b"RTH1" or version != 1:
        raise ValueError(f"Unsupported RTH header magic={magic!r} version={version}")
    return {
        "magic": magic,
        "version": version,
        "flags": flags,
        "hero_id": hero_id,
        "lod_count": lod_count,
        "bmin": (bx0, by0, bz0),
        "bmax": (bx1, by1, bz1),
        "payload_raw_size": raw_sz,
    }


def _parse_obj_to_lod(obj_path: pathlib.Path, mat_map: dict[str, int] | None = None) -> LodMeshInput:
    raw_v: list[tuple[float, float, float]] = []
    raw_vt: list[tuple[float, float]] = []
    raw_vn: list[tuple[float, float, float]] = []

    out_pos: list[tuple[float, float, float]] = []
    out_nrm: list[tuple[float, float, float]] = []
    out_uv: list[tuple[float, float]] = []
    out_tris: list[tuple[int, int, int, int]] = []
    vtx_dedup: dict[tuple[int, int, int], int] = {}

    cur_mat = 0
    for line in obj_path.read_text(encoding="utf-8", errors="ignore").splitlines():
        s = line.strip()
        if not s or s.startswith("#"):
            continue
        parts = s.split()
        cmd = parts[0]
        if cmd == "v" and len(parts) >= 4:
            raw_v.append((float(parts[1]), float(parts[2]), float(parts[3])))
        elif cmd == "vt" and len(parts) >= 3:
            raw_vt.append((float(parts[1]), float(parts[2])))
        elif cmd == "vn" and len(parts) >= 4:
            raw_vn.append((float(parts[1]), float(parts[2]), float(parts[3])))
        elif cmd == "usemtl" and len(parts) >= 2:
            if mat_map is not None:
                cur_mat = int(mat_map.get(parts[1], 0))
        elif cmd == "f" and len(parts) >= 4:
            face_idxs: list[int] = []
            for tok in parts[1:]:
                comps = tok.split("/")
                vi = int(comps[0])
                vi = (vi - 1) if vi > 0 else (len(raw_v) + vi)
                ti = -1
                if len(comps) >= 2 and comps[1]:
                    ti = int(comps[1])
                    ti = (ti - 1) if ti > 0 else (len(raw_vt) + ti)
                ni = -1
                if len(comps) >= 3 and comps[2]:
                    ni = int(comps[2])
                    ni = (ni - 1) if ni > 0 else (len(raw_vn) + ni)
                key = (vi, ti, ni)
                idx = vtx_dedup.get(key)
                if idx is None:
                    idx = len(out_pos)
                    vtx_dedup[key] = idx
                    out_pos.append(raw_v[vi])
                    out_uv.append(raw_vt[ti] if 0 <= ti < len(raw_vt) else (0.0, 0.0))
                    out_nrm.append(raw_vn[ni] if 0 <= ni < len(raw_vn) else (0.0, 0.0, 0.0))
                face_idxs.append(idx)
            for k in range(1, len(face_idxs) - 1):
                out_tris.append((face_idxs[0], face_idxs[k], face_idxs[k + 1], cur_mat))

    return LodMeshInput(positions=out_pos, normals=out_nrm, uvs=out_uv, triangles=out_tris)


def pack_rth_from_obj(
    hero_id: int,
    lod0_obj: pathlib.Path,
    lod1_obj: pathlib.Path | None = None,
    mat_map: dict[str, int] | None = None,
    *,
    compress: bool = True,
) -> bytes:
    lods = [_parse_obj_to_lod(lod0_obj, mat_map)]
    if lod1_obj is not None:
        lods.append(_parse_obj_to_lod(lod1_obj, mat_map))
    return pack_rth_bytes(hero_id, lods, compress=compress)


def write_rth_file(out_path: pathlib.Path, data: bytes) -> None:
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(data)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Pack Wavefront OBJ hero LOD(s) into compact RTH1 binary.")
    ap.add_argument("--hero-id", type=int, required=True, help="Unique hero ID (1..65535)")
    ap.add_argument("--lod0", type=pathlib.Path, required=True, help="LOD0 Wavefront OBJ path")
    ap.add_argument("--lod1", type=pathlib.Path, default=None, help="Optional LOD1 Wavefront OBJ path")
    ap.add_argument("--out", type=pathlib.Path, required=True, help="Output .rth file path")
    ap.add_argument("--no-compress", action="store_true", help="Disable zlib compression")
    args = ap.parse_args(argv)
    blob = pack_rth_from_obj(args.hero_id, args.lod0, args.lod1, compress=not args.no_compress)
    write_rth_file(args.out, blob)
    hdr = read_rth_header(blob)
    print(f"[pack_rth] Wrote {args.out} ({len(blob)} B, raw={hdr['payload_raw_size']} B, lods={hdr['lod_count']})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
