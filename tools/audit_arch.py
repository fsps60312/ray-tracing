#!/usr/bin/env python3
"""Zero-dependency deterministic architectural health & smell scanner.

Why: Lets a hierarchical `architecture-auditor` team (root coordinator + domain leaf
     auditors) share context-free deterministic repo-wide findings (file/function size
     hotspots, guard violations, and cross-layer symbol overlaps) without blowing up
     any agent's LLM context window.
Depends on: Python stdlib only + tools/gen_module_index.py (_DOMAIN_ORDER, _DEDUP_IGNORE, _scan_all_symbols).
Used by: architecture-auditor subagents (.agents/skills/codebase-steward/SKILL.md), developers.

Usage:
  python3 tools/audit_arch.py --shards
  python3 tools/audit_arch.py --domain cpp-io
  python3 tools/audit_arch.py --diff
  python3 tools/audit_arch.py --top 20
"""

from __future__ import annotations

import argparse
import ast
from dataclasses import dataclass
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.gen_module_index import _DEDUP_IGNORE, _DOMAIN_ORDER, _scan_all_symbols

LARGE_FILE_LOC = 700
LONG_FN_LOC = 120

_CPP_RAW_NEW_RE = re.compile(r"\b(?:new|delete)\b(?!\s*\()")
_CPP_MALLOC_RE = re.compile(r"\b(?:malloc|calloc|realloc|free)\s*\(")
_JS_EVAL_RE = re.compile(r"\b(?:eval|Function)\s*\(")
_CPP_FN_DEF_RE = re.compile(
    r"^(?:[A-Za-z_][A-Za-z0-9_:<>,\s*&]*?\s+)([A-Za-z_][A-Za-z0-9_:~]*)\s*\([^;]*\)\s*(?:const\s*)?(?:noexcept\s*)?\{"
)
_JS_FN_DEF_RE = re.compile(r"^\s*(?:async\s+)?function\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(")


@dataclass(frozen=True)
class ArchFinding:
    severity: str  # P0, P1, P2
    domain: str
    rel_path: str
    line_no: int
    kind: str
    detail: str


def _domain_for_rel(rel: str) -> str | None:
    if rel.startswith("src/math/") or rel.startswith("src/tracer/") or rel == "src/version.h" or rel == "src/main.cpp":
        return "cpp-core"
    if rel.startswith("src/io/"):
        return "cpp-io"
    if rel.startswith("src/scene/") or rel.startswith("src/physics/"):
        return "cpp-scene-physics"
    if rel.startswith("src/ui/") or rel.startswith("src/gfx/") or rel.startswith("src/platform/"):
        return "cpp-ui-gfx"
    if rel.startswith("src/wasm/") or rel.startswith("web/src/"):
        return "wasm-web"
    if rel.startswith("tools/taipei/"):
        return "tools-taipei"
    if rel.startswith("tools/"):
        return "tools-root"
    return None


def _iter_source_files() -> list[tuple[str, pathlib.Path]]:
    out: list[tuple[str, pathlib.Path]] = []
    for rel_dir, exts in (
        ("src", (".h", ".cpp")),
        ("web/src", (".js",)),
        ("tools", (".py", ".cpp", ".h")),
        ("tools/taipei", (".py",)),
    ):
        d = ROOT / rel_dir
        if not d.is_dir():
            continue
        it = d.rglob("*") if rel_dir == "src" else d.glob("*")
        for p in sorted(it):
            if not p.is_file() or p.suffix not in exts or p.name == "__init__.py":
                continue
            rel = p.relative_to(ROOT).as_posix()
            # Skip generated embedded font header
            if rel == "src/ui/embedded_cjk_ttf.h":
                continue
            dom = _domain_for_rel(rel)
            if dom is not None:
                out.append((dom, p))
    return out


def _scan_brace_long_fns(lines: list[str], fn_re: re.Pattern[str]) -> list[tuple[int, str, int]]:
    out: list[tuple[int, str, int]] = []
    depth = 0
    fn_start = 0
    fn_name = ""
    fn_depth = -1
    for i, raw in enumerate(lines, start=1):
        s = raw.strip()
        if s.startswith("//"):
            continue
        if fn_depth < 0:
            m = fn_re.match(raw)
            if m and not s.startswith(("if ", "for ", "while ", "switch ", "else ")):
                fn_name = m.group(1)
                fn_start = i
                fn_depth = depth
        depth += raw.count("{") - raw.count("}")
        if depth < 0:
            depth = 0
        if fn_depth >= 0 and depth <= fn_depth and "}" in raw:
            span = i - fn_start + 1
            if span > LONG_FN_LOC:
                out.append((fn_start, fn_name, span))
            fn_depth = -1
    return out


