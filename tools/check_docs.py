#!/usr/bin/env python3
"""Verify repository documentation, AGENTS.md budget, and Wasm export liveness.

Why:
  Prevents silent doc drift, always-on prompt bloat, and orphaned Wasm exports
  whose callers have been removed.
Depends on:
  - Python stdlib only (`os`, `pathlib`, `re`, `sys`).
  - `src/wasm/wasm_api.cpp` (source of truth for `RT_EXPORT(...)`).
  - `web/src/*.js` (live browser consumers of Wasm exports).
Used by:
  - `Makefile` `check-docs` target (part of `make check`).

Rules:
  - Every directory at every depth (excluding build/cache/.git) must contain a
    non-empty README.md, except:
      * .github/ which must contain ABOUT.md (and must NOT contain README.md,
        because GitHub displays .github/README.md instead of the root README.md).
      * skill leaf folders under .agents/skills/<name>/ which must contain SKILL.md.
  - AGENTS.md must stay <= 4096 bytes to protect the always-on AI token budget.
  - Every `RT_EXPORT(<name>)` in `src/wasm/wasm_api.cpp` must be referenced by
    at least one file in `web/src/*.js`.

Usage:
  python3 tools/check_docs.py
"""

from __future__ import annotations

import ast
import os
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXCLUDED_DIRS = {".git", "build", "data", ".tools", "__pycache__", ".zig-cache"}
AGENTS_MD = ROOT / "AGENTS.md"
AGENTS_MAX_BYTES = 4096
WASM_API_CPP = ROOT / "src" / "wasm" / "wasm_api.cpp"
WEB_SRC_DIR = ROOT / "web" / "src"


def check_wasm_exports(errors: list[str]) -> tuple[int, int]:
    """Ensure every RT_EXPORT(...) in wasm_api.cpp has a live caller in web/src/*.js."""
    if not WASM_API_CPP.is_file() or not WEB_SRC_DIR.is_dir():
        return (0, 0)
    exports = re.findall(r"RT_EXPORT\((\w+)\)", WASM_API_CPP.read_text(encoding="utf-8"))
    web_text = "\n".join(
        p.read_text(encoding="utf-8") for p in sorted(WEB_SRC_DIR.glob("*.js"))
    )
    used = 0
    for name in exports:
        if re.search(rf"\b{re.escape(name)}\b", web_text):
            used += 1
        else:
            errors.append(
                f"Orphaned Wasm export '{name}' in src/wasm/wasm_api.cpp (no reference in web/src/*.js)"
            )
    return (used, len(exports))


