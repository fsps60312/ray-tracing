# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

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