def _scan_file(dom: str, path: pathlib.Path) -> tuple[int, list[ArchFinding]]:
    rel = path.relative_to(ROOT).as_posix()
    txt = path.read_text(encoding="utf-8", errors="ignore")
    lines = txt.splitlines()
    loc = len(lines)
    findings: list[ArchFinding] = []

    if loc > LARGE_FILE_LOC:
        sev = "P1" if loc >= 1200 else "P2"
        findings.append(ArchFinding(sev, dom, rel, 1, "large_file", f"{loc} LOC (> {LARGE_FILE_LOC}); candidate for modular split"))

    if path.suffix == ".py":
        try:
            tree = ast.parse(txt, filename=rel)
            for node in ast.walk(tree):
                if isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)) and hasattr(node, "end_lineno") and node.end_lineno:
                    span = node.end_lineno - node.lineno + 1
                    if span > LONG_FN_LOC:
                        sev = "P1" if span >= 250 else "P2"
                        findings.append(ArchFinding(sev, dom, rel, node.lineno, "long_fn", f"`{node.name}()` is {span} LOC (> {LONG_FN_LOC})"))
                elif isinstance(node, ast.Call):
                    for kw in node.keywords:
                        if kw.arg == "shell" and isinstance(kw.value, ast.Constant) and kw.value.value is True:
                            findings.append(ArchFinding("P1", dom, rel, node.lineno, "guard_shell_true", "subprocess shell=True; prefer argv list"))
        except SyntaxError as exc:
            findings.append(ArchFinding("P0", dom, rel, exc.lineno or 1, "syntax_error", str(exc)))
    elif path.suffix in (".h", ".cpp"):
        for start, nm, span in _scan_brace_long_fns(lines, _CPP_FN_DEF_RE):
            sev = "P1" if span >= 250 else "P2"
            findings.append(ArchFinding(sev, dom, rel, start, "long_fn", f"`{nm}()` is {span} LOC (> {LONG_FN_LOC})"))
        if rel != "src/wasm/wasm_api.cpp" and rel != "src/tracer/shader_sources.h":
            for idx, raw in enumerate(lines, start=1):
                s = raw.strip()
                if s.startswith("//") or s.startswith("#") or "= delete" in s:
                    continue
                if _CPP_MALLOC_RE.search(s):
                    findings.append(ArchFinding("P1", dom, rel, idx, "guard_malloc", "raw malloc/free; prefer RAII container"))
                if _CPP_RAW_NEW_RE.search(s) and "std::" not in s and "placement" not in s.lower():
                    findings.append(ArchFinding("P2", dom, rel, idx, "guard_raw_new", "raw new/delete; prefer smart pointer/value"))
    elif path.suffix == ".js":
        for start, nm, span in _scan_brace_long_fns(lines, _JS_FN_DEF_RE):
            sev = "P1" if span >= 250 else "P2"
            findings.append(ArchFinding(sev, dom, rel, start, "long_fn", f"`{nm}()` is {span} LOC (> {LONG_FN_LOC})"))
        for idx, raw in enumerate(lines, start=1):
            s = raw.strip()
            if s.startswith("//"):
                continue
            if _JS_EVAL_RE.search(s):
                findings.append(ArchFinding("P0", dom, rel, idx, "guard_eval", "dynamic eval/Function() call"))

    return loc, findings


def _dedup_findings() -> list[ArchFinding]:
    """Reuse gen_module_index._scan_all_symbols() as SSOT for cross-file/cross-layer overlaps."""
    entries = _scan_all_symbols()
    groups: dict[str, dict[str, object]] = {}
    for e in entries:
        if len(e.norm_key) < 4 or e.norm_key in _DEDUP_IGNORE:
            continue
        groups.setdefault(e.norm_key, {}).setdefault(e.rel_path, e)
    out: list[ArchFinding] = []
    for nk, by_file in sorted(groups.items()):
        if len(by_file) < 2:
            continue
        items = sorted(by_file.values(), key=lambda x: (x.domain, x.rel_path, x.line_no))  # type: ignore[attr-defined]
        langs = len({x.lang for x in items})  # type: ignore[attr-defined]
        peers = ", ".join(f"`{x.rel_path}:{x.line_no}`" for x in items[:4])  # type: ignore[attr-defined]
        if len(items) > 4:
            peers += f" (+{len(items) - 4})"
        sev = "P1" if (langs == 1 and len(items) >= 3) else "P2"
        for it in items:
            out.append(
                ArchFinding(
                    sev,
                    it.domain,  # type: ignore[attr-defined]
                    it.rel_path,  # type: ignore[attr-defined]
                    it.line_no,  # type: ignore[attr-defined]
                    "dedup_overlap",
                    f"normalized `{nk}` in {len(items)} files ({peers})",
                )
            )
    return out


