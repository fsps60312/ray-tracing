#!/usr/bin/env python3
"""SemVer 2.0.0 version manager and consistency checker.

Usage:
  python3 tools/bump_version.py --check
  python3 tools/bump_version.py [major|minor|patch|X.Y.Z[-prerelease][+build]]
"""

from __future__ import annotations

import datetime as _dt
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
VERSION_FILE = ROOT / "VERSION"
VERSION_HEADER = ROOT / "src" / "version.h"
CHANGELOG_FILE = ROOT / "CHANGELOG.md"
WEB_INDEX = ROOT / "web" / "index.html"

SEMVER_RE = re.compile(
    r"^(?P<major>0|[1-9]\d*)\.(?P<minor>0|[1-9]\d*)\.(?P<patch>0|[1-9]\d*)"
    r"(?:-(?P<pre>[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?"
    r"(?:\+(?P<build>[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*))?$"
)


def parse_semver(value: str) -> tuple[int, int, int, str]:
    m = SEMVER_RE.match(value.strip())
    if not m:
        raise ValueError(f"Invalid SemVer 2.0.0 version: {value!r}")
    return int(m["major"]), int(m["minor"]), int(m["patch"]), value.strip()


def render_version_header(major: int, minor: int, patch: int, ver: str) -> str:
    return (
        "#pragma once\n\n"
        "#include <string_view>\n\n"
        "namespace rt {\n\n"
        f"inline constexpr int kVersionMajor = {major};\n"
        f"inline constexpr int kVersionMinor = {minor};\n"
        f"inline constexpr int kVersionPatch = {patch};\n"
        f'inline constexpr std::string_view kVersionString = "{ver}";\n\n'
        "} // namespace rt\n"
    )


def check_consistency() -> int:
    if not VERSION_FILE.exists():
        print("[version] ERROR: VERSION file missing", file=sys.stderr)
        return 1
    major, minor, patch, ver = parse_semver(VERSION_FILE.read_text(encoding="utf-8"))
    errors: list[str] = []

    if not VERSION_HEADER.exists():
        errors.append("src/version.h missing")
    else:
        hdr = VERSION_HEADER.read_text(encoding="utf-8")
        expected_hdr = render_version_header(major, minor, patch, ver)
        if hdr != expected_hdr:
            errors.append(f"src/version.h does not match VERSION ({ver})")

    if not CHANGELOG_FILE.exists():
        errors.append("CHANGELOG.md missing")
    else:
        cl = CHANGELOG_FILE.read_text(encoding="utf-8")
        if f"## [{ver}]" not in cl:
            errors.append(f"CHANGELOG.md missing heading '## [{ver}]'")

    if not WEB_INDEX.exists():
        errors.append("web/index.html missing")
    else:
        html = WEB_INDEX.read_text(encoding="utf-8")
        if f'data-rt-version="{ver}"' not in html:
            errors.append(f'web/index.html missing data-rt-version="{ver}"')
        if f">v{ver}<" not in html:
            errors.append(f"web/index.html missing visible badge '>v{ver}<'")

    if errors:
        for e in errors:
            print(f"[version] DRIFT: {e}", file=sys.stderr)
        return 1

    print(f"[version] OK: {ver} synced across VERSION, src/version.h, CHANGELOG.md, web/index.html")
    return 0


def bump_version(arg: str) -> int:
    major, minor, patch, current = parse_semver(VERSION_FILE.read_text(encoding="utf-8"))

    if arg == "major":
        new_ver = f"{major + 1}.0.0"
    elif arg == "minor":
        new_ver = f"{major}.{minor + 1}.0"
    elif arg == "patch":
        new_ver = f"{major}.{minor}.{patch + 1}"
    else:
        new_ver = arg

    nmaj, nmin, npat, new_ver = parse_semver(new_ver)
    VERSION_FILE.write_text(f"{new_ver}\n", encoding="utf-8")
    VERSION_HEADER.write_text(render_version_header(nmaj, nmin, npat, new_ver), encoding="utf-8")

    # Sync web/index.html
    if WEB_INDEX.exists():
        html = WEB_INDEX.read_text(encoding="utf-8")
        html, n1 = re.subn(r'data-rt-version="[^"]+"', f'data-rt-version="{new_ver}"', html)
        html, n2 = re.subn(r'(class="rt-badge"[^>]*>)v[^<]+(<)', rf"\g<1>v{new_ver}\g<2>", html)
        WEB_INDEX.write_text(html, encoding="utf-8")
        if n1 == 0 or n2 == 0:
            print("[version] WARN: could not update all version markers in web/index.html", file=sys.stderr)

    # Promote [Unreleased] in CHANGELOG.md
    if CHANGELOG_FILE.exists():
        cl = CHANGELOG_FILE.read_text(encoding="utf-8")
        today = _dt.date.today().isoformat()
        target = f"## [{new_ver}] - {today}"
        if f"## [{new_ver}]" not in cl:
            if "## [Unreleased]" in cl:
                cl = cl.replace(
                    "## [Unreleased]",
                    f"## [Unreleased]\n\n{target}",
                    1,
                )
            else:
                cl += f"\n{target}\n"
            CHANGELOG_FILE.write_text(cl, encoding="utf-8")

    print(f"[version] Bumped {current} -> {new_ver}")
    return check_consistency()


def main(argv: list[str]) -> int:
    if len(argv) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    if argv[1] == "--check":
        return check_consistency()
    return bump_version(argv[1])


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
