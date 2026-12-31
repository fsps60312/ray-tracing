#!/usr/bin/env python3
"""Zero-dependency PPM (P6) to PNG converter using Python stdlib (zlib + struct).

Usage:
  python3 tools/ppm_to_png.py [--remove-ppm] <file.ppm | directory> [...]
"""

from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
import os
import pathlib
import sys

_TOOLS_DIR = str(pathlib.Path(__file__).resolve().parent)
if _TOOLS_DIR not in sys.path:
    sys.path.insert(0, _TOOLS_DIR)

from png_util import write_png_rgb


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


def convert_ppm_to_png(ppm_path: pathlib.Path, png_path: pathlib.Path) -> str:
    width, height, rgb = _read_ppm_p6(ppm_path)
    byte_count = write_png_rgb(png_path, width, height, rgb)
    return f"[ppm_to_png] {ppm_path} -> {png_path} ({width}x{height}, {byte_count} bytes)"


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

    def _run_one(ppm: pathlib.Path) -> str:
        msg = convert_ppm_to_png(ppm, ppm.with_suffix(".png"))
        if remove_ppm:
            ppm.unlink()
        return msg

    if len(ppm_files) > 1:
        workers = min(len(ppm_files), os.cpu_count() or 4)
        with ThreadPoolExecutor(max_workers=workers) as pool:
            for msg in pool.map(_run_one, ppm_files):
                print(msg)
    else:
        print(_run_one(ppm_files[0]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
