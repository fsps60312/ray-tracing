#!/usr/bin/env python3
"""Zero-dependency deterministic module & library index generator.

Scans the repository (C++23 headers, Makefile WASM_SRCS, Wasm RT_EXPORT C-ABI surface,
web/src/ JS bundle order, Python tools via AST, and assets/ catalogs) and writes
docs/MODULE_INDEX.md so developers and specialized subagents can find reusable libraries
and SSOT boundaries without reading dozens of files into context.

Usage:
  python3 tools/gen_module_index.py
  python3 tools/gen_module_index.py --check
"""

from __future__ import annotations

import argparse
import ast
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_MD = ROOT / "docs" / "MODULE_INDEX.md"

_SRC_ORDER = ("math", "io", "scene", "physics", "platform", "gfx", "ui", "tracer", "wasm")

_STRUCT_RE = re.compile(r"^\s*(?:struct|class|enum\s+class)\s+([A-Za-z_][A-Za-z0-9_]*)\s*(?::[^;{]*\{|\{)")
_EXPORT_RE = re.compile(r"\bRT_EXPORT\s*\(\s*(rt_[A-Za-z0-9_]+)\s*\)")
_JS_FUNC_RE = re.compile(r"^\s*(?:async\s+)?function\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(", re.M)
_JS_WIN_RE = re.compile(r"\bwindow\.([A-Za-z_][A-Za-z0-9_]*)\s*=")
_WASM_GUARD_RE = re.compile(r"#\s*error\b.*(?:wasm|desktop|WASM)", re.I)


def _parse_makefile_wasm_srcs() -> set[str]:
    mk = (ROOT / "Makefile").read_text(encoding="utf-8")
    m = re.search(r"^WASM_SRCS\s*:=\s*(.*?)(?:\n\n|\n[A-Z_]+\s*:=)", mk, re.S | re.M)
    if not m:
        return set()
    block = m.group(1)
    # Expand $(PHYSICS_SRCS) if referenced.
    if "$(PHYSICS_SRCS)" in block:
        pm = re.search(r"^PHYSICS_SRCS\s*:=\s*(.*?)(?:\n\n|\n[A-Z_]+\s*:=)", mk, re.S | re.M)
        if pm:
            block = block.replace("$(PHYSICS_SRCS)", pm.group(1))
    return set(re.findall(r"src/[A-Za-z0-9_/]+\.cpp", block))


def _first_doc_comment_cpp(text: str) -> str:
    for line in text.splitlines():
        s = line.strip()
        if not s or s == "#pragma once" or s.startswith("#include"):
            continue
        if s.startswith("//"):
            txt = s[2:].strip()
            if txt:
                return txt[:110]
        elif s.startswith("namespace ") or s.startswith("struct ") or s.startswith("class "):
            break
    return ""


def _extract_cpp_types(text: str, limit: int = 16) -> list[str]:
    types: list[str] = []
    seen: set[str] = set()
    in_anon = False
    for raw in text.splitlines():
        s = raw.strip()
        if s == "namespace {":
            in_anon = True
            continue
        if in_anon:
            continue
        if s.endswith(";"):
            continue
        m = _STRUCT_RE.match(raw)
        if m:
            name = m.group(1)
            if name not in seen and not name.startswith("k"):
                seen.add(name)
                types.append(name)
                if len(types) >= limit:
                    break
    return types


def _collect_cpp_section(wasm_srcs: set[str]) -> list[str]:
    lines = [
        "## 1. C++23 Engine Libraries (`src/`)",
        "",
        "| Module | Header | Targets | Key Types | Summary |",
        "| :--- | :--- | :--- | :--- | :--- |",
    ]
    src_root = ROOT / "src"
    if (src_root / "version.h").exists():
        vtxt = (src_root / "version.h").read_text(encoding="utf-8", errors="ignore")
        vsum = _first_doc_comment_cpp(vtxt) or "Compile-time SemVer 2.0.0 constants synced from VERSION."
        lines.append(f"| `src/` | `src/version.h` | Header-only (Desktop + Wasm) | — | {vsum} |")
    for sub in _SRC_ORDER:
        d = src_root / sub
        if not d.is_dir():
            continue
        for hdr in sorted(d.glob("*.h")):
            rel = hdr.relative_to(ROOT).as_posix()
            txt = hdr.read_text(encoding="utf-8", errors="ignore")
            cpp_rel = rel[:-2] + ".cpp"
            desktop_only = bool(_WASM_GUARD_RE.search(txt))
            if desktop_only:
                target = "Desktop only (`#error` on Wasm)"
            elif cpp_rel in wasm_srcs or sub in ("math", "wasm"):
                target = "Desktop + Wasm"
            elif not (ROOT / cpp_rel).exists():
                target = "Header-only"
            else:
                target = "Desktop / Shared hdr"
            types = _extract_cpp_types(txt)
            type_s = ", ".join(f"`{t}`" for t in types) if types else "—"
            summary = _first_doc_comment_cpp(txt) or "—"
            summary = summary.replace("|", "\\|")
            lines.append(f"| `{sub}/` | `{rel}` | {target} | {type_s} | {summary} |")
    lines.append("")
    return lines


