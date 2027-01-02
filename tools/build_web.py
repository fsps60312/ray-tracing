#!/usr/bin/env python3
"""Builds self-contained web/index.html and web/blogspot-embed.html from web/src/.

Single Sources of Truth pulled at build time (zero external dependencies):
  - VERSION                             -> data-rt-version & badge
  - build/rt_core.wasm                  -> zlib-compressed base64 C++23 Wasm core
  - src/scene/preset_scenes.h           -> showcase & cornell_orbs preset data
  - assets/scenes/crystal_shrine.scene  -> crystal_shrine camera/sky/spheres
  - assets/scenes/taipei_views.json     -> validated 45-view official camera angle catalog
  - assets/scenes/official_motions.json -> validated official camera motion manifest (standalone)

Usage:
  python3 tools/build_web.py
"""

from __future__ import annotations

import base64
import json
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent
VERSION_FILE = ROOT / "VERSION"
PRESET_HEADER = ROOT / "src" / "scene" / "preset_scenes.h"
CRYSTAL_SCENE = ROOT / "assets" / "scenes" / "crystal_shrine.scene"
TAIPEI_SCENE = ROOT / "assets" / "scenes" / "taipei_city.scene"
TAIPEI_VIEWS_FILE = ROOT / "assets" / "scenes" / "taipei_views.json"
OFFICIAL_MOTIONS_FILE = ROOT / "assets" / "scenes" / "official_motions.json"
TAIPEI_DEM_PREVIEW = ROOT / "assets" / "taipei" / "dem_preview.json"
WASM_CORE_FILE = ROOT / "build" / "rt_core.wasm"
WEB_SRC = ROOT / "web" / "src"
WEB_INDEX = ROOT / "web" / "index.html"
WEB_HEROES = ROOT / "web" / "heroes.html"
BLOGSPOT_OUT = ROOT / "web" / "blogspot-embed.html"

START_MARKER = "<!-- RT_EMBED_START -->"
END_MARKER = "<!-- RT_EMBED_END -->"

MAT_IDS = {
    "diffuse": 0,
    "metal": 1,
    "emissive": 2,
    "dielectric": 3,
    "glass": 3,
    "coat": 4,
}

DEFAULT_SUN_DIR = [-0.460179, 0.664703, 0.562441]

JS_ORDER = [
    "math_bvh.js",
    "wasm_bridge.js",
    "scenes.js",
    "app.js",
    "overlay.js",
    "obj_loader.js",
    "camera_script.js",
    "controls.js",
    "backend_webgpu.js",
    "boot.js",
]


def extract_marked_raw_string(text: str, begin_marker: str, end_marker: str, source_label: str) -> str:
    if begin_marker not in text or end_marker not in text:
        raise ValueError(f"Missing markers {begin_marker!r} / {end_marker!r} in {source_label}")
    block = text.split(begin_marker, 1)[1].split(end_marker, 1)[0]
    m = re.search(r'R"\((.*?)\)";', block, re.S)
    if not m:
        raise ValueError(f"Missing C++ raw string literal inside {begin_marker!r} in {source_label}")
    return m.group(1)


