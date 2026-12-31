#!/usr/bin/env python3
"""Extracts the self-contained Blogspot embed snippet from web/index.html and validates it.

Usage:
  python3 tools/build_web.py
"""

from __future__ import annotations

import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
VERSION_FILE = ROOT / "VERSION"
WEB_INDEX = ROOT / "web" / "index.html"
BLOGSPOT_OUT = ROOT / "web" / "blogspot-embed.html"

START_MARKER = "<!-- RT_EMBED_START -->"
END_MARKER = "<!-- RT_EMBED_END -->"


def main() -> int:
    if not WEB_INDEX.exists():
        print("[build_web] ERROR: web/index.html missing", file=sys.stderr)
        return 1

    html = WEB_INDEX.read_text(encoding="utf-8")
    version = VERSION_FILE.read_text(encoding="utf-8").strip()

    if START_MARKER not in html or END_MARKER not in html:
        print("[build_web] ERROR: missing RT_EMBED_START / RT_EMBED_END markers", file=sys.stderr)
        return 1

    start = html.index(START_MARKER) + len(START_MARKER)
    end = html.index(END_MARKER)
    if end <= start:
        print("[build_web] ERROR: invalid embed marker order", file=sys.stderr)
        return 1

    embed = html[start:end].strip() + "\n"

    # Guard against global CSS leaking into Blogspot host pages
    style_match = re.search(r"<style>(.*?)</style>", embed, re.S)
    if not style_match:
        print("[build_web] ERROR: embed snippet missing <style> block", file=sys.stderr)
        return 1
    css = style_match.group(1)
    for bad in ("html ", "html,", "body ", "body,", "\nbody{", "\nhtml{"):
        if bad in css:
            print(f"[build_web] ERROR: global CSS selector {bad!r} found inside embed block", file=sys.stderr)
            return 1

    if f'data-rt-version="{version}"' not in embed:
        print(f'[build_web] ERROR: embed missing data-rt-version="{version}"', file=sys.stderr)
        return 1

    # Check balanced <script>/<style>
    for tag in ("style", "script"):
        opens = len(re.findall(rf"<{tag}\b", embed))
        closes = len(re.findall(rf"</{tag}>", embed))
        if opens != closes or opens == 0:
            print(f"[build_web] ERROR: unbalanced <{tag}> tags ({opens} vs {closes})", file=sys.stderr)
            return 1

    # Optional JS syntax validation via node if installed
    node = shutil.which("node")
    if node:
        script_match = re.search(r"<script>(.*?)</script>", embed, re.S)
        if script_match:
            with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as tmp:
                tmp.write(script_match.group(1))
                tmp_path = pathlib.Path(tmp.name)
            try:
                res = subprocess.run([node, "--check", str(tmp_path)], capture_output=True, text=True)
                if res.returncode != 0:
                    print(f"[build_web] ERROR: JS syntax check failed:\n{res.stderr}", file=sys.stderr)
                    return 1
                print("[build_web] JS syntax OK (node --check)")
            finally:
                tmp_path.unlink(missing_ok=True)
    else:
        print("[build_web] Note: node not installed; skipped JS syntax check")

    header = f"<!-- DIY Path Tracer v{version} — paste directly into a Blogspot HTML post -->\n"
    BLOGSPOT_OUT.write_text(header + embed, encoding="utf-8")
    print(f"[build_web] Wrote {BLOGSPOT_OUT.relative_to(ROOT)} ({len(embed)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
