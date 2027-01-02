# `tools/`

Zero-dependency developer automation scripts and headless utilities (C++23 + Python 3 stdlib only).

## Files
- `render_cli.cpp` — headless CLI (`--scene <id|all>`, `--file <path>`, or `--script <script.json>` sequence mode), `--cam`, `--ground-res`, `--tri-budget`, `--fps/--start-frame/--end-frame/--frame-prefix`, `--sun/--sky/--haze/--sun-direct` lighting overrides, `--live-ppm PATH` / `--live-interval SEC` atomic halfway-rendered preview snapshots, `--gpu-info` JSON probe, multi-threaded CPU renderer, and PPM writer using `src/math/color.h`.
- `render_video.py` — zero-dep JSON camera script to H.264 `yuv420p` `.mp4` recorder wrapping persistent `render_cli --script` + optional `ffmpeg` muxing (with `--sample-png-dir` start/mid/end inspection exports and graceful fallback when `ffmpeg` is absent).
- `render_views.py` — replayable JSON-driven multi-view render runner wrapping `render_cli` + `ppm_to_png.py` (`orbit`/`look_at` cameras, lighting presets, `preview`/`official` profiles, `--live-ppm`, optional `--open-window`, `render_manifest.json`).
- `goto_view.py` — zero-dep gallery view locator & replayable switch-camera launcher (`--list`, `--print-only`, `--export-json`, WGS84 + world XZ + Web Preview `?view=` URL + `./build/raytracer --cam ...` CLI command).
- `sync_gallery_views.py` — idempotent `docs/GALLERY.md` location & `<details><summary>Switch Camera Cmd</summary>` footer syncer backed by `goto_view.py` (`--check` mode for deterministic verification).
- `sample_taipei_view.py` — zero-dep random Taipei viewpoint sampler (`RTG1` + `districts/*.scene` LOS culling, stratified `street`/`alley`/`intersection`/`riverside`/`park`/`aerial` modes, deterministic `--seed`, optional `--free-angle`, writes `samples.json` & renders PNGs via `render_cli`).
- `live_preview.py` — zero-dep standalone live halfway-rendered preview server & optional desktop app-window opener (`--ppm`, `--open-only`), shared by `dev_dashboard.py` (`/live`, `/api/live-preview`, `/live-preview.png`).
- `render_egl.h/.cpp` — headless EGL/WGL GPU backend (GL 4.3 Compute → GL 3.3+ Fragment FBO) with `render_scene_gpu_session()` persistent multi-frame shader/FBO/SSBO/atlas caching and in-place `glTexSubImage2D` detail updates.
- `png_util.py` — stdlib-only (`zlib` + `struct`) RGB/RGBA PNG encoder & decoder shared by `ppm_to_png.py`, `gen_assets.py`, `compress_rtb.py`, and `taipei/`.
- `pack_rtb.cpp` — packs any `.scene`/`.obj` into a raw `RTB1` binary with prebuilt C++ 8-bin SAH BVH and deduplicated indexed vertices.
- `compress_rtb.py` — PNG-encodes the `RTB1` atlas and zlib-compresses its geometry/BVH payload (~4.2× smaller).
- `dev_dashboard.py` — zero-dep local web dashboard (`make dashboard`, `http://127.0.0.1:8765`) for live halfway render preview (inline card + `/live` pop-out), live CPU/RAM/GPU telemetry (`/proc`, EGL `--gpu-info`, `nvidia-smi`/DRM/WSL2 `typeperf.exe`), task progress % & ETA (`[progress]` + nested rollup + heuristic fallback), `/proc` process monitoring, background task log tailing, whitelisted quick actions (incl. `preview-taipei`), render gallery + side-by-side comparison, and local `/web/` preview hosting.
- `build_web.py` — atomically bundles `web/src/` + `VERSION` + zlib-compressed base64 `build/rt_core.wasm` + GLSL (`src/tracer/shader_sources.h`) + presets (`src/scene/preset_scenes.h`, `assets/scenes/crystal_shrine.scene`) into self-contained `web/index.html` and `web/blogspot-embed.html` with strict `.rt-app` CSS scoping parser, WGSL `<= 8` storage-buffer check, zero-CDN check, and `node --check`.
- `build_cjk_font.py` — zero-dep TrueType subsetter & 4×-supersampled scanline rasterizer building `src/ui/embedded_cjk_ttf.h` (2,113 Taipei codepoints, UPEM=256, ~201 KB zlib) from DejaVu Sans + Droid Sans Fallback, and exposing `rasterize_ttf_text_rgb()` to `tools/taipei/prop_textures.py`.
- `test_wasm.mjs` — zero-dep deterministic Wasm verifier (`make test-wasm`) checking allowed WASI imports, `CameraScript` export/parse/eval round-trip (`< 1e-4`), `RTP1` overview + street LOD rebuild, C++ SIMD `TriGeom`/`TriShade` split, 3-ring `2048px` ground detail, and peak/delta linear memory bounds.
- `bench_web.mjs` — zero-dep deterministic headless Chrome WebGPU verifier & benchmark runner (`make test-web`) using a WSL2-safe HTTP-injector harness (no CDP ports needed), early `GPUDevice` `uncapturederror` hooks, optional PNG screenshots, preset smoke tests, Taipei `RTP1` load & street replay + export round-trip, and PowerShell `-EncodedCommand` cleanup (`CLEANUP_REMAINING=0`).
- `gen_assets.py` — stdlib-only parallel generator (`ProcessPoolExecutor`, sequential fallback) for curated portable assets under `assets/` (`.obj`/`.mtl`/`.png`/`.scene`).
- `ppm_to_png.py` — binary PPM (`P6`) → PNG converter (`--remove-ppm`) backed by `png_util.py`, compressing multiple files concurrently via `ThreadPoolExecutor`.
- `bump_version.py` — SemVer 2.0.0 version bumper & drift checker (`--check`); invokes `build_web.py` on bump.
- `taipei/` — modular zero-dep open-data pipeline for all 12 Taipei City districts (`taipei/README.md`).
- `check_docs.py` — verifies every repo directory has a non-empty `README.md` (`.github/ABOUT.md` for `.github/`, forbidding `.github/README.md`; `SKILL.md` for skill leaf folders), `AGENTS.md <= 4096 B`, 100% `RT_EXPORT` liveness, C++↔GLSL↔WGSL GPU struct parity, Python stdlib-only AST imports, GCC 11/ASan C++ safety, and desktop-only Wasm `#error` header guards.
- `gen_module_index.py` — zero-dep deterministic generator (`--check` drift mode) for `docs/MODULE_INDEX.md`, indexing C++23 headers, `RT_EXPORT` Wasm C-ABI exports, `web/src/` modules, Python/C++ tools via AST, and `assets/` catalogs.

## Notes
- Add new repetitive workflows here and wire them into `Makefile` (`make check`) to save time and AI tokens.