def parse_scene_manifest(text: str) -> dict:
    cam = {"target": [0.0, 0.0, 0.0], "yaw": 0.0, "pitch": 0.0, "distance": 6.0, "fov": 45.0}
    sky = 1.0
    roughness = 0.08
    sun = list(DEFAULT_SUN_DIR)
    haze = 0.0
    sun_direct = 0.0
    spheres: list[list[float]] = []

    for raw in text.splitlines():
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        toks = shlex.split(line)
        cmd = toks[0]
        if cmd == "sky":
            sky = float(toks[1])
        elif cmd == "metal_roughness":
            roughness = float(toks[1])
        elif cmd == "sun" and len(toks) >= 4:
            sx, sy, sz = float(toks[1]), float(toks[2]), float(toks[3])
            sl = (sx * sx + sy * sy + sz * sz) ** 0.5
            if sl > 1e-8:
                sun = [sx / sl, sy / sl, sz / sl]
        elif cmd == "haze" and len(toks) >= 2:
            haze = max(0.0, float(toks[1]))
        elif cmd == "sun_direct" and len(toks) >= 2:
            sun_direct = max(0.0, float(toks[1]))
        elif cmd == "camera":
            i = 1
            while i < len(toks):
                key = toks[i]
                if key == "target":
                    cam["target"] = [float(toks[i + 1]), float(toks[i + 2]), float(toks[i + 3])]
                    i += 4
                elif key in ("yaw", "pitch", "distance", "fov"):
                    cam[key] = float(toks[i + 1])
                    i += 2
                else:
                    i += 1
        elif cmd == "sphere":
            pos = [0.0, 0.0, 0.0]
            radius = 0.5
            albedo = [0.8, 0.8, 0.8]
            mat = 0
            rough = 0.0
            ior = 1.5
            emission = 0.0
            i = 1
            while i < len(toks):
                key = toks[i]
                if key == "pos":
                    pos = [float(toks[i + 1]), float(toks[i + 2]), float(toks[i + 3])]
                    i += 4
                elif key == "radius":
                    radius = float(toks[i + 1])
                    i += 2
                elif key == "albedo":
                    albedo = [float(toks[i + 1]), float(toks[i + 2]), float(toks[i + 3])]
                    i += 4
                elif key == "mat":
                    mat = MAT_IDS[toks[i + 1]]
                    i += 2
                elif key == "rough":
                    rough = float(toks[i + 1])
                    i += 2
                elif key == "ior":
                    ior = float(toks[i + 1])
                    i += 2
                elif key == "emission":
                    emission = float(toks[i + 1])
                    i += 2
                else:
                    i += 1
            spheres.append([*pos, radius, *albedo, float(mat), rough, ior, emission, 0.0])

    return {"cam": cam, "sky": sky, "roughness": roughness, "sun": sun, "haze": haze, "sun_direct": sun_direct, "spheres": spheres}


def validate_official_catalogs() -> list[dict[str, str]]:
    """Build-time SSOT architectural guard for taipei_views.json & official_motions.json."""
    known_presets = {"", "showcase", "cornell_orbs", "crystal_shrine", "taipei_city"}
    if not TAIPEI_VIEWS_FILE.is_file():
        raise FileNotFoundError(f"Missing SSOT views catalog: {TAIPEI_VIEWS_FILE}")
    views_doc = json.loads(TAIPEI_VIEWS_FILE.read_text(encoding="utf-8"))
    raw_views = views_doc.get("views")
    if not isinstance(raw_views, list) or not raw_views:
        raise ValueError(f"{TAIPEI_VIEWS_FILE} must contain a non-empty 'views' array")
    seen_view_ids: set[str] = set()
    for v in raw_views:
        vid = str(v.get("id", "")).strip() if isinstance(v, dict) else ""
        cam = v.get("camera") if isinstance(v, dict) else None
        if not vid or not isinstance(cam, dict):
            raise ValueError(f"Invalid view entry in {TAIPEI_VIEWS_FILE}: {v!r}")
        vid_lc = vid.lower()
        if vid_lc in seen_view_ids:
            raise ValueError(f"Duplicate view id {vid!r} in {TAIPEI_VIEWS_FILE}")
        seen_view_ids.add(vid_lc)
        mode = str(cam.get("mode", "orbit")).strip()
        if mode not in ("orbit", "look_at"):
            raise ValueError(f"Unsupported camera.mode {mode!r} for view {vid!r} in {TAIPEI_VIEWS_FILE}")

    if not OFFICIAL_MOTIONS_FILE.is_file():
        raise FileNotFoundError(f"Missing SSOT motion manifest: {OFFICIAL_MOTIONS_FILE}")
    motions_doc = json.loads(OFFICIAL_MOTIONS_FILE.read_text(encoding="utf-8"))
    raw_motions = motions_doc.get("motions")
    if not isinstance(raw_motions, list) or not raw_motions:
        raise ValueError(f"{OFFICIAL_MOTIONS_FILE} must contain a non-empty 'motions' array")
    official_motions: list[dict[str, str]] = []
    seen_motion_ids: set[str] = set()
    for m in raw_motions:
        if not isinstance(m, dict):
            raise ValueError(f"Invalid motion entry in {OFFICIAL_MOTIONS_FILE}: {m!r}")
        mid = str(m.get("id", "")).strip()
        mtitle = str(m.get("title", "")).strip()
        mfile = str(m.get("file", "")).strip()
        mpreset = str(m.get("preset", "")).strip()
        if not mid or not mtitle or not mfile:
            raise ValueError(f"Invalid motion entry in {OFFICIAL_MOTIONS_FILE}: {m!r}")
        if "/" in mfile or "\\" in mfile or ".." in mfile:
            raise ValueError(f"Unsafe motion filename {mfile!r} in {OFFICIAL_MOTIONS_FILE}")
        if mpreset not in known_presets:
            raise ValueError(f"Unknown preset {mpreset!r} for motion {mid!r} in {OFFICIAL_MOTIONS_FILE}")
        mid_lc = mid.lower()
        if mid_lc in seen_motion_ids:
            raise ValueError(f"Duplicate motion id {mid!r} in {OFFICIAL_MOTIONS_FILE}")
        seen_motion_ids.add(mid_lc)
        script_file = OFFICIAL_MOTIONS_FILE.parent / mfile
        if not script_file.is_file():
            raise FileNotFoundError(f"Official motion {mid!r} references missing script: {script_file}")
        official_motions.append({"id": mid, "title": mtitle, "file": mfile, "preset": mpreset})
    print(f"[build_web] Official catalog check OK ({len(seen_view_ids)} views, {len(official_motions)} motions)")
    return official_motions


