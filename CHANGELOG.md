# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.3.1] - 2027-01-01

### Added
- Centimeter-precision 3D intersection streetscape (`tools/taipei/street_detail.py`, `4,872` tris) at Xinyi Rd Sec. 4 & Keelung Rd: raised 20 cm curbs & sidewalks, yellow tactile paving, steel bollards, zebra crosswalks, scooter waiting box, Taiwanese cantilever traffic lights & dual pedestrian signals with emissive red aspects, street lamps, and boulevard trees.
- Configurable vertex precision (`xz_decimals`, `y_decimals`) in `ObjBuilder` (`tools/taipei/geometry.py`).

### Changed
- Replaced elevated `docs/renders/taipei_street_view.png` with a true `1.70 m` pedestrian eye-level 512 SPP render waiting at a red light looking down Xinyi Rd toward Taipei 101.
- Rebuilt `assets/taipei/taipei_city.rtb` (`6.62 MB`, 309,989 tris) and `build/taipei/taipei_city.rtb` (`22.84 MB`, 1,303,491 tris).

## [0.3.0] - 2027-01-01

### Added
- Open-data 12-district Taipei City 3D pipeline (`tools/taipei/`), Mapzen/SRTM `z=12` DEM, 71,389-building full city (`build/taipei/taipei_city.rtb`) + 16,580-building web showcase (`assets/taipei/taipei_city.rtb`), 2-tier OBB urban fabric, 9 bridges, 15 trademark-free landmarks, and `docs/DATA_LICENSES.md`.
- Compact `RTB1` binary scene format (`src/io/rtb_loader.{h,cpp}`, `tools/pack_rtb.cpp`, `tools/compress_rtb.py`) with prebuilt 8-bin SAH BVH (`stack[64]`, near-child-first traversal) + zlib/PNG compression, plus Web `Load Real OSM` button and `.rtb` drag-and-drop.
- Compact `RTG1` vector ground/road format (558 KB, 19,344 OSM road ways) with on-the-fly 1K/2K/4K ground texture synthesizers in C++ (`src/io/ground_gen.{h,cpp}`, `--ground-res`) and Web HTML5 `<canvas>` (`Ground 1K/2K/4K` selector).
- Direct Sun NEE shadows (`u_sun_direct` with MIS sun-disc suppression), golden-hour sky & exponential distance haze (`u_sun_dir_haze`), and Fresnel `Coat` material (`MaterialType::Coat = 4`).
- Official 512 SPP `taipei_city.png` and `taipei_street_view.png` (Xinyi Rd → Taipei 101, 4K roads) renders in `docs/GALLERY.md` and `README.md`.
- Zero-dependency local dev progress dashboard (`tools/dev_dashboard.py`, `make dashboard`) with live CPU/RAM/GPU telemetry (`/proc`, `render_cli --gpu-info`, `nvidia-smi`/DRM/WSL2 `typeperf.exe`), process monitor, task log tailing, whitelisted quick actions, render comparison, and local `/web/` hosting.
- `render_cli` `--cam`, `--out-name`, `--ground-res`, and `--gpu-info` flags.

### Changed
- Deduplicated GLSL shaders, GL definitions, scene presets, and PNG encoder (`tools/png_util.py`) into single sources of truth.
- Added parallel incremental `Makefile` builds (`build/obj/{linux,san,win}` with `-MMD -MP`), multi-threaded `CpuTracer`, and parallel Python asset/PNG tools.

### Fixed
- Mesa D3D12 2 s WDDM TDR and `eglTerminate()` hang on 500k+ triangle street-canyon renders in `tools/render_egl.cpp`.

## [0.2.0] - 2027-01-01

### Added
- Zero-dependency portable 3D asset pipeline under `src/io/`:
  - Pure-C++23 PNG decoder (`png_loader.cpp`, full RFC 1950/1951 DEFLATE inflate + all 5 scanline filters).
  - Wavefront `.obj` + `.mtl` importer (`obj_loader.cpp`, fan-triangulation, negative indices, smooth/flat normals, transforms, `map_Kd` PNG textures).
  - Declarative `.scene` manifest & standalone `.obj` loader (`scene_loader.cpp`) with auto-framing.
- BVH acceleration structure (`src/scene/bvh.cpp`, max depth 28) and shelf-packed `RGBA8` texture atlas (`Scene::finalize()`).
- Shared 16-byte aligned structs `GpuMaterial` (48 B), `GpuTriangle` (112 B), and `GpuBvhNode` (32 B) across C++, OpenGL 4.3 Compute, GL 3.3+ Fragment FBO (`texelFetch` data textures), and WebGPU/WebGL 2.
- Curated showcase scene `crystal_shrine` (*Crystal Shrine*) with generated portable assets under `assets/` (`tools/gen_assets.py`).
- CLI file loading (`./raytracer [path.obj|path.scene]`, `./build/render_cli --file <path>`).
- Web Preview client-side `.obj` / `.mtl` / `.png` file picker & drag-and-drop, JS BVH builder, texture atlas packer, and *Crystal Shrine* preset.

## [0.1.0] - 2026-12-31

### Added
- Zero-dependency C++23 GPU path tracer (OpenGL 4.3 compute shader + `std430` SSBOs) and matching pure-C++ CPU debug path tracer with single-pixel inspection (`Shift + LMB`).
- DIY Win32+WGL and Linux X11+GLX platform layers with RAII handles (`WindowPtr`, `GfxPtr`, `GpuBuffer`, `GpuTexture`, `GpuProgram`).
- DIY immediate-mode UI with compile-time `constexpr` 8x8 ASCII font atlas.
- Multi-scene preset registry (`showcase` / *Studio Spheres* and `cornell_orbs` / *Prism Atrium*) with live scene switching.
- Headless multi-threaded render CLI (`tools/render_cli.cpp`) and zero-dependency PNG converter (`tools/ppm_to_png.py`).
- Self-contained interactive Web Preview (`web/index.html`) using WebGPU compute with automatic WebGL 2 fallback, plus Blogspot embed generator (`tools/build_web.py`) and GitHub Pages workflow.
- SemVer 2.0.0 versioning (`VERSION`, `src/version.h`, `tools/bump_version.py`).
- Documentation (`docs/ARCHITECTURE.md`, `docs/GALLERY.md`) and Antigravity workspace rules/skills (`AGENTS.md`, `.agents/skills/`).
