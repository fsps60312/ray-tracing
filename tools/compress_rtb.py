#!/usr/bin/env python3
"""Compress a raw flags=0 RTB1 scene file (parallel PNG atlas + RFC 1950 chunked zlib payload)."""

from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
import os
import pathlib
import struct
import sys
import tempfile
import zlib

_TOOLS_DIR = str(pathlib.Path(__file__).resolve().parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from png_util import encode_png_rgba

HEADER_FMT = "<4sIII3f4f2f3f2f5I3I2I"
HEADER_SIZE = struct.calcsize(HEADER_FMT)
assert HEADER_SIZE == 112

RTP_HEADER_FMT = "<4sIII3f4f2f3f2f9I8Ii"
RTP_HEADER_SIZE = struct.calcsize(RTP_HEADER_FMT)
assert RTP_HEADER_SIZE == 144


def _compress_chunk(
    mv: memoryview,
    start: int,
    end: int,
    level: int,
    is_last: bool,
) -> bytes:
    """Compress one raw-deflate block seeded with prior 32 KB sliding window (pigz-style)."""
    if start > 0:
        zdict = bytes(mv[max(0, start - 32768) : start])
        co = zlib.compressobj(level=level, method=zlib.DEFLATED, wbits=-15, zdict=zdict)
    else:
        co = zlib.compressobj(level=level, method=zlib.DEFLATED, wbits=-15)
    flush_mode = zlib.Z_FINISH if is_last else zlib.Z_FULL_FLUSH
    return co.compress(mv[start:end]) + co.flush(flush_mode)


def _zlib_header(level: int) -> bytes:
    cmf = 0x78
    flevel = 0 if level <= 1 else (1 if level <= 5 else (2 if level <= 6 else 3))
    flg = flevel << 6
    rem = (cmf * 256 + flg) % 31
    if rem:
        flg += 31 - rem
    return bytes((cmf, flg))


def compress_zlib_parallel(raw: bytes, level: int = 6, workers: int | None = None) -> bytes:
    """Produce a standard RFC 1950 zlib stream using ThreadPoolExecutor (GIL released in zlib)."""
    n_workers = workers if workers is not None else max(1, os.cpu_count() or 1)
    total = len(raw)
    if n_workers <= 1 or total < 2 * 1024 * 1024:
        return zlib.compress(raw, level=level)

    chunk_size = max(2 * 1024 * 1024, (total + n_workers * 2 - 1) // (n_workers * 2))
    ranges: list[tuple[int, int]] = []
    pos = 0
    while pos < total:
        end = min(total, pos + chunk_size)
        ranges.append((pos, end))
        pos = end

    mv = memoryview(raw)
    with ThreadPoolExecutor(max_workers=min(n_workers, len(ranges) + 1)) as pool:
        adler_fut = pool.submit(lambda: zlib.adler32(mv) & 0xFFFFFFFF)
        chunk_futs = [
            pool.submit(_compress_chunk, mv, s, e, level, idx == len(ranges) - 1)
            for idx, (s, e) in enumerate(ranges)
        ]
        parts = [_zlib_header(level)]
        for fut in chunk_futs:
            parts.append(fut.result())
        parts.append(struct.pack(">I", adler_fut.result()))
    return b"".join(parts)


def compress_rtp(path: pathlib.Path, data: bytes, level: int = 6, workers: int | None = None) -> None:
    if len(data) < RTP_HEADER_SIZE:
        raise ValueError(f"RTP file too small: {path}")
    fields = list(struct.unpack_from(RTP_HEADER_FMT, data, 0))
    magic, version, flags, payload_raw_size = fields[0], fields[1], fields[2], fields[3]
    if magic != b"RTP1" or version != 1:
        raise ValueError(f"Invalid RTP header in {path} (magic={magic!r}, version={version})")
    if flags & 1:
        print(f"[compress_rtb] {path} already compressed ({len(data):,} bytes)")
        return
    # Indices: 27=atlas_w, 28=atlas_h, 29=atlas_png_size, 30=ground_rtg_size
    atlas_w, atlas_h, ground_rtg_size = fields[27], fields[28], fields[30]
    atlas_raw_size = atlas_w * atlas_h * 4
    off = RTP_HEADER_SIZE
    atlas_raw = data[off : off + atlas_raw_size]
    off += atlas_raw_size
    ground_rtg = data[off : off + ground_rtg_size]
    off += ground_rtg_size
    payload_raw = data[off : off + payload_raw_size]
    if len(atlas_raw) != atlas_raw_size or len(ground_rtg) != ground_rtg_size or len(payload_raw) != payload_raw_size:
        raise ValueError(f"Truncated RTP file: {path}")

    n_workers = workers if workers is not None else max(1, os.cpu_count() or 1)
    with ThreadPoolExecutor(max_workers=2) as pool:
        png_fut = pool.submit(encode_png_rgba, atlas_w, atlas_h, atlas_raw)
        z_fut = pool.submit(compress_zlib_parallel, payload_raw, level, max(1, n_workers - 1))
        atlas_png = png_fut.result()
        payload_z = z_fut.result()

    fields[2] = flags | 1
    fields[29] = len(atlas_png)
    new_hdr = struct.pack(RTP_HEADER_FMT, *fields)
    out = new_hdr + atlas_png + ground_rtg + payload_z
    fd, tmp_name = tempfile.mkstemp(prefix=".rtp_tmp_", dir=str(path.parent))
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(out)
        os.replace(tmp_name, path)
    except Exception:
        if os.path.exists(tmp_name):
            os.unlink(tmp_name)
        raise
    ratio = 100.0 * len(out) / len(data)
    print(
        f"[compress_rtb] {path}: {len(data)/(1024*1024):.2f} MB -> {len(out)/(1024*1024):.2f} MB "
        f"({ratio:.1f}% | atlas_png={len(atlas_png)/1024:.0f} KB, rtg={len(ground_rtg)/1024:.0f} KB, "
        f"payload_z={len(payload_z)/(1024*1024):.2f} MB, workers={n_workers})"
    )


def compress_rtb(path: pathlib.Path, level: int = 6, workers: int | None = None) -> None:
    data = path.read_bytes()
    if len(data) >= 4 and data[:4] == b"RTP1":
        compress_rtp(path, data, level=level, workers=workers)
        return
    if len(data) < HEADER_SIZE:
        raise ValueError(f"RTB file too small: {path}")
    fields = list(struct.unpack_from(HEADER_FMT, data, 0))
    magic, version, flags, payload_raw_size = fields[0], fields[1], fields[2], fields[3]
    if magic != b"RTB1" or version not in (1, 2, 3):
        raise ValueError(f"Invalid RTB header in {path} (magic={magic!r}, version={version})")
    if flags & 1:
        print(f"[compress_rtb] {path} already compressed ({len(data):,} bytes)")
        return

    hdr_size = 120 if version >= 3 else HEADER_SIZE
    hdr_tail = data[HEADER_SIZE:hdr_size]

    atlas_w, atlas_h, _atlas_png_size = fields[23], fields[24], fields[25]
    ground_rtg_size = fields[26]
    atlas_raw_len = atlas_w * atlas_h * 4
    off = hdr_size
    atlas_raw = data[off : off + atlas_raw_len]
    off += atlas_raw_len
    ground_rtg = data[off : off + ground_rtg_size]
    off += ground_rtg_size
    payload_raw = data[off:]
    if len(payload_raw) != payload_raw_size:
        raise ValueError(f"Payload length mismatch: got {len(payload_raw)}, expected {payload_raw_size}")

    n_workers = workers if workers is not None else max(1, os.cpu_count() or 1)
    with ThreadPoolExecutor(max_workers=max(1, min(2, n_workers))) as top_pool:
        png_fut = (
            top_pool.submit(encode_png_rgba, atlas_w, atlas_h, atlas_raw)
            if (atlas_w > 0 and atlas_h > 0)
            else None
        )
        z_fut = top_pool.submit(compress_zlib_parallel, payload_raw, level, max(1, n_workers - (1 if png_fut else 0)))
        atlas_png = png_fut.result() if png_fut else b""
        payload_z = z_fut.result()

    fields[2] = flags | 1
    fields[25] = len(atlas_png)
    new_hdr = struct.pack(HEADER_FMT, *fields) + hdr_tail

    tmp_path: pathlib.Path | None = None
    try:
        with tempfile.NamedTemporaryFile("wb", dir=path.parent, prefix=f".{path.name}.", delete=False) as tmp:
            tmp.write(new_hdr)
            tmp.write(atlas_png)
            if ground_rtg:
                tmp.write(ground_rtg)
            tmp.write(payload_z)
            tmp.flush()
            tmp_path = pathlib.Path(tmp.name)
        os.replace(tmp_path, path)
        tmp_path = None
    finally:
        if tmp_path is not None:
            tmp_path.unlink(missing_ok=True)

    out_len = hdr_size + len(atlas_png) + len(ground_rtg) + len(payload_z)
    ratio = (out_len / len(data)) * 100.0 if data else 0.0
    print(
        f"[compress_rtb] {path}: {len(data) / (1024*1024):.2f} MB -> {out_len / (1024*1024):.2f} MB "
        f"({ratio:.1f}% | atlas_png={len(atlas_png)//1024} KB, rtg={len(ground_rtg)//1024} KB, "
        f"payload_z={len(payload_z)/(1024*1024):.2f} MB, workers={n_workers})"
    )


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print("Usage: python3 tools/compress_rtb.py <file.rtb> [level]", file=sys.stderr)
        return 2
    level = int(argv[2]) if len(argv) >= 3 else 6
    compress_rtb(pathlib.Path(argv[1]), level=level)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
