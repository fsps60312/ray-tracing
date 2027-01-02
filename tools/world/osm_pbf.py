"""Zero-dependency Python stdlib OpenStreetMap .osm.pbf reader & writer.

Why: Eliminates Overpass API rate limits and external protobuf/osmium dependencies when
     compiling regional or island-scale OSM extracts into 2 km RTT1 tiles in O(block) RAM.
Depends on: Python stdlib (struct, zlib) only.
Used by: tools/world/compile_pbf_tiles.py, tools/world/test_world_pipeline.py.
"""

from __future__ import annotations

import struct
import zlib
from pathlib import Path
from typing import BinaryIO, Iterator


# --- Minimal Protobuf wire codec (KISS: only varint, zigzag, bytes/string, packed) ---

def _encode_varint(val: int) -> bytes:
    if val < 0:
        val &= (1 << 64) - 1
    out = bytearray()
    while True:
        b = val & 0x7F
        val >>= 7
        if val:
            out.append(b | 0x80)
        else:
            out.append(b)
            return bytes(out)


def _encode_zigzag(val: int) -> int:
    return (val << 1) ^ (val >> 63)


def _decode_zigzag(val: int) -> int:
    return (val >> 1) ^ -(val & 1)


def _decode_varint(buf: memoryview, pos: int) -> tuple[int, int]:
    shift = 0
    val = 0
    n = len(buf)
    while pos < n:
        b = buf[pos]
        pos += 1
        val |= (b & 0x7F) << shift
        if not (b & 0x80):
            return val, pos
        shift += 7
        if shift > 64:
            raise ValueError("Corrupt protobuf varint (> 64 bits)")
    raise ValueError("Truncated protobuf varint")


def _iter_pb_fields(data: bytes | memoryview) -> Iterator[tuple[int, int, int | memoryview]]:
    mv = memoryview(data)
    pos = 0
    n = len(mv)
    while pos < n:
        tag, pos = _decode_varint(mv, pos)
        field_num = tag >> 3
        wire_type = tag & 7
        if wire_type == 0:
            v, pos = _decode_varint(mv, pos)
            yield field_num, 0, v
        elif wire_type == 2:
            ln, pos = _decode_varint(mv, pos)
            if pos + ln > n:
                raise ValueError("Truncated length-delimited protobuf field")
            yield field_num, 2, mv[pos : pos + ln]
            pos += ln
        elif wire_type == 1:
            if pos + 8 > n:
                raise ValueError("Truncated 64-bit protobuf field")
            yield field_num, 1, mv[pos : pos + 8]
            pos += 8
        elif wire_type == 5:
            if pos + 4 > n:
                raise ValueError("Truncated 32-bit protobuf field")
            yield field_num, 5, mv[pos : pos + 4]
            pos += 4
        else:
            raise ValueError(f"Unsupported protobuf wire type {wire_type}")


def _decode_packed_varints(mv: memoryview) -> list[int]:
    out: list[int] = []
    pos = 0
    n = len(mv)
    while pos < n:
        v, pos = _decode_varint(mv, pos)
        out.append(v)
    return out


def _pb_varint(field_num: int, val: int) -> bytes:
    return _encode_varint((field_num << 3) | 0) + _encode_varint(val)


def _pb_bytes(field_num: int, payload: bytes) -> bytes:
    return _encode_varint((field_num << 3) | 2) + _encode_varint(len(payload)) + payload


def _pb_packed_varints(field_num: int, vals: list[int], zigzag: bool = False) -> bytes:
    if not vals:
        return b""
    buf = bytearray()
    for v in vals:
        buf += _encode_varint(_encode_zigzag(v) if zigzag else v)
    return _pb_bytes(field_num, bytes(buf))


# --- OSM PBF Reader ---

def _decode_blob(blob_bytes: memoryview) -> bytes:
    raw: bytes | None = None
    zlib_data: bytes | None = None
    for fnum, wtype, val in _iter_pb_fields(blob_bytes):
        if fnum == 1 and wtype == 2:
            raw = bytes(val)  # type: ignore[arg-type]
        elif fnum == 3 and wtype == 2:
            zlib_data = bytes(val)  # type: ignore[arg-type]
    if raw is not None:
        return raw
    if zlib_data is not None:
        return zlib.decompress(zlib_data)
    raise ValueError("Unsupported or empty OSM PBF Blob (expected raw or zlib_data)")


