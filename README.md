# DIY C++23 Ray Tracer (`v0.1.0`)

A zero-external-dependency **C++23** GPU/CPU path tracer with an OpenGL 4.3 compute backend, a matching pure-C++ CPU debug tracer (`Shift + LMB` pixel inspector), a DIY immediate-mode UI, a multi-scene render gallery, and a self-contained **WebGPU / WebGL 2** browser preview.

### Quick Links

| Preview & Docs | Code & Automation |
| :--- | :--- |
| **[Live Web Preview](https://fsps60312.github.io/ray-tracing/)** (WebGPU / WebGL 2) | **[Source (`src/`)](src/README.md)** — C++23 engine & shaders |
| **[Blogspot Embed](web/blogspot-embed.html)** (source: [`web/index.html`](web/index.html)) | **[Tools (`tools/`)](tools/README.md)** — renderer, PNG, web, version & doc audits |
| **[Render Gallery](docs/GALLERY.md)** — 512 SPP showcases | **[Workspace Skills](.agents/skills/README.md)** — AI runbooks & learned notes |
| **[Architecture](docs/ARCHITECTURE.md)** & **[Changelog](CHANGELOG.md)** | **[Releases](https://github.com/fsps60312/ray-tracing/releases)** · **[Pages Deploy](https://github.com/fsps60312/ray-tracing/actions/workflows/pages.yml)** |

## Example Renders (`v0.1.0`)

| Studio Spheres (`showcase`) | Prism Atrium (`cornell_orbs`) |
| :---: | :---: |
| ![Studio Spheres](docs/renders/showcase.png) | ![Prism Atrium](docs/renders/cornell_orbs.png) |

See [docs/GALLERY.md](docs/GALLERY.md) for render specs and [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for architecture & memory layout details.

## Quick Commands (`Makefile`)

| Command | Action |
| :--- | :--- |
| `make check` | Full gate: version sync check, docs audit, unit tests, ASan+UBSan, Linux build, Windows `.exe` cross-compile, `render-cli`, and web embed build/validation |
| `make check-docs` | Verify every folder has a `README.md` (or `SKILL.md`) and `AGENTS.md` stays <= 4 KB |
| `make win` | Build standalone `build/raytracer.exe` (no Visual Studio; links only `opengl32`, `gdi32`, `user32`) |
| `make linux` | Build native Linux X11/GLX `build/raytracer` |
| `make test` | Run CPU tracer unit & `constexpr` layout tests |
| `make test-san` | Run CPU tracer tests under ASan + UBSan |
| `make render-examples` | Headlessly render all registered scenes to `docs/renders/*.png` |
| `make web` | Extract and validate `web/blogspot-embed.html` from `web/index.html` |
| `make clean` | Remove `build/` |

On native Windows (CMD/PowerShell) with **w64devkit**, **MSYS2**, or **Zig**, run `build_win.bat`.

## Web Preview (GitHub Pages & Blogspot)

* **Live Demo:** **[https://fsps60312.github.io/ray-tracing/](https://fsps60312.github.io/ray-tracing/)**
* **GitHub Pages:** [`.github/workflows/pages.yml`](.github/workflows/pages.yml) deploys `web/` automatically on pushes to `main` touching `web/` or `VERSION`. Enable *Settings → Pages → Source: GitHub Actions* once on GitHub.
* **Blogspot Raw HTML:** Run `make web` and copy-paste the entire contents of [`web/blogspot-embed.html`](web/blogspot-embed.html) directly into a Blogspot post in *HTML view*. All CSS is strictly scoped under `.rt-app` so it will not affect your blog theme.
* **Backend:** Uses **WebGPU Compute** (WGSL storage buffers) when available and automatically falls back to **WebGL 2** ping-pong fragment shaders on older browsers.

## Versioning (SemVer 2.0.0)

* Single source of truth: [`VERSION`](VERSION), synced to `src/version.h`, `CHANGELOG.md`, and `web/index.html`.
* Check sync: `python3 tools/bump_version.py --check`
* Bump version: `python3 tools/bump_version.py [major|minor|patch|X.Y.Z]`

## Controls (Native Desktop)

* **Left-Drag / Right-Drag:** Orbit camera
* **Middle-Drag / Shift+Right-Drag:** Pan camera
* **Mouse Wheel:** Zoom
* **WASD / QE:** Move camera target
* **R:** Reset active scene camera
* **Shift + Left-Click:** Inspect pixel with CPU debug path tracer (HUD + `stderr`)
* **UI Panel:** Switch scenes (*Studio Spheres* / *Prism Atrium*), toggle **GPU Compute / CPU Debug**, adjust bounces, exposure, FOV, metal roughness, sky intensity, and VSync.
