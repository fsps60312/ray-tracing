#!/usr/bin/env python3
"""Zero-dependency deterministic module & library index generator.

Scans the repository (C++23 headers, Makefile WASM_SRCS, Wasm RT_EXPORT C-ABI surface,
web/src/ JS bundle order, Python tools via AST, and assets/ catalogs) and writes
docs/MODULE_INDEX.md so developers and specialized subagents can find reusable libraries
and SSOT boundaries without reading dozens of files into context.

Usage:
  python3 tools/gen_module_index.py
  python3 tools/gen_module_index.py --check
  python3 tools/gen_module_index.py --shards
  python3 tools/gen_module_index.py --domain cpp-io
  python3 tools/gen_module_index.py --query concave
  python3 tools/gen_module_index.py --dedup
"""

from __future__ import annotations

import argparse
import ast
from dataclasses import dataclass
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


_CPP_FREE_FN_RE = re.compile(
    r"^(?:\[\[[^\]]+\]\]\s*)*(?:inline\s+|constexpr\s+|static\s+|extern\s+)*"
    r"(?:const\s+)?[A-Za-z_][A-Za-z0-9_:<>,\s*&]*?\s+([A-Za-z_][A-Za-z0-9_]*)\s*\("
)
_CPP_FN_SKIP = frozenset({"if", "for", "while", "switch", "return", "catch", "sizeof", "alignof", "static_assert", "decltype"})
_DEDUP_IGNORE = frozenset({
    "main", "init", "reset", "update", "render", "draw", "load", "save", "clear", "size",
    "empty", "close", "open", "run", "parse", "format", "read", "write", "get", "set",
    "near", "clamp", "clampf", "lerp", "cross", "dot", "length", "normalize", "min", "max",
    "resize", "step", "apply", "build", "check", "test", "summary", "status", "info",
    "tojson", "fromjson", "tostring", "fromstring", "helper", "dispatch", "handle",
})

_DOMAIN_ORDER = (
    "cpp-core",
    "cpp-io",
    "cpp-scene-physics",
    "cpp-ui-gfx",
    "wasm-web",
    "tools-root",
    "tools-taipei",
)


@dataclass(frozen=True)
class SymbolEntry:
    domain: str
    lang: str
    rel_path: str
    line_no: int
    kind: str
    name: str
    norm_key: str
    is_public: bool
    summary: str


def _normalize_sym(name: str) -> str:
    s = name.strip()
    if s.startswith("window."):
        s = s[7:]
    if s.startswith("rt_"):
        s = s[3:]
    s = s.lstrip("_")
    return re.sub(r"[^a-z0-9]", "", s.lower())


def _cpp_domain_for(sub: str) -> str:
    if sub in ("math", "tracer", ""):
        return "cpp-core"
    if sub == "io":
        return "cpp-io"
    if sub in ("scene", "physics"):
        return "cpp-scene-physics"
    return "cpp-ui-gfx"


