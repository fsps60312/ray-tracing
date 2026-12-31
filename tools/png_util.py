"""Zero-dependency RGB PNG encoder shared by tools/ Python scripts (stdlib only)."""

from __future__ import annotations

import pathlib
import struct
import zlib


def _png_chunk(chunk_type: bytes, payload: bytes) -> bytes:
    crc = zlib.crc32(chunk_type + payload) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + chunk_type + payload + struct.pack(">I", crc)


def encode_png_rgb(width: int, height: int, rgb: bytes) -> bytes:
    stride = width * 3
    if len(rgb) < stride * height:
        raise ValueError(f"Truncated RGB buffer: got {len(rgb)}, expected {stride * height}")
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # Filter type 0 (None)
        row_start = y * stride
        raw.extend(rgb[row_start : row_start + stride])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)  # 8-bit RGB
    idat = zlib.compress(bytes(raw), level=6)
    return (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", idat)
        + _png_chunk(b"IEND", b"")
    )


def write_png_rgb(path: pathlib.Path, width: int, height: int, rgb: bytes) -> int:
    data = encode_png_rgb(width, height, rgb)
    path.write_bytes(data)
    return len(data)
