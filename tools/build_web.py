#!/usr/bin/env python3
"""Builds self-contained web/index.html and web/blogspot-embed.html from web/src/.

Single Sources of Truth pulled at build time (zero external dependencies):
  - VERSION                     -> data-rt-version & badge
  - src/tracer/shader_sources.h -> WebGL 2 GLSL ES 300 es shader fragments
  - src/scene/preset_scenes.h   -> showcase & cornell_orbs preset data
  - assets/scenes/crystal_shrine.scene -> crystal_shrine camera/sky/spheres

Usage:
  python3 tools/build_web.py
"""

from __future__ import annotations

import json
import os
import pathlib
import re
import shlex
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
VERSION_FILE = ROOT / "VERSION"
SHADER_HEADER = ROOT / "src" / "tracer" / "shader_sources.h"
PRESET_HEADER = ROOT / "src" / "scene" / "preset_scenes.h"
CRYSTAL_SCENE = ROOT / "assets" / "scenes" / "crystal_shrine.scene"
TAIPEI_SCENE = ROOT / "assets" / "scenes" / "taipei_city.scene"
TAIPEI_DEM_PREVIEW = ROOT / "assets" / "taipei" / "dem_preview.json"
WEB_SRC = ROOT / "web" / "src"
WEB_INDEX = ROOT / "web" / "index.html"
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
    "scenes.js",
    "ground_detail.js",
    "rtp_loader.js",
    "app.js",
    "obj_loader.js",
    "camera_script.js",
    "controls.js",
    "backend_webgpu.js",
    "backend_webgl2.js",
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


def build_injected_js(version: str) -> str:
    shader_src = SHADER_HEADER.read_text(encoding="utf-8")
    preset_src = PRESET_HEADER.read_text(encoding="utf-8")
    crystal_src = CRYSTAL_SCENE.read_text(encoding="utf-8")
    taipei_src = TAIPEI_SCENE.read_text(encoding="utf-8") if TAIPEI_SCENE.exists() else ""

    glsl_names = {
        "GLSL_FULLSCREEN_VERT_BODY": "fullscreen_vert_body",
        "GLSL_ACES_TONEMAP": "aces_tonemap",
        "GLSL_SCENE_UNIFORMS": "scene_uniforms",
        "GLSL_TEXEL_STORAGE": "texel_storage",
        "GLSL_PATHTRACE_CORE": "pathtrace_core",
    }
    lines = [f"  // Auto-generated by tools/build_web.py for v{version} (SSOT injection)"]
    for js_const, tag in glsl_names.items():
        chunk = extract_marked_raw_string(
            shader_src, f"// RT_GLSL_BEGIN:{tag}", f"// RT_GLSL_END:{tag}", "src/tracer/shader_sources.h"
        )
        lines.append(f"  const {js_const} = {json.dumps(chunk)};")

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
    lines.append(f"  const PRESET_DATA = {json.dumps(presets, separators=(',', ':'))};")
    dem_json = TAIPEI_DEM_PREVIEW.read_text(encoding="utf-8") if TAIPEI_DEM_PREVIEW.exists() else "null"
    lines.append(f"  const TAIPEI_DEM_GRID = {dem_json};")
    return "\n".join(lines) + "\n"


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
    for bad in ("html ", "html,", "body ", "body,", "\nbody{", "\nhtml{"):
        if bad in css:
            raise ValueError(f"Global CSS selector {bad!r} found inside embed block")


def build_web() -> int:
    version = VERSION_FILE.read_text(encoding="utf-8").strip()
    css = (WEB_SRC / "styles.css").read_text(encoding="utf-8")
    validate_css_scoped(css)

    markup_tpl = (WEB_SRC / "markup.html").read_text(encoding="utf-8").replace("{{VERSION}}", version)
    js_parts = [build_injected_js(version)]
    for name in JS_ORDER:
        js_parts.append(f"  // --- {name} ---\n" + (WEB_SRC / name).read_text(encoding="utf-8"))
    js_body = '(() => {\n  "use strict";\n' + "\n".join(js_parts) + "})();\n"

    embed_standalone = f"<style>\n{css}</style>\n\n{markup_tpl.replace('{{MODE}}', 'standalone')}\n<script>\n{js_body}</script>\n"
    embed_blogspot = f"<style>\n{css}</style>\n\n{markup_tpl.replace('{{MODE}}', 'embed')}\n<script>\n{js_body}</script>\n"

    if f'data-rt-version="{version}"' not in embed_standalone:
        print(f'[build_web] ERROR: embed missing data-rt-version="{version}"', file=sys.stderr)
        return 1

    for tag in ("style", "script"):
        opens = len(re.findall(rf"<{tag}\b", embed_standalone))
        closes = len(re.findall(rf"</{tag}>", embed_standalone))
        if opens != closes or opens == 0:
            print(f"[build_web] ERROR: unbalanced <{tag}> tags ({opens} vs {closes})", file=sys.stderr)
            return 1

    node = shutil.which("node")
    if node:
        with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as tmp:
            tmp.write(js_body)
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