def build_injected_js(version: str, official_motions: list[dict[str, str]]) -> tuple[str, str]:
    """Build SSOT injected JS blocks for (standalone, blogspot_embed) without re-compressing Wasm."""
    preset_src = PRESET_HEADER.read_text(encoding="utf-8")
    crystal_src = CRYSTAL_SCENE.read_text(encoding="utf-8")
    taipei_src = TAIPEI_SCENE.read_text(encoding="utf-8") if TAIPEI_SCENE.exists() else ""

    presets = {
        "showcase": parse_scene_manifest(
            extract_marked_raw_string(
                preset_src, "// RT_SCENE_BEGIN:showcase", "// RT_SCENE_END:showcase", "src/scene/preset_scenes.h"
            )
        ),
        "cornell_orbs": parse_scene_manifest(
            extract_marked_raw_string(
                preset_src,
                "// RT_SCENE_BEGIN:cornell_orbs",
                "// RT_SCENE_END:cornell_orbs",
                "src/scene/preset_scenes.h",
            )
        ),
        "crystal_shrine": parse_scene_manifest(crystal_src),
        "taipei_city": parse_scene_manifest(taipei_src) if taipei_src else {
            "cam": {"target": [30.0, 1.4, 8.0], "yaw": 0.62, "pitch": 0.26, "distance": 62.0, "fov": 42.0},
            "sky": 1.05,
            "roughness": 0.18,
            "spheres": [],
        },
    }
    dem_json = TAIPEI_DEM_PREVIEW.read_text(encoding="utf-8") if TAIPEI_DEM_PREVIEW.exists() else "null"
    if not WASM_CORE_FILE.exists():
        raise FileNotFoundError(f"Missing {WASM_CORE_FILE}; run 'make wasm' first")
    wasm_raw = WASM_CORE_FILE.read_bytes()
    wasm_zlib = zlib.compress(wasm_raw, 9)
    wasm_b64 = base64.b64encode(wasm_zlib).decode("ascii")
    print(f"[build_web] Embedded rt_core.wasm: raw={len(wasm_raw)} B, zlib={len(wasm_zlib)} B, b64={len(wasm_b64)} B")

    def assemble(motions_list: list[dict[str, str]]) -> str:
        return "\n".join([
            f"  // Auto-generated by tools/build_web.py for v{version} (SSOT injection)",
            f"  const PRESET_DATA = {json.dumps(presets, separators=(',', ':'))};",
            f"  const OFFICIAL_MOTIONS = {json.dumps(motions_list, separators=(',', ':'))};",
            f"  const TAIPEI_DEM_GRID = {dem_json};",
            f'  const RT_WASM_ZLIB_B64 = "{wasm_b64}";',
        ]) + "\n"

    return assemble(official_motions), assemble([]), wasm_b64


def _atomic_write_text(path: pathlib.Path, content: str) -> None:
    tmp_path: pathlib.Path | None = None
    try:
        with tempfile.NamedTemporaryFile(
            "w",
            dir=path.parent,
            prefix=f".{path.name}.",
            suffix=".tmp",
            delete=False,
            encoding="utf-8",
        ) as tmp:
            tmp.write(content)
            tmp.flush()
            tmp_path = pathlib.Path(tmp.name)
        os.replace(tmp_path, path)
        tmp_path = None
    finally:
        if tmp_path is not None:
            tmp_path.unlink(missing_ok=True)