def _collect_wasm_exports() -> list[str]:
    api = (ROOT / "src" / "wasm" / "wasm_api.cpp").read_text(encoding="utf-8", errors="ignore")
    exports = _EXPORT_RE.findall(api)
    groups: dict[str, list[str]] = {}
    for name in exports:
        parts = name.split("_")
        if len(parts) >= 2 and parts[0] == "rt":
            if parts[1] in ("alloc", "free", "last", "export"):
                grp = "memory / error"
            else:
                grp = f"rt_{parts[1]}_*"
        else:
            grp = "other"
        groups.setdefault(grp, []).append(name)

    lines = [
        f"## 2. WebAssembly C-ABI SSOT Surface (`src/wasm/wasm_api.cpp`, {len(exports)} exports)",
        "",
        "| Domain | Count | Exports |",
        "| :--- | ---: | :--- |",
    ]
    for grp in sorted(groups):
        names = groups[grp]
        preview = ", ".join(f"`{n}`" for n in names[:10])
        if len(names) > 10:
            preview += f" *(+{len(names) - 10} more)*"
        lines.append(f"| `{grp}` | {len(names)} | {preview} |")
    lines.append("")
    return lines


def _parse_web_readme_descs() -> dict[str, str]:
    out: dict[str, str] = {}
    p = ROOT / "web" / "src" / "README.md"
    if not p.exists():
        return out
    for raw in p.read_text(encoding="utf-8").splitlines():
        m = re.match(r"^\|\s*`([^`]+)`\s*\|\s*(.*?)\s*\|$", raw)
        if m:
            out[m.group(1)] = m.group(2)
    return out


def _collect_web_section() -> list[str]:
    bw = (ROOT / "tools" / "build_web.py").read_text(encoding="utf-8")
    m = re.search(r"JS_ORDER\s*=\s*\[(.*?)\]", bw, re.S)
    js_order = re.findall(r'"([^"]+\.js)"', m.group(1)) if m else []
    descs = _parse_web_readme_descs()

    lines = [
        "## 3. Web Preview Modules (`web/src/`, bundled by `tools/build_web.py`)",
        "",
        "| Order | File | Key Functions / Globals | Responsibility |",
        "| ---: | :--- | :--- | :--- |",
    ]
    for idx, fname in enumerate(["styles.css", "markup.html"] + js_order, start=0):
        fpath = ROOT / "web" / "src" / fname
        order_s = "CSS" if fname == "styles.css" else ("HTML" if fname == "markup.html" else str(idx - 1))
        keys_s = "—"
        if fpath.exists() and fname.endswith(".js"):
            txt = fpath.read_text(encoding="utf-8", errors="ignore")
            fns = [n for n in _JS_FUNC_RE.findall(txt) if not n.startswith("_")]
            wins = [f"window.{w}" for w in sorted(set(_JS_WIN_RE.findall(txt)))]
            picked = (wins + fns)[:6]
            if picked:
                keys_s = ", ".join(f"`{k}`" for k in picked)
                if len(wins) + len(fns) > 6:
                    keys_s += f" *(+{len(wins) + len(fns) - 6})*"
        resp = descs.get(fname, "—").replace("|", "\\|")
        lines.append(f"| {order_s} | `web/src/{fname}` | {keys_s} | {resp} |")
    lines.append("")
    return lines


