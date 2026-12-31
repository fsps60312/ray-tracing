"""Zero-dependency RGB PNG encoder & decoder shared by tools/ Python scripts (stdlib only)."""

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


def encode_png_rgba(width: int, height: int, rgba: bytes) -> bytes:
    stride = width * 4
    if len(rgba) < stride * height:
        raise ValueError(f"Truncated RGBA buffer: got {len(rgba)}, expected {stride * height}")
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # Filter type 0 (None)
        row_start = y * stride
        raw.extend(rgba[row_start : row_start + stride])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)  # 8-bit RGBA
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


def _paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def decode_png_rgb(data: bytes) -> tuple[int, int, bytes]:
    """Decode non-interlaced 8-bit Gray/RGB/RGBA PNG bytes to (width, height, rgb_bytes)."""
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("Invalid PNG signature")

    pos = 8
    width = height = bit_depth = color_type = interlace = 0
    idat = bytearray()
    while pos + 12 <= len(data):
        length = struct.unpack_from(">I", data, pos)[0]
        ctype = data[pos + 4 : pos + 8]
        payload = data[pos + 8 : pos + 8 + length]
        if ctype == b"IHDR":
            width, height, bit_depth, color_type, comp, filt, interlace = struct.unpack(">IIBBBBB", payload)
            if comp != 0 or filt != 0:
                raise ValueError("Unsupported PNG compression/filter method")
        elif ctype == b"IDAT":
            idat.extend(payload)
        elif ctype == b"IEND":
            break
        pos += 12 + length

    if width <= 0 or height <= 0 or bit_depth != 8 or interlace != 0:
        raise ValueError(f"Unsupported PNG format ({width}x{height}, depth={bit_depth}, interlace={interlace})")

    if color_type == 0:
        bpp = 1
    elif color_type == 2:
        bpp = 3
    elif color_type == 6:
        bpp = 4
    else:
        raise ValueError(f"Unsupported PNG color_type={color_type}")

    stride = width * bpp
    raw = zlib.decompress(bytes(idat))
    if len(raw) < height * (1 + stride):
        raise ValueError("Truncated PNG scanline data")

    unfilt = bytearray(height * stride)
    for y in range(height):
        frow = y * (1 + stride)
        ftype = raw[frow]
        src_off = frow + 1
        dst_off = y * stride
        prev_off = (y - 1) * stride if y > 0 else -1
        for x in range(stride):
            s = raw[src_off + x]
            a = unfilt[dst_off + x - bpp] if x >= bpp else 0
            b = unfilt[prev_off + x] if prev_off >= 0 else 0
            c = unfilt[prev_off + x - bpp] if (prev_off >= 0 and x >= bpp) else 0
            if ftype == 0:
                v = s
            elif ftype == 1:
                v = (s + a) & 0xFF
            elif ftype == 2:
                v = (s + b) & 0xFF
            elif ftype == 3:
                v = (s + ((a + b) >> 1)) & 0xFF
            elif ftype == 4:
                v = (s + _paeth(a, b, c)) & 0xFF
            else:
                raise ValueError(f"Invalid PNG filter type {ftype}")
            unfilt[dst_off + x] = v

    if color_type == 2:
        return width, height, bytes(unfilt)
    rgb = bytearray(width * height * 3)
    if color_type == 6:
        for i in range(width * height):
            si = i * 4
            di = i * 3
            rgb[di] = unfilt[si]
            rgb[di + 1] = unfilt[si + 1]
            rgb[di + 2] = unfilt[si + 2]
    else:
        for i in range(width * height):
            g = unfilt[i]
            di = i * 3
            rgb[di] = g
            rgb[di + 1] = g
            rgb[di + 2] = g
    return width, height, bytes(rgb)