def _scan_all_symbols() -> list[SymbolEntry]:
    """Deterministic full-repo symbol scan shared by --shards, --domain, --query, and --dedup."""
    entries: list[SymbolEntry] = []

    # 1. C++ headers
    src_root = ROOT / "src"
    hdrs: list[tuple[str, pathlib.Path]] = []
    if (src_root / "version.h").exists():
        hdrs.append(("", src_root / "version.h"))
    for sub in _SRC_ORDER:
        d = src_root / sub
        if d.is_dir():
            for hdr in sorted(d.glob("*.h")):
                hdrs.append((sub, hdr))
    for sub, hdr in hdrs:
        rel = hdr.relative_to(ROOT).as_posix()
        dom = _cpp_domain_for(sub)
        txt = hdr.read_text(encoding="utf-8", errors="ignore")
        doc = _first_doc_comment_cpp(txt) or "—"
        in_anon = False
        brace_depth = 0
        for lineno, raw in enumerate(txt.splitlines(), start=1):
            s = raw.strip()
            if s.startswith("//") or s.startswith("#") or not s:
                continue
            if s == "namespace {":
                in_anon = True
                continue
            if not in_anon:
                ms = _STRUCT_RE.match(raw)
                if ms and not s.endswith(";"):
                    nm = ms.group(1)
                    if not nm.startswith("k"):
                        entries.append(SymbolEntry(dom, "cpp", rel, lineno, "type", nm, _normalize_sym(nm), True, doc))
                elif brace_depth <= 1 and not raw.startswith("    "):
                    mf = _CPP_FREE_FN_RE.match(s)
                    if mf:
                        nm = mf.group(1)
                        if nm not in _CPP_FN_SKIP and not nm.startswith("operator"):
                            entries.append(SymbolEntry(dom, "cpp", rel, lineno, "fn", nm, _normalize_sym(nm), True, doc))
            brace_depth += raw.count("{") - raw.count("}")
            if brace_depth <= 0:
                brace_depth = 0
                in_anon = False

    # 2. Wasm RT_EXPORT C-ABI surface
    api_p = src_root / "wasm" / "wasm_api.cpp"
    if api_p.exists():
        rel = api_p.relative_to(ROOT).as_posix()
        for lineno, raw in enumerate(api_p.read_text(encoding="utf-8", errors="ignore").splitlines(), start=1):
            for nm in _EXPORT_RE.findall(raw):
                entries.append(SymbolEntry("wasm-web", "wasm", rel, lineno, "wasm_export", nm, _normalize_sym(nm), True, "Wasm C-ABI export"))

    # 3. Web JS modules
    web_src = ROOT / "web" / "src"
    web_descs = _parse_web_readme_descs()
    if web_src.is_dir():
        for js in sorted(web_src.glob("*.js")):
            rel = js.relative_to(ROOT).as_posix()
            desc = web_descs.get(js.name, "Web Preview module")
            for lineno, raw in enumerate(js.read_text(encoding="utf-8", errors="ignore").splitlines(), start=1):
                mf = re.match(r"^\s*(?:async\s+)?function\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(", raw)
                if mf:
                    nm = mf.group(1)
                    entries.append(SymbolEntry("wasm-web", "js", rel, lineno, "js_fn", nm, _normalize_sym(nm), not nm.startswith("_"), desc))
                for wn in _JS_WIN_RE.findall(raw):
                    entries.append(SymbolEntry("wasm-web", "js", rel, lineno, "js_global", f"window.{wn}", _normalize_sym(wn), True, desc))

    # 4. Python tools (root + taipei)
    for dom, d in (("tools-root", ROOT / "tools"), ("tools-taipei", ROOT / "tools" / "taipei")):
        if not d.is_dir():
            continue
        for py in sorted(d.glob("*.py")):
            if py.name == "__init__.py":
                continue
            rel = py.relative_to(ROOT).as_posix()
            src = py.read_text(encoding="utf-8", errors="ignore")
            try:
                tree = ast.parse(src, filename=rel)
            except SyntaxError:
                continue
            doc_lines = (ast.get_docstring(tree) or "").splitlines()
            doc = doc_lines[0].strip()[:100] if doc_lines else "—"
            for node in tree.body:
                if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                    nm = node.name
                    if nm.startswith("__") and nm.endswith("__"):
                        continue
                    kind = "py_class" if isinstance(node, ast.ClassDef) else "py_def"
                    entries.append(SymbolEntry(dom, "py", rel, node.lineno, kind, nm, _normalize_sym(nm), not nm.startswith("_"), doc))

    return entries


def _print_shards(entries: list[SymbolEntry]) -> None:
    print("| Domain Shard | Files | Public Syms | All Syms |")
    print("| :--- | ---: | ---: | ---: |")
    for dom in _DOMAIN_ORDER:
        sub = [e for e in entries if e.domain == dom]
        files = len({e.rel_path for e in sub})
        pub = sum(1 for e in sub if e.is_public)
        print(f"| `{dom}` | {files} | {pub} | {len(sub)} |")


def _print_domain(entries: list[SymbolEntry], domain: str) -> int:
    if domain not in _DOMAIN_ORDER:
        print(f"[module_index] Unknown domain {domain!r}; valid: {', '.join(_DOMAIN_ORDER)}", file=sys.stderr)
        return 2
    sub = [e for e in entries if e.domain == domain]
    by_file: dict[str, list[SymbolEntry]] = {}
    for e in sub:
        by_file.setdefault(e.rel_path, []).append(e)
    print(f"# Domain Shard: `{domain}` ({len(by_file)} files, {len(sub)} symbols)")
    for rel, syms in sorted(by_file.items()):
        pub = [s for s in syms if s.is_public]
        shown = pub if pub else syms
        names = ", ".join(f"`{s.name}`:{s.line_no}" for s in shown[:12])
        if len(shown) > 12:
            names += f" *(+{len(shown) - 12})*"
        print(f"- `{rel}` — {names}")
    return 0


