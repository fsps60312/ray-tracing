# `tools/`

Zero-dependency developer automation scripts and headless utilities (C++23 + Python 3 stdlib only).

## Files
- `render_cli.cpp` — headless renderer with auto GPU acceleration (EGL GL 4.3 Compute → GL 3.3+ Fragment FBO with `texelFetch` BVH data textures → CPU fallback; `--scene <id|all>` or `--file <path.obj|path.scene>`).
- `gen_assets.py` — stdlib-only generator for curated portable assets under `assets/` (`.obj`/`.mtl`/`.png`/`.scene`).
- `ppm_to_png.py` — stdlib-only (`zlib` + `struct`) binary PPM (`P6`) → PNG converter (`--remove-ppm`).
- `build_web.py` — extracts and validates `web/blogspot-embed.html` from `web/index.html` (checks markers, scoped CSS, version sync, balanced tags, and `node --check`).
- `bump_version.py` — SemVer 2.0.0 version bumper & drift checker (`--check`).
- `check_docs.py` — verifies every repo directory has a non-empty `README.md` (`.github/ABOUT.md` for `.github/`, forbidding `.github/README.md`; `SKILL.md` for skill leaf folders) and enforces the `AGENTS.md` 4 KB token-budget cap.

## Notes
- Add new repetitive workflows here and wire them into `Makefile` (`make check`) to save time and AI tokens.
