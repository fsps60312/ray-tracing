#!/usr/bin/env python3
"""Idempotently sync location & replayable switch-camera footers into docs/GALLERY.md.

Reuses tools/goto_view.py as the single source of truth for view loading, look_at->orbit
conversion, WGS84 projection, Web Preview URLs, and desktop CLI switch-camera commands.

Usage:
  python3 tools/sync_gallery_views.py
  python3 tools/sync_gallery_views.py --check
"""

from __future__ import annotations

import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.goto_view import SKIP_GALLERY_IDS, GalleryView, format_gallery_view_footer, load_gallery_views

GALLERY_MD = ROOT / "docs" / "GALLERY.md"

_IMG_RE = re.compile(r"!\[[^\]]*\]\(\.\./render/current-images/([^)\s]+)\.png\)")
_STANDALONE_IMG_RE = re.compile(r"^!\[[^\]]*\]\(\.\./render/current-images/([^)\s]+)\.png\)\s*$")
_RT_MARKER_RE = re.compile(r"<br><!-- rt-view:[^>]+ -->.*$")
_RT_BULLET_RE = re.compile(r"^\* \*\*Location & Replay:\*\* <!-- rt-view:[^>]+ -->.*$")
_OLD_LOC_RE = re.compile(r"<br>`\d+\.\d+°N,\s*\d+\.\d+°E`\s*·\s*`\([+-]?\d+\.\d+,\s*[+-]?\d+\.\d+\)`$")


def _format_standalone_bullet(view: GalleryView) -> str:
    if view.wgs84 is not None and view.world_xz is not None:
        lat, lon = view.wgs84
        wx, wz = view.world_xz
        loc = f"`{lat:.5f}°N, {lon:.5f}°E` · `({wx:+.2f}, {wz:+.2f})`"
    else:
        loc = f"`Preset: {view.preset}`"
    cmd = view.cli_command("./build/raytracer")
    return f"* **Location & Replay:** <!-- rt-view:{view.view_id} -->{loc} · [Web Preview]({view.web_url()}) · `{cmd}`"


def _update_cell(cell: str, views: dict[str, GalleryView]) -> tuple[str, bool]:
    m = _IMG_RE.search(cell)
    if not m:
        return cell, False
    vid = m.group(1)
    if vid in SKIP_GALLERY_IDS or vid not in views:
        return cell, False

    stripped = cell.strip()
    base = _RT_MARKER_RE.sub("", stripped)
    base = _OLD_LOC_RE.sub("", base).rstrip()
    updated = f" {base}<br>{format_gallery_view_footer(views[vid])} "
    return updated, (updated != cell)


def sync_markdown(text: str, views: dict[str, GalleryView]) -> tuple[str, int]:
    """Return (updated_markdown, changed_count)."""
    lines = text.splitlines(keepends=True)
    out_lines: list[str] = []
    changed = 0
    in_html_comment = False

    i = 0
    while i < len(lines):
        line = lines[i]
        nl = ""
        if line.endswith("\r\n"):
            body, nl = line[:-2], "\r\n"
        elif line.endswith("\n"):
            body, nl = line[:-1], "\n"
        else:
            body = line

        if "<!--" in body and "-->" not in body:
            in_html_comment = True
        if in_html_comment:
            out_lines.append(line)
            if "-->" in body:
                in_html_comment = False
            i += 1
            continue

        if body.startswith("|") and body.endswith("|") and "../render/current-images/" in body:
            parts = body.split("|")
            row_changed = False
            for idx in range(1, len(parts) - 1):
                new_cell, did = _update_cell(parts[idx], views)
                if did:
                    parts[idx] = new_cell
                    changed += 1
                    row_changed = True
            if row_changed:
                body = "|".join(parts)
            out_lines.append(body + nl)
            i += 1
            continue

        sm = _STANDALONE_IMG_RE.match(body)
        if sm:
            vid = sm.group(1)
            out_lines.append(line)
            if vid not in SKIP_GALLERY_IDS and vid in views:
                expected_bullet = _format_standalone_bullet(views[vid])
                next_line = lines[i + 1] if (i + 1) < len(lines) else ""
                next_body = next_line.rstrip("\r\n")
                if _RT_BULLET_RE.match(next_body):
                    if next_body != expected_bullet:
                        changed += 1
                    out_lines.append(expected_bullet + (nl or "\n"))
                    i += 2
                    continue
                changed += 1
                out_lines.append(expected_bullet + (nl or "\n"))
                i += 1
                continue

        out_lines.append(line)
        i += 1

    return "".join(out_lines), changed


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Sync gallery location & switch-camera commands into docs/GALLERY.md.")
    ap.add_argument("--check", action="store_true", help="Exit non-zero if docs/GALLERY.md is out of sync.")
    args = ap.parse_args(argv)

    views = load_gallery_views()
    original = GALLERY_MD.read_text(encoding="utf-8")
    updated, changed = sync_markdown(original, views)

    if args.check:
        if updated != original:
            print(f"[sync_gallery] FAIL: {changed} cell(s) out of sync in docs/GALLERY.md — run python3 tools/sync_gallery_views.py", file=sys.stderr)
            return 1
        print(f"[sync_gallery] OK: docs/GALLERY.md synced ({len(views)} replayable views)")
        return 0

    if updated != original:
        GALLERY_MD.write_text(updated, encoding="utf-8")
    print(f"[sync_gallery] Updated {changed} cell(s) in docs/GALLERY.md ({len(views)} replayable views)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