def _print_query(entries: list[SymbolEntry], term: str, limit: int) -> None:
    q_raw = term.strip().lower()
    q_norm = _normalize_sym(term)
    scored: list[tuple[int, SymbolEntry]] = []
    for e in entries:
        nm_l = e.name.lower()
        path_l = e.rel_path.lower()
        sum_l = e.summary.lower()
        score = 0
        if nm_l == q_raw or (q_norm and e.norm_key == q_norm):
            score = 100
        elif nm_l.startswith(q_raw) or (q_norm and e.norm_key.startswith(q_norm)):
            score = 75
        elif q_raw in nm_l or (q_norm and q_norm in e.norm_key):
            score = 50
        elif q_raw in path_l:
            score = 35
        elif q_raw in sum_l:
            score = 20
        if score > 0:
            if e.is_public:
                score += 5
            scored.append((score, e))
    scored.sort(key=lambda t: (-t[0], t[1].domain, t[1].rel_path, t[1].line_no))
    print(f"# Query `{term}`: {len(scored)} match(es) (showing <= {limit})")
    for _, e in scored[:limit]:
        print(f"- [{e.domain}] `{e.rel_path}:{e.line_no}` ({e.kind}) `{e.name}` — {e.summary[:80]}")


def _print_dedup(entries: list[SymbolEntry], min_files: int, limit: int) -> None:
    groups: dict[str, list[SymbolEntry]] = {}
    for e in entries:
        if len(e.norm_key) < 4 or e.norm_key in _DEDUP_IGNORE:
            continue
        groups.setdefault(e.norm_key, []).append(e)
    dups: list[tuple[int, int, str, list[SymbolEntry]]] = []
    for nk, items in groups.items():
        # Deduplicate multiple lines in same file
        by_file: dict[str, SymbolEntry] = {}
        for it in items:
            by_file.setdefault(it.rel_path, it)
        if len(by_file) >= min_files:
            uniq = sorted(by_file.values(), key=lambda x: (x.domain, x.rel_path, x.line_no))
            langs = len({u.lang for u in uniq})
            dups.append((langs, len(uniq), nk, uniq))
    dups.sort(key=lambda t: (-t[0], -t[1], t[2]))
    print(f"# Cross-File / Cross-Layer Symbol Overlaps (min_files={min_files}, total={len(dups)}, showing <= {limit})")
    for langs, nfiles, nk, uniq in dups[:limit]:
        locs = ", ".join(f"`{u.rel_path}:{u.line_no}` (`{u.name}`)" for u in uniq[:6])
        if len(uniq) > 6:
            locs += f" *(+{len(uniq) - 6})*"
        tag = f"{langs} langs" if langs > 1 else f"{uniq[0].lang}"
        print(f"- `{nk}` ({nfiles} files, {tag}): {locs}")


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Generate, verify, or query docs/MODULE_INDEX.md.")
    ap.add_argument("--check", action="store_true", help="Exit non-zero if docs/MODULE_INDEX.md is out of date.")
    ap.add_argument("--shards", action="store_true", help="Print compact hierarchical domain shard table.")
    ap.add_argument("--domain", default="", help="Print all symbols in a single domain shard (for leaf librarians).")
    ap.add_argument("--query", default="", help="Deterministic ranked symbol/file search across all domains.")
    ap.add_argument("--dedup", action="store_true", help="Detect normalized duplicate/overlapping symbols across files and languages.")
    ap.add_argument("--limit", type=int, default=30, help="Max results for --query / --dedup.")
    ap.add_argument("--min-files", type=int, default=2, help="Minimum distinct files for --dedup.")
    args = ap.parse_args(argv)

    if args.shards or args.domain or args.query or args.dedup:
        entries = _scan_all_symbols()
        if args.shards:
            _print_shards(entries)
            return 0
        if args.domain:
            return _print_domain(entries, args.domain)
        if args.query:
            _print_query(entries, args.query, max(1, args.limit))
            return 0
        if args.dedup:
            _print_dedup(entries, max(2, args.min_files), max(1, args.limit))
            return 0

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