def _decode_string_table(mv: memoryview) -> list[str]:
    strings: list[str] = []
    for fnum, wtype, val in _iter_pb_fields(mv):
        if fnum == 1 and wtype == 2:
            strings.append(bytes(val).decode("utf-8", errors="replace"))  # type: ignore[arg-type]
    return strings


def _iter_primitive_block(block_bytes: bytes) -> Iterator[tuple]:
    strings: list[str] = []
    groups: list[memoryview] = []
    granularity = 100
    lat_offset = 0
    lon_offset = 0

    for fnum, wtype, val in _iter_pb_fields(block_bytes):
        if fnum == 1 and wtype == 2:
            strings = _decode_string_table(val)  # type: ignore[arg-type]
        elif fnum == 2 and wtype == 2:
            groups.append(val)  # type: ignore[arg-type]
        elif fnum == 17 and wtype == 0:
            granularity = int(val)  # type: ignore[arg-type]
        elif fnum == 19 and wtype == 0:
            lat_offset = int(val)  # type: ignore[arg-type]
        elif fnum == 20 and wtype == 0:
            lon_offset = int(val)  # type: ignore[arg-type]

    scale = 1e-9

    for grp in groups:
        for fnum, wtype, val in _iter_pb_fields(grp):
            if wtype != 2:
                continue
            mv: memoryview = val  # type: ignore[assignment]
            if fnum == 1:
                # Standard Node
                nid = 0
                keys: list[int] = []
                vals: list[int] = []
                lat_q = 0
                lon_q = 0
                for nf, nw, nv in _iter_pb_fields(mv):
                    if nf == 1 and nw == 0:
                        nid = _decode_zigzag(int(nv))  # type: ignore[arg-type]
                    elif nf == 2 and nw == 2:
                        keys.extend(_decode_packed_varints(nv))  # type: ignore[arg-type]
                    elif nf == 3 and nw == 2:
                        vals.extend(_decode_packed_varints(nv))  # type: ignore[arg-type]
                    elif nf == 8 and nw == 0:
                        lat_q = _decode_zigzag(int(nv))  # type: ignore[arg-type]
                    elif nf == 9 and nw == 0:
                        lon_q = _decode_zigzag(int(nv))  # type: ignore[arg-type]
                tags = {strings[k]: strings[v] for k, v in zip(keys, vals) if k < len(strings) and v < len(strings)}
                lat = scale * (lat_offset + granularity * lat_q)
                lon = scale * (lon_offset + granularity * lon_q)
                yield ("node", nid, lat, lon, tags)

            elif fnum == 2:
                # DenseNodes (delta-coded id, lat, lon, flat keys_vals separated by 0)
                ids: list[int] = []
                lats: list[int] = []
                lons: list[int] = []
                kvs: list[int] = []
                for df, dw, dv in _iter_pb_fields(mv):
                    if dw != 2:
                        continue
                    if df == 1:
                        ids = _decode_packed_varints(dv)  # type: ignore[arg-type]
                    elif df == 8:
                        lats = _decode_packed_varints(dv)  # type: ignore[arg-type]
                    elif df == 9:
                        lons = _decode_packed_varints(dv)  # type: ignore[arg-type]
                    elif df == 10:
                        kvs = _decode_packed_varints(dv)  # type: ignore[arg-type]
                cur_id = 0
                cur_lat = 0
                cur_lon = 0
                kv_i = 0
                kv_n = len(kvs)
                for did, dlat, dlon in zip(ids, lats, lons):
                    cur_id += _decode_zigzag(did)
                    cur_lat += _decode_zigzag(dlat)
                    cur_lon += _decode_zigzag(dlon)
                    tags = {}
                    while kv_i < kv_n:
                        k_sid = kvs[kv_i]
                        kv_i += 1
                        if k_sid == 0:
                            break
                        if kv_i < kv_n:
                            v_sid = kvs[kv_i]
                            kv_i += 1
                            if k_sid < len(strings) and v_sid < len(strings):
                                tags[strings[k_sid]] = strings[v_sid]
                    lat = scale * (lat_offset + granularity * cur_lat)
                    lon = scale * (lon_offset + granularity * cur_lon)
                    yield ("node", cur_id, lat, lon, tags)

            elif fnum == 3:
                # Way (delta-coded node refs)
                wid = 0
                keys = []
                vals = []
                raw_refs: list[int] = []
                for wf, ww, wv in _iter_pb_fields(mv):
                    if wf == 1 and ww == 0:
                        wid = int(wv)  # type: ignore[arg-type]
                    elif wf == 2 and ww == 2:
                        keys.extend(_decode_packed_varints(wv))  # type: ignore[arg-type]
                    elif wf == 3 and ww == 2:
                        vals.extend(_decode_packed_varints(wv))  # type: ignore[arg-type]
                    elif wf == 8 and ww == 2:
                        raw_refs.extend(_decode_packed_varints(wv))  # type: ignore[arg-type]
                refs: list[int] = []
                cur_ref = 0
                for dr in raw_refs:
                    cur_ref += _decode_zigzag(dr)
                    refs.append(cur_ref)
                tags = {strings[k]: strings[v] for k, v in zip(keys, vals) if k < len(strings) and v < len(strings)}
                yield ("way", wid, refs, tags)

            elif fnum == 4:
                # Relation
                rid = 0
                keys = []
                vals = []
                roles: list[int] = []
                memids_d: list[int] = []
                types: list[int] = []
                for rf, rw, rv in _iter_pb_fields(mv):
                    if rf == 1 and rw == 0:
                        rid = int(rv)  # type: ignore[arg-type]
                    elif rf == 2 and rw == 2:
                        keys.extend(_decode_packed_varints(rv))  # type: ignore[arg-type]
                    elif rf == 3 and rw == 2:
                        vals.extend(_decode_packed_varints(rv))  # type: ignore[arg-type]
                    elif rf == 8 and rw == 2:
                        roles.extend(_decode_packed_varints(rv))  # type: ignore[arg-type]
                    elif rf == 9 and rw == 2:
                        memids_d.extend(_decode_packed_varints(rv))  # type: ignore[arg-type]
                    elif rf == 10 and rw == 2:
                        types.extend(_decode_packed_varints(rv))  # type: ignore[arg-type]
                members: list[tuple[int, int, str]] = []
                cur_mid = 0
                for r_sid, dm, mtype in zip(roles, memids_d, types):
                    cur_mid += _decode_zigzag(dm)
                    role = strings[r_sid] if r_sid < len(strings) else ""
                    members.append((mtype, cur_mid, role))
                tags = {strings[k]: strings[v] for k, v in zip(keys, vals) if k < len(strings) and v < len(strings)}
                yield ("relation", rid, members, tags)