def check_gpu_struct_parity(errors: list[str]) -> int:
    """Verify 1:1 GPU struct sizes/field counts across C++ (scene.h), GLSL (shader_sources.h), and WGSL (backend_webgpu.js)."""
    scene_h = (ROOT / "src" / "scene" / "scene.h").read_text(encoding="utf-8")
    glsl_h = (ROOT / "src" / "tracer" / "shader_sources.h").read_text(encoding="utf-8")
    wgsl_js = (WEB_SRC_DIR / "backend_webgpu.js").read_text(encoding="utf-8")

    # (cpp_name, cpp_bytes, glsl_name, wgsl_name, vec4_count)
    specs = [
        ("GpuSphere", 48, "GpuSphere", "Sphere", 3),
        ("GpuMaterial", 64, "GpuMaterial", "Mat", 4),
        ("GpuTriGeom", 48, "GpuTriGeom", "TriGeom", 3),
        ("GpuTriShade", 64, "GpuTriShade", "TriShade", 4),
        ("GpuBvhNode", 32, "GpuBvhNode", "Node", 2),
        ("GpuInstance", 32, "GpuInstance", "Inst", 2),
    ]
    checked = 0
    for cpp_name, cpp_bytes, glsl_name, wgsl_name, nvec4 in specs:
        if f"sizeof({cpp_name}) == {cpp_bytes}" not in scene_h:
            errors.append(f"GPU struct parity: missing sizeof({cpp_name}) == {cpp_bytes} in src/scene/scene.h")
        gm = re.search(rf"struct\s+{glsl_name}\s*\{{([^}}]*)\}};", glsl_h, re.S)
        if not gm:
            errors.append(f"GPU struct parity: missing GLSL struct {glsl_name} in src/tracer/shader_sources.h")
        else:
            gfields = [l.strip() for l in gm.group(1).splitlines() if l.strip() and not l.strip().startswith("//")]
            if len(gfields) != nvec4 or not all(f.startswith("vec4 ") for f in gfields):
                errors.append(f"GPU struct parity: GLSL {glsl_name} expected {nvec4} vec4 fields, got {gfields}")
        wm = re.search(rf"struct\s+{wgsl_name}\s*\{{([^}}]*)\}};", wgsl_js, re.S)
        if not wm:
            errors.append(f"GPU struct parity: missing WGSL struct {wgsl_name} in web/src/backend_webgpu.js")
        else:
            wfields = [f.strip() for f in wm.group(1).replace("\n", " ").split(",") if f.strip()]
            if len(wfields) != nvec4 or not all("vec4<f32>" in f for f in wfields):
                errors.append(f"GPU struct parity: WGSL {wgsl_name} expected {nvec4} vec4<f32> fields, got {wfields}")
        checked += 1

    if "sizeof(GpuCamera) == 64" not in scene_h:
        errors.append("GPU struct parity: missing sizeof(GpuCamera) == 64 in src/scene/scene.h")
    if not re.search(r"cam_o:\s*vec4<f32>,\s*cam_f:\s*vec4<f32>,\s*cam_r:\s*vec4<f32>,\s*cam_u:\s*vec4<f32>", wgsl_js):
        errors.append("GPU struct parity: WGSL uniform struct U missing 4x vec4<f32> camera block")
    return checked + 1


def check_python_stdlib_only(errors: list[str]) -> int:
    """AST-verify every tools/**/*.py imports only Python stdlib or local repo modules."""
    stdlib = sys.stdlib_module_names
    local_mods = {"tools"}
    for p in (ROOT / "tools").glob("*.py"):
        local_mods.add(p.stem)
    for p in (ROOT / "tools" / "taipei").glob("*.py"):
        local_mods.add(p.stem)
    count = 0
    for p in sorted((ROOT / "tools").rglob("*.py")):
        count += 1
        tree = ast.parse(p.read_text(encoding="utf-8"), str(p))
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    top = alias.name.split(".")[0]
                    if top not in stdlib and top not in local_mods:
                        errors.append(
                            f"External Python import '{top}' in {p.relative_to(ROOT)}:{node.lineno} (stdlib-only rule)"
                        )
            elif isinstance(node, ast.ImportFrom):
                if node.level == 0 and node.module:
                    top = node.module.split(".")[0]
                    if top not in stdlib and top not in local_mods:
                        errors.append(
                            f"External Python import '{top}' in {p.relative_to(ROOT)}:{node.lineno} (stdlib-only rule)"
                        )
    return count


def check_cpp_compiler_guards(errors: list[str]) -> int:
    """Forbid GCC 11 missing headers and local non-static constexpr std::array (ASan hang guard)."""
    files: list[pathlib.Path] = []
    for base in ("src", "tools", "tests"):
        d = ROOT / base
        if not d.is_dir():
            continue
        for p in sorted(d.rglob("*")):
            if p.is_file() and p.suffix in (".h", ".hpp", ".cpp"):
                files.append(p)
    forbidden = ("#include <expected>", "#include <format>", "#include <print>")
    local_arr = re.compile(r"^\s+constexpr\s+std::array<")
    for p in files:
        text = p.read_text(encoding="utf-8", errors="ignore")
        rel = p.relative_to(ROOT)
        for inc in forbidden:
            if inc in text:
                errors.append(f"Forbidden GCC 11 header '{inc}' in {rel}")
        for lineno, line in enumerate(text.splitlines(), 1):
            if local_arr.match(line) and "static" not in line:
                errors.append(
                    f"Local non-static constexpr std::array in {rel}:{lineno} (use static constexpr for GCC 11 ASan safety)"
                )
    return len(files)


