#!/usr/bin/env python3
"""Verify every repository directory has documentation and AGENTS.md stays lean.

Rules:
  - Every directory at every depth (excluding build/cache/.git) must contain a
    non-empty README.md, except:
      * .github/ which must contain ABOUT.md (and must NOT contain README.md,
        because GitHub displays .github/README.md instead of the root README.md).
      * skill leaf folders under .agents/skills/<name>/ which must contain SKILL.md.
  - AGENTS.md must stay <= 4096 bytes to protect the always-on AI token budget.

Usage:
  python3 tools/check_docs.py
"""

from __future__ import annotations

import os
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXCLUDED_DIRS = {".git", "build", "data", ".tools", "__pycache__", ".zig-cache"}
AGENTS_MD = ROOT / "AGENTS.md"
AGENTS_MAX_BYTES = 4096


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
    if errors:
        for e in errors:
            print(f"[docs] ERROR: {e}", file=sys.stderr)
        return 1

    agents_size = AGENTS_MD.stat().st_size
    print(f"[docs] OK: {checked} directories documented; AGENTS.md = {agents_size}/{AGENTS_MAX_BYTES} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