def iter_pbf_elements(path: str | Path) -> Iterator[tuple]:
    """Streams OSM elements ('node'|'way'|'relation', ...) from a .osm.pbf file in O(block) RAM."""
    with open(path, "rb") as fp:
        while True:
            hdr_len_bytes = fp.read(4)
            if not hdr_len_bytes:
                break
            if len(hdr_len_bytes) < 4:
                raise ValueError("Truncated BlobHeader length prefix")
            hdr_len = struct.unpack(">I", hdr_len_bytes)[0]
            if hdr_len > 65536:
                raise ValueError(f"Oversized BlobHeader ({hdr_len} bytes)")
            hdr_raw = fp.read(hdr_len)
            if len(hdr_raw) < hdr_len:
                raise ValueError("Truncated BlobHeader")
            btype = ""
            datasize = 0
            for fnum, wtype, val in _iter_pb_fields(hdr_raw):
                if fnum == 1 and wtype == 2:
                    btype = bytes(val).decode("utf-8", errors="replace")  # type: ignore[arg-type]
                elif fnum == 3 and wtype == 0:
                    datasize = int(val)  # type: ignore[arg-type]
            if datasize > 64 * 1024 * 1024:
                raise ValueError(f"Oversized Blob ({datasize} bytes)")
            blob_raw = fp.read(datasize)
            if len(blob_raw) < datasize:
                raise ValueError("Truncated Blob payload")
            if btype == "OSMData":
                raw_block = _decode_blob(memoryview(blob_raw))
                yield from _iter_primitive_block(raw_block)


# --- OSM PBF Writer (for deterministic fixtures & testing) ---

def _write_pbf_blob(fp: BinaryIO, btype: str, raw_payload: bytes, compress: bool = True) -> None:
    if compress:
        comp = zlib.compress(raw_payload, 6)
        blob = _pb_varint(2, len(raw_payload)) + _pb_bytes(3, comp)
    else:
        blob = _pb_bytes(1, raw_payload)
    hdr = _pb_bytes(1, btype.encode("utf-8")) + _pb_varint(3, len(blob))
    fp.write(struct.pack(">I", len(hdr)))
    fp.write(hdr)
    fp.write(blob)