def _collect_python_dir(label: str, d: pathlib.Path) -> list[str]:
    lines = [
        f"### {label} (`{d.relative_to(ROOT).as_posix()}/`)",
        "",
        "| Script | Public API (`class` / `def`) | Summary |",
        "| :--- | :--- | :--- |",
    ]
    for py in sorted(d.glob("*.py")):
        if py.name == "__init__.py":
            continue
        rel = py.relative_to(ROOT).as_posix()
        src = py.read_text(encoding="utf-8", errors="ignore")
        try:
            tree = ast.parse(src, filename=rel)
            doc = (ast.get_docstring(tree) or "").splitlines()
            summary = doc[0].strip()[:100] if doc else "—"
            syms = [
                n.name
                for n in tree.body
                if isinstance(n, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef))
                and not n.name.startswith("_")
                and n.name != "main"
            ]
        except SyntaxError:
            summary = "*(parse error)*"
            syms = []
        sym_s = ", ".join(f"`{s}`" for s in syms[:6])
        if len(syms) > 6:
            sym_s += f" *(+{len(syms) - 6})*"
        if not sym_s:
            sym_s = "CLI (`main`)"
        summary = summary.replace("|", "\\|")
        lines.append(f"| `{rel}` | {sym_s} | {summary} |")
    lines.append("")
    return lines


def _collect_tools_section() -> list[str]:
    lines = ["## 4. Zero-Dependency Tools (`tools/`)", ""]
    lines.extend(_collect_python_dir("Root Python Tools", ROOT / "tools"))
    if (ROOT / "tools" / "taipei").is_dir():
        lines.extend(_collect_python_dir("Taipei Open-Data Pipeline", ROOT / "tools" / "taipei"))
    cpp_tools = sorted((ROOT / "tools").glob("*.cpp"))
    if cpp_tools:
        lines.append("### C++23 CLI Tools")
        lines.append("")
        for cp in cpp_tools:
            lines.append(f"- `{cp.relative_to(ROOT).as_posix()}`")
        lines.append("")
    return lines


def _collect_assets_section() -> list[str]:
    props_dir = ROOT / "assets" / "props"
    scenes_dir = ROOT / "assets" / "scenes"
    prop_objs = sorted(props_dir.glob("*.obj")) if props_dir.is_dir() else []
    scene_files = sorted(scenes_dir.iterdir()) if scenes_dir.is_dir() else []
    lines = [
        "## 5. Canonical Assets & Replay Catalogs (`assets/`)",
        "",
        f"- **Reusable 3D Props (`assets/props/`):** `{len(prop_objs)}` `.obj` units (shared `prop_atlas.png`).",
        "- **Data Config SSOTs:** `tools/taipei/street_config.json` (urban rules, clearances & prop layout config).",
        "- **Scene & Camera Catalogs (`assets/scenes/`):**",
    ]
    for sf in scene_files:
        if sf.name == "README.md" or sf.is_dir():
            continue
        lines.append(f"  - `{sf.relative_to(ROOT).as_posix()}`")
    lines.append("")
    return lines


def generate_index() -> str:
    wasm_srcs = _parse_makefile_wasm_srcs()
    parts = [
        "# Module & Library Index",
        "",
        "<!-- Auto-generated by tools/gen_module_index.py — do not edit by hand. -->",
        "",
        "Deterministic catalog of reusable C++23 libraries, Wasm C-ABI SSOT exports, Web Preview modules, zero-dep Python/C++ tools, and canonical asset catalogs. Regenerate with `python3 tools/gen_module_index.py` (drift check: `--check`).",
        "",
    ]
    parts.extend(_collect_cpp_section(wasm_srcs))
    parts.extend(_collect_wasm_exports())
    parts.extend(_collect_web_section())
    parts.extend(_collect_tools_section())
    parts.extend(_collect_assets_section())
    return "\n".join(parts)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Generate or verify docs/MODULE_INDEX.md.")
    ap.add_argument("--check", action="store_true", help="Exit non-zero if docs/MODULE_INDEX.md is out of date.")
    args = ap.parse_args(argv)

    rendered = generate_index()
    if args.check:
        if not OUT_MD.exists():
            print("[module_index] FAIL: docs/MODULE_INDEX.md missing — run python3 tools/gen_module_index.py", file=sys.stderr)
            return 1
        current = OUT_MD.read_text(encoding="utf-8")
        if current != rendered:
            print("[module_index] FAIL: docs/MODULE_INDEX.md is stale — run python3 tools/gen_module_index.py", file=sys.stderr)
            return 1
        print("[module_index] OK: docs/MODULE_INDEX.md up to date")
        return 0

    OUT_MD.write_text(rendered, encoding="utf-8")
    print(f"[module_index] Wrote {OUT_MD.relative_to(ROOT)} ({len(rendered)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