def validate_css_scoped(css: str) -> None:
    """Enforce strict Blogspot safety: every rule selector in styles.css must be scoped under .rt-app."""
    no_comments = re.sub(r"/\*.*?\*/", "", css, flags=re.S)
    stack: list[str] = []  # "keyframes" | "media" | "rule"
    buf: list[str] = []
    for ch in no_comments:
        if ch == "{":
            header = "".join(buf).strip()
            buf.clear()
            if stack and stack[-1] == "keyframes":
                stack.append("rule")
                continue
            if header.startswith("@"):
                if re.match(r"^@(?:-webkit-)?keyframes\b", header, re.I):
                    stack.append("keyframes")
                else:
                    stack.append("media")
                continue
            if not stack or stack[-1] == "media":
                for raw_sel in header.split(","):
                    sel = raw_sel.strip()
                    if not sel:
                        continue
                    if not re.match(r"^\.rt-app(?:$|[\s:.\[>+~])", sel):
                        raise ValueError(
                            f"Unscoped CSS selector {sel!r} in web/src/styles.css "
                            "(must start with .rt-app for Blogspot embed safety)"
                        )
            stack.append("rule")
        elif ch == "}":
            buf.clear()
            if stack:
                stack.pop()
        elif ch == ";":
            if not stack or stack[-1] == "media":
                stmt = "".join(buf).strip()
                if re.match(r"^@import\b", stmt, re.I):
                    raise ValueError(f"Forbidden @import rule in web/src/styles.css: {stmt!r}")
                buf.clear()
            else:
                buf.append(ch)
        else:
            buf.append(ch)


def validate_wgsl_and_zero_cdn() -> None:
    """Enforce WebGPU <= 8 storage buffers per shader stage and zero external CDN references."""
    max_storage = 0
    wgsl_js = (WEB_SRC / "backend_webgpu.js").read_text(encoding="utf-8")
    for m in re.finditer(r"const\s+(\w+)\s*=\s*(?:/\*[^*]*\*/\s*)?`([^`]*)`", wgsl_js, re.S):
        name, body = m.group(1), m.group(2)
        if "@compute" in body or "@fragment" in body or "@vertex" in body or "var<storage" in body:
            stor = re.findall(r"@group\(\d+\)\s*@binding\(\d+\)\s*var<storage[^>]*>\s*(\w+)", body)
            if len(stor) > 8:
                raise ValueError(
                    f"WGSL shader {name} uses {len(stor)} storage buffers (> 8 WebGPU baseline limit): {stor}"
                )
            max_storage = max(max_storage, len(stor))
    print(f"[build_web] WGSL storage buffer check OK (max {max_storage}/8 per shader)")

    cdn_pat = re.compile(
        r"""(?:<script[^>]+src\s*=|<link[^>]+href\s*=|@import\s+url\s*\()\s*["']?https?://""",
        re.I,
    )
    for p in sorted(WEB_SRC.iterdir()):
        if not p.is_file():
            continue
        text = p.read_text(encoding="utf-8")
        hit = cdn_pat.search(text)
        if hit:
            raise ValueError(f"External CDN reference found in {p.relative_to(ROOT)}: {hit.group(0)!r}")


