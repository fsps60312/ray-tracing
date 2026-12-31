# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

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