def check_wasm_header_guards(errors: list[str]) -> int:
    """Ensure every desktop-only header fails compile immediately with #error if included under __wasm__."""
    desktop_only = (
        "src/gfx/gfx.h",
        "src/gfx/gl_defs.h",
        "src/gfx/gl_loader.h",
        "src/platform/platform.h",
        "src/platform/touch_gesture.h",
        "src/scene/async_updater.h",
        "src/scene/console_cmd.h",
        "src/tracer/shader_sources.h",
        "src/tracer/tracer.h",
        "src/io/obj_loader.h",
        "src/io/scene_loader.h",
        "src/ui/ui.h",
        "src/ui/font8x8.h",
        "src/ui/ttf_font.h",
        "src/ui/embedded_cjk_ttf.h",
    )
    for rel in desktop_only:
        p = ROOT / rel
        if not p.is_file():
            errors.append(f"Missing expected desktop-only header: {rel}")
            continue
        txt = p.read_text(encoding="utf-8", errors="ignore")
        if "#ifdef __wasm__" not in txt or "#error" not in txt:
            errors.append(f"Desktop-only header {rel} missing '#ifdef __wasm__' + '#error' compile guard")
    return len(desktop_only)


def check_hero_registry(errors: list[str]) -> int:
    """Validate tools/taipei/heroes/ SSOT registry, provenance, catalog.json, and OBJ/RTH1 assets."""
    if str(ROOT) not in sys.path:
        sys.path.insert(0, str(ROOT))
    from tools.taipei.heroes.registry import HERO_REGISTRY
    from tools.taipei.heroes.validate import validate_registry

    for err in validate_registry():
        errors.append(f"Hero registry: {err}")
    return len(HERO_REGISTRY)


def is_skill_leaf(rel: pathlib.Path) -> bool:
    parts = rel.parts
    return len(parts) == 3 and parts[0] == ".agents" and parts[1] == "skills"


def main() -> int:
    errors: list[str] = []
    checked = 0

    for dirpath, dirnames, _filenames in os.walk(ROOT):
        dirnames[:] = sorted(d for d in dirnames if d not in EXCLUDED_DIRS)
        current = pathlib.Path(dirpath)
        rel = current.relative_to(ROOT)
        checked += 1

        if is_skill_leaf(rel):
            expected = current / "SKILL.md"
        elif rel == pathlib.Path(".github"):
            expected = current / "ABOUT.md"
            if (current / "README.md").exists():
                errors.append(
                    "Forbidden .github/README.md found (overrides root README.md on GitHub; use .github/ABOUT.md)"
                )
        else:
            expected = current / "README.md"

        if not expected.is_file():
            errors.append(f"Missing {expected.relative_to(ROOT)}")
        elif expected.stat().st_size == 0:
            errors.append(f"Empty {expected.relative_to(ROOT)}")

    if not AGENTS_MD.is_file():
        errors.append("Missing AGENTS.md")
    else:
        size = AGENTS_MD.stat().st_size
        if size > AGENTS_MAX_BYTES:
            errors.append(
                f"AGENTS.md too large ({size} bytes > {AGENTS_MAX_BYTES} byte token-budget cap)"
            )
    wasm_used, wasm_total = check_wasm_exports(errors)
    gpu_structs = check_gpu_struct_parity(errors)
    py_tools = check_python_stdlib_only(errors)
    cpp_files = check_cpp_compiler_guards(errors)
    wasm_guards = check_wasm_header_guards(errors)
    hero_count = check_hero_registry(errors)

    if errors:
        for e in errors:
            print(f"[docs] ERROR: {e}", file=sys.stderr)
        return 1

    agents_size = AGENTS_MD.stat().st_size
    print(
        f"[docs] OK: {checked} dirs documented; "
        f"AGENTS.md={agents_size}/{AGENTS_MAX_BYTES} B; "
        f"{wasm_used}/{wasm_total} Wasm exports; "
        f"{gpu_structs} GPU structs in parity; "
        f"{py_tools} stdlib-only py tools; "
        f"{cpp_files} C++ files clean; "
        f"{wasm_guards} Wasm #error guards; "
        f"{hero_count} heroes verified"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
