---
name: release-version
description: >-
  Use this skill when bumping the project version (SemVer 2.0.0), preparing a
  release changelog, regenerating example renders, or tagging a release.
---

# Release Version (SemVer 2.0.0)

1. **Choose bump type:**
   - `patch`: bug fixes, docs, or tooling tweaks with no breaking API/format changes.
   - `minor`: new rendering features, materials, UI controls, scenes, or web capabilities.
   - `major`: breaking architecture or GPU buffer layout changes.
2. **Bump version across all files:**
   ```bash
   python3 tools/bump_version.py <major|minor|patch|X.Y.Z>
   ```
   This updates `VERSION`, `src/version.h`, `web/index.html`, and promotes `[Unreleased]` in `CHANGELOG.md`.
3. **Fill in `CHANGELOG.md`:** Move/summarize entries under the new `## [X.Y.Z] - YYYY-MM-DD` heading.
4. **Refresh renders if visuals changed:**
   ```bash
   make render-examples
   ```
   Inspect updated PNGs in `render/current-images/` and append the release block to `docs/GALLERY.md` and `README.md`.
5. **Run full verification gate & pre-push `practice-guardian` sign-off:**
   ```bash
   make check
   ```
   Send the final pre-push diff/summary to `practice-guardian` (`codebase-steward` skill) and resolve any reported gaps before committing or pushing.
6. **Commit, tag, and push (proactively on meaningful milestones/fixes after `make check` + `practice-guardian` PASS):**
   ```bash
   git add -A
   git commit -m "Release vX.Y.Z"
   git tag -a vX.Y.Z -m "Release vX.Y.Z"
   git push origin main --tags
   ```

## Learned Notes
- Run `make render-examples` **before** `make check` when visuals changed so updated PNGs are verified alongside code.
- `make check` enforces both `tools/bump_version.py --check` (SemVer 2.0.0 sync) and `tools/check_docs.py` (every folder documented + `AGENTS.md` byte cap).
- In sandboxed environments, `.git/` writes (`commit`/`tag`) and SSH (`push`) must run outside the sandbox.