def build_web() -> int:
    version = VERSION_FILE.read_text(encoding="utf-8").strip()
    css = (WEB_SRC / "styles.css").read_text(encoding="utf-8")
    validate_css_scoped(css)
    validate_wgsl_and_zero_cdn()

    markup_tpl = (WEB_SRC / "markup.html").read_text(encoding="utf-8").replace("{{VERSION}}", version)
    official_motions = validate_official_catalogs()
    injected_standalone, injected_embed, wasm_b64 = build_injected_js(version, official_motions)
    common_js_parts = [f"  // --- {name} ---\n" + (WEB_SRC / name).read_text(encoding="utf-8") for name in JS_ORDER]
    js_body = '(() => {\n  "use strict";\n' + "\n".join([injected_standalone] + common_js_parts) + "})();\n"
    js_body_embed = '(() => {\n  "use strict";\n' + "\n".join([injected_embed] + common_js_parts) + "})();\n"

    embed_standalone = f"<style>\n{css}</style>\n\n{markup_tpl.replace('{{MODE}}', 'standalone')}\n<script>\n{js_body}</script>\n"
    embed_blogspot = f"<style>\n{css}</style>\n\n{markup_tpl.replace('{{MODE}}', 'embed')}\n<script>\n{js_body_embed}</script>\n"

    for label, bundle in (("standalone", embed_standalone), ("blogspot-embed", embed_blogspot)):
        if f'data-rt-version="{version}"' not in bundle:
            print(f'[build_web] ERROR: {label} missing data-rt-version="{version}"', file=sys.stderr)
            return 1
        for tag in ("style", "script"):
            opens = len(re.findall(rf"<{tag}\b", bundle))
            closes = len(re.findall(rf"</{tag}>", bundle))
            if opens != closes or opens == 0:
                print(f"[build_web] ERROR: {label} unbalanced <{tag}> tags ({opens} vs {closes})", file=sys.stderr)
                return 1

    node = shutil.which("node")
    if node:
        for label, src_js in (("standalone", js_body), ("blogspot-embed", js_body_embed)):
            with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as tmp:
                tmp.write(src_js)
                tmp_path = pathlib.Path(tmp.name)
            try:
                res = subprocess.run([node, "--check", str(tmp_path)], capture_output=True, text=True)
                if res.returncode != 0:
                    print(f"[build_web] ERROR: {label} JS syntax check failed:\n{res.stderr}", file=sys.stderr)
                    return 1
            finally:
                tmp_path.unlink(missing_ok=True)
        print("[build_web] JS syntax OK (node --check standalone + embed)")
    else:
        print("[build_web] Note: node not installed; skipped JS syntax check")

    index_html = (
        "<!DOCTYPE html>\n"
        '<html lang="en">\n'
        "<head>\n"
        '<meta charset="utf-8">\n'
        '<meta name="viewport" content="width=device-width, initial-scale=1">\n'
        "<title>DIY Path Tracer — Interactive Web Preview</title>\n"
        "<style>\n"
        "  html, body {\n"
        "    margin: 0;\n"
        "    padding: 20px;\n"
        "    background: #0b0e14;\n"
        "    color: #e6edf5;\n"
        "    font-family: ui-sans-serif, system-ui, -apple-system, Segoe UI, Roboto, sans-serif;\n"
        "  }\n"
        "</style>\n"
        "</head>\n"
        "<body>\n"
        f"{START_MARKER}\n"
        f"{embed_standalone}"
        f"{END_MARKER}\n"
        "</body>\n"
        "</html>\n"
    )
    _atomic_write_text(WEB_INDEX, index_html)

    header = f"<!-- DIY Path Tracer v{version} — paste directly into a Blogspot HTML post -->\n"
    _atomic_write_text(BLOGSPOT_OUT, header + embed_blogspot)

    heroes_tpl_path = WEB_SRC / "heroes.html"
    if heroes_tpl_path.is_file():
        heroes_html = (
            heroes_tpl_path.read_text(encoding="utf-8")
            .replace("{{VERSION}}", version)
            .replace("{{WASM_B64}}", wasm_b64)
        )
        m_js = re.search(r"<script>\s*(.*?)\s*</script>", heroes_html, re.S)
        if not m_js:
            print("[build_web] ERROR: web/src/heroes.html missing inline <script>", file=sys.stderr)
            return 1
        if node:
            with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as tmp:
                tmp.write(m_js.group(1))
                tmp_path = pathlib.Path(tmp.name)
            try:
                res = subprocess.run([node, "--check", str(tmp_path)], capture_output=True, text=True)
                if res.returncode != 0:
                    print(f"[build_web] ERROR: heroes.html JS syntax check failed:\n{res.stderr}", file=sys.stderr)
                    return 1
            finally:
                tmp_path.unlink(missing_ok=True)
        _atomic_write_text(WEB_HEROES, heroes_html)
        print(f"[build_web] Built {WEB_HEROES.relative_to(ROOT)} ({len(heroes_html)} bytes)")

    print(
        f"[build_web] Built {WEB_INDEX.relative_to(ROOT)} ({len(index_html)} bytes) "
        f"and {BLOGSPOT_OUT.relative_to(ROOT)} ({len(embed_blogspot)} bytes)"
    )
    return 0


def main() -> int:
    try:
        return build_web()
    except Exception as exc:
        print(f"[build_web] ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
