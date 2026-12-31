#!/usr/bin/env python3
"""Zero-dependency PPM (P6) to PNG converter using Python stdlib (zlib + struct).

Usage:
  python3 tools/ppm_to_png.py [--remove-ppm] <file.ppm | directory> [...]
"""

from __future__ import annotations

import pathlib
import struct
import sys
import zlib


def _read_ppm_p6(path: pathlib.Path) -> tuple[int, int, bytes]:
    data = path.read_bytes()
    idx = 0
    tokens: list[bytes] = []

    while len(tokens) < 4:
        while idx < len(data) and data[idx] in b" \t\r\n":
            idx += 1
        if idx < len(data) and data[idx] == ord("#"):
            while idx < len(data) and data[idx] != ord("\n"):
                idx += 1
            continue
        start = idx
        while idx < len(data) and data[idx] not in b" \t\r\n":
            idx += 1
        if start == idx:
            raise ValueError(f"Malformed PPM header in {path}")
        tokens.append(data[start:idx])

    magic, w_b, h_b, maxval_b = tokens
    if magic != b"P6":
        raise ValueError(f"Unsupported PPM magic {magic!r} in {path} (expected P6)")
    width = int(w_b)
    height = int(h_b)
    maxval = int(maxval_b)
    if maxval != 255:
        raise ValueError(f"Unsupported PPM maxval {maxval} in {path} (expected 255)")

    # Skip single whitespace byte after maxval
    if idx < len(data) and data[idx] in b" \t\r\n":
        idx += 1
    expected = width * height * 3
    pixels = data[idx:]
    if len(pixels) < expected:
        raise ValueError(f"Truncated PPM pixel data in {path}: got {len(pixels)}, expected {expected}")
    return width, height, pixels[:expected]


def _png_chunk(chunk_type: bytes, payload: bytes) -> bytes:
    crc = zlib.crc32(chunk_type + payload) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + chunk_type + payload + struct.pack(">I", crc)


def convert_ppm_to_png(ppm_path: pathlib.Path, png_path: pathlib.Path) -> None:
    width, height, rgb = _read_ppm_p6(ppm_path)
    stride = width * 3
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # Filter type 0 (None)
        row_start = y * stride
        raw.extend(rgb[row_start : row_start + stride])

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)  # 8-bit RGB
    idat = zlib.compress(bytes(raw), level=6)

    png_bytes = (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", idat)
        + _png_chunk(b"IEND", b"")
    )
    png_path.write_bytes(png_bytes)
    print(f"[ppm_to_png] {ppm_path} -> {png_path} ({width}x{height}, {len(png_bytes)} bytes)")


def main(argv: list[str]) -> int:
    remove_ppm = False
    targets: list[str] = []
    for arg in argv[1:]:
        if arg == "--remove-ppm":
            remove_ppm = True
        else:
            targets.append(arg)

    if not targets:
        print(__doc__.strip(), file=sys.stderr)
        return 2

    ppm_files: list[pathlib.Path] = []
    for t in targets:
        p = pathlib.Path(t)
        if p.is_dir():
            ppm_files.extend(sorted(p.glob("*.ppm")))
        elif p.suffix.lower() == ".ppm" and p.exists():
            ppm_files.append(p)
        else:
            print(f"[ppm_to_png] Skipping missing/non-PPM path: {p}", file=sys.stderr)

    if not ppm_files:
        print("[ppm_to_png] No PPM files found.", file=sys.stderr)
        return 1

    for ppm in ppm_files:
        png = ppm.with_suffix(".png")
        convert_ppm_to_png(ppm, png)
        if remove_ppm:
            ppm.unlink()
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