def write_pbf(
    path: str | Path,
    nodes: list[tuple[int, float, float, dict[str, str]]],
    ways: list[tuple[int, list[int], dict[str, str]]],
    relations: list[tuple[int, list[tuple[int, int, str]], dict[str, str]]] | None = None,
    compress: bool = True,
) -> None:
    """Writes a standard zlib-compressed .osm.pbf file readable by osmium/osmtogeojson/iter_pbf_elements."""
    st_list: list[str] = [""]
    st_map: dict[str, int] = {"": 0}

    def sid(s: str) -> int:
        idx = st_map.get(s)
        if idx is None:
            idx = len(st_list)
            st_list.append(s)
            st_map[s] = idx
        return idx

    gran = 100
    groups_pb = bytearray()

    if nodes:
        d_ids: list[int] = []
        d_lats: list[int] = []
        d_lons: list[int] = []
        d_kvs: list[int] = []
        prev_id = 0
        prev_lat = 0
        prev_lon = 0
        for nid, lat, lon, tags in nodes:
            lq = round(lat * 1e9 / gran)
            oq = round(lon * 1e9 / gran)
            d_ids.append(nid - prev_id)
            d_lats.append(lq - prev_lat)
            d_lons.append(oq - prev_lon)
            prev_id, prev_lat, prev_lon = nid, lq, oq
            for k, v in tags.items():
                d_kvs.append(sid(k))
                d_kvs.append(sid(v))
            d_kvs.append(0)
        dense_pb = (
            _pb_packed_varints(1, d_ids, zigzag=True)
            + _pb_packed_varints(8, d_lats, zigzag=True)
            + _pb_packed_varints(9, d_lons, zigzag=True)
            + _pb_packed_varints(10, d_kvs, zigzag=False)
        )
        groups_pb += _pb_bytes(2, _pb_bytes(2, dense_pb))

    if ways:
        grp_body = bytearray()
        for wid, refs, tags in ways:
            k_ids = [sid(k) for k in tags.keys()]
            v_ids = [sid(v) for v in tags.values()]
            d_refs: list[int] = []
            prev_r = 0
            for r in refs:
                d_refs.append(r - prev_r)
                prev_r = r
            w_pb = (
                _pb_varint(1, wid)
                + _pb_packed_varints(2, k_ids)
                + _pb_packed_varints(3, v_ids)
                + _pb_packed_varints(8, d_refs, zigzag=True)
            )
            grp_body += _pb_bytes(3, w_pb)
        groups_pb += _pb_bytes(2, bytes(grp_body))

    if relations:
        grp_body = bytearray()
        for rid, members, tags in relations:
            k_ids = [sid(k) for k in tags.keys()]
            v_ids = [sid(v) for v in tags.values()]
            r_roles = [sid(role) for _, _, role in members]
            r_types = [mtype for mtype, _, _ in members]
            d_mids: list[int] = []
            prev_m = 0
            for _, mid, _ in members:
                d_mids.append(mid - prev_m)
                prev_m = mid
            r_pb = (
                _pb_varint(1, rid)
                + _pb_packed_varints(2, k_ids)
                + _pb_packed_varints(3, v_ids)
                + _pb_packed_varints(8, r_roles)
                + _pb_packed_varints(9, d_mids, zigzag=True)
                + _pb_packed_varints(10, r_types)
            )
            grp_body += _pb_bytes(4, r_pb)
        groups_pb += _pb_bytes(2, bytes(grp_body))

    st_pb = b"".join(_pb_bytes(1, s.encode("utf-8")) for s in st_list)
    prim_block = _pb_bytes(1, st_pb) + bytes(groups_pb) + _pb_varint(17, gran)

    header_block = (
        _pb_bytes(4, b"OsmSchema-V0.6")
        + _pb_bytes(4, b"DenseNodes")
        + _pb_bytes(16, b"ray-tracing/tools/world/osm_pbf.py")
    )

    with open(path, "wb") as fp:
        _write_pbf_blob(fp, "OSMHeader", header_block, compress=compress)
        _write_pbf_blob(fp, "OSMData", prim_block, compress=compress)