def _git_changed_files(base: str) -> set[str]:
    changed: set[str] = set()
    cmds = [["git", "diff", "--name-only", base]] if base else [["git", "status", "--porcelain"]]
    for cmd in cmds:
        try:
            res = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, check=False)
            for raw in res.stdout.splitlines():
                if not raw.strip():
                    continue
                if base:
                    changed.add(raw.strip())
                else:
                    path_s = raw[3:].strip()
                    if " -> " in path_s:
                        path_s = path_s.split(" -> ", 1)[1].strip()
                    changed.add(path_s)
        except OSError:
            pass
    return changed


def _sev_rank(sev: str) -> int:
    return {"P0": 0, "P1": 1, "P2": 2}.get(sev, 3)


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Deterministic hierarchical architecture auditor.")
    ap.add_argument("--shards", action="store_true", help="Print compact per-domain architectural health summary.")
    ap.add_argument("--domain", default="", help="Print deterministic findings for a single domain shard.")
    ap.add_argument("--diff", nargs="?", const="", default=None, help="Audit only git-modified/untracked files (optional base ref).")
    ap.add_argument("--top", type=int, default=0, help="Print top-N prioritized findings across all domains.")
    ap.add_argument("--limit", type=int, default=35, help="Max findings shown per view.")
    args = ap.parse_args(argv)

    if not (args.shards or args.domain or args.diff is not None or args.top > 0):
        args.shards = True

    files = _iter_source_files()
    file_locs: dict[str, list[int]] = {d: [] for d in _DOMAIN_ORDER}
    all_findings: list[ArchFinding] = []
    for dom, path in files:
        loc, fds = _scan_file(dom, path)
        file_locs[dom].append(loc)
        all_findings.extend(fds)
    all_findings.extend(_dedup_findings())
    all_findings.sort(key=lambda f: (_sev_rank(f.severity), f.domain, f.rel_path, f.line_no))

    if args.shards:
        print("| Domain Shard | Files | Max LOC | >700 LOC | Long Fns | Guard Smells | Dedup Overlaps |")
        print("| :--- | ---: | ---: | ---: | ---: | ---: | ---: |")
        for dom in _DOMAIN_ORDER:
            locs = file_locs[dom]
            sub = [f for f in all_findings if f.domain == dom]
            n_large = sum(1 for f in sub if f.kind == "large_file")
            n_long = sum(1 for f in sub if f.kind == "long_fn")
            n_guard = sum(1 for f in sub if f.kind.startswith("guard_") or f.kind == "syntax_error")
            n_dedup = sum(1 for f in sub if f.kind == "dedup_overlap")
            mx = max(locs) if locs else 0
            print(f"| `{dom}` | {len(locs)} | {mx} | {n_large} | {n_long} | {n_guard} | {n_dedup} |")
        return 0

    if args.domain:
        if args.domain not in _DOMAIN_ORDER:
            print(f"[audit_arch] Unknown domain {args.domain!r}; valid: {', '.join(_DOMAIN_ORDER)}", file=sys.stderr)
            return 2
        sub = [f for f in all_findings if f.domain == args.domain]
        print(f"# Architecture Audit Shard: `{args.domain}` ({len(sub)} findings, showing <= {args.limit})")
        for f in sub[: max(1, args.limit)]:
            print(f"- [{f.severity}] `{f.rel_path}:{f.line_no}` ({f.kind}) — {f.detail}")
        return 0

    if args.diff is not None:
        changed = _git_changed_files(args.diff)
        sub = [f for f in all_findings if f.rel_path in changed]
        print(f"# Architecture Diff Audit ({len(changed)} changed files, {len(sub)} findings, showing <= {args.limit})")
        for f in sub[: max(1, args.limit)]:
            print(f"- [{f.severity}] `{f.rel_path}:{f.line_no}` ({f.kind}) — {f.detail}")
        return 0

    n_top = max(1, args.top)
    print(f"# Architecture Top Findings ({len(all_findings)} total, showing <= {n_top})")
    for f in all_findings[:n_top]:
        print(f"- [{f.severity}] [{f.domain}] `{f.rel_path}:{f.line_no}` ({f.kind}) — {f.detail}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
