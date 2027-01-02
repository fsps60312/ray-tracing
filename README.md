# DIY C++23 Ray Tracer (`v0.34.0`)

A zero-external-dependency **C++23** GPU/CPU path tracer supporting open/portable **`.obj` / `.mtl` / `.png` / `.scene`** assets with BVH acceleration, an OpenGL 4.3 compute backend, a matching pure-C++ CPU debug tracer (`Shift + LMB` / `Space` pixel inspector), a DIY immediate-mode UI, a multi-scene render gallery, and a self-contained **WebGPU / WebGL 2** browser preview.

### Quick Links

| Preview & Docs | Code & Automation |
| :--- | :--- |
| **[Live Web Preview](https://fsps60312.github.io/ray-tracing/web/)** (WebGPU) | **[Source (`src/`)](src/README.md)** — C++23 engine & shaders |
| **[Demo Videos](https://fsps60312.github.io/ray-tracing/web/videos.html)** — Taipei FPV, MRT & tours | **[Tools (`tools/`)](tools/README.md)** — renderer, PNG, web, version & doc audits |
| **[Hero Buildings Catalog](https://fsps60312.github.io/ray-tracing/web/heroes.html)** — provenance & live 3D `.obj` viewer | **[Hero Streaming Spec](docs/HERO_BUILDINGS.md)** — `RTH1` + LRU + SSOT registry |
| **[Blogspot Embed](web/blogspot-embed.html)** (source: [`web/index.html`](web/index.html)) | **[Workspace Skills](.agents/skills/README.md)** — AI runbooks & learned notes |
| **[Render Gallery](docs/GALLERY.md)** — 512 SPP showcases | **[Releases](https://github.com/fsps60312/ray-tracing/releases)** · **[Docs Index](docs/README.md)** |
| **[Architecture](docs/ARCHITECTURE.md)** & **[Changelog](CHANGELOG.md)** | **[Data Licenses](docs/DATA_LICENSES.md)** — ODbL v1.0 / OGDL v1.0 |

## Example Renders

| Ren'ai Grand Blvd (`taipei_renai_roundabout`) | Zhongxiao E Rd (`taipei_zhongxiao_east`) | Minsheng / Fujin St (`taipei_minsheng_fujin`) |
| :---: | :---: | :---: |
| ![Taipei Renai Roundabout](render/current-images/taipei_renai_roundabout.png) | ![Taipei Zhongxiao East](render/current-images/taipei_zhongxiao_east.png) | ![Taipei Minsheng Fujin](render/current-images/taipei_minsheng_fujin.png) |

| Civic Blvd Viaduct (`taipei_civic_blvd`) | Sun Yat-sen Memorial (`taipei_sys_memorial`) | Taipei Dome (`taipei_dome`) |
| :---: | :---: | :---: |
| ![Taipei Civic Blvd](render/current-images/taipei_civic_blvd.png) | ![Taipei Sun Yat-sen Memorial Hall](render/current-images/taipei_sys_memorial.png) | ![Taipei Dome](render/current-images/taipei_dome.png) |

| Bihu Park Lake (`taipei_bihu_park`) | Bangka Longshan Temple (`taipei_longshan_temple`) | Jiantan MRT & TPAC (`taipei_jiantan_shilin`) |
| :---: | :---: | :---: |
| ![Taipei Bihu Park](render/current-images/taipei_bihu_park.png) | ![Taipei Longshan Temple](render/current-images/taipei_longshan_temple.png) | ![Taipei Jiantan Shilin](render/current-images/taipei_jiantan_shilin.png) |

| Songshan Runway 10/28 (`taipei_airplane_alley`) | Guting Riverside (`taipei_guting_xindian`) | Dazhi Jingye 3rd Rd (`taipei_miramar_dazhi`) |
| :---: | :---: | :---: |
| ![Taipei Airplane Alley](render/current-images/taipei_airplane_alley.png) | ![Taipei Guting Xindian](render/current-images/taipei_guting_xindian.png) | ![Taipei Miramar Dazhi](render/current-images/taipei_miramar_dazhi.png) |

| Daan Forest Park (`taipei_daan_park`) | Dahu Park Lake (`taipei_dahu_park`) | Ximending Exit 6 (`taipei_ximending`) |
| :---: | :---: | :---: |
| ![Taipei Daan Forest Park](render/current-images/taipei_daan_park.png) | ![Taipei Dahu Park Lake](render/current-images/taipei_dahu_park.png) | ![Taipei Ximending Plaza](render/current-images/taipei_ximending.png) |

| Dihua Street Sec 1 (`taipei_dihua_street`) | Liberty Square & CKS Hall (`taipei_cks_memorial`) | Beimen & Shin Kong Tower (`taipei_beimen`) |
| :---: | :---: | :---: |
| ![Taipei Dihua Street](render/current-images/taipei_dihua_street.png) | ![Taipei CKS Memorial](render/current-images/taipei_cks_memorial.png) | ![Taipei Beimen North Gate](render/current-images/taipei_beimen.png) |

| Songren Rd Lane 253 (`taipei_101_lane`) | Dadaocheng Wharf Sunset (`taipei_dadaocheng_sunset`) | Taipei City (`taipei_city` — 12 Districts) |
| :---: | :---: | :---: |
| ![Taipei 101 Lane 253](render/current-images/taipei_101_lane.png) | ![Taipei Dadaocheng Sunset](render/current-images/taipei_dadaocheng_sunset.png) | ![Taipei City](render/current-images/taipei_city.png) |

| Xiangshan Dusk (`taipei_xiangshan_twilight`) | Xinyi & Keelung (`taipei_street_view`) | Xinyi Blvd Twilight (`taipei_street_twilight`) |
| :---: | :---: | :---: |
| ![Taipei Xiangshan Dusk](render/current-images/taipei_xiangshan_twilight.png) | ![Taipei Street View](render/current-images/taipei_street_view.png) | ![Taipei Boulevard Twilight](render/current-images/taipei_street_twilight.png) |

| Taipei Main Station (`taipei_main_station_street`) | Nanjing E & Songjiang (`taipei_zhongshan_street`) | Dazhi Bridge → Grand Hotel (`taipei_dazhi_bridge`) |
| :---: | :---: | :---: |
| ![Taipei Main Station Street](render/current-images/taipei_main_station_street.png) | ![Taipei Zhongshan Street](render/current-images/taipei_zhongshan_street.png) | ![Taipei Dazhi Bridge](render/current-images/taipei_dazhi_bridge.png) |

| Wenhu Line MRT Viaduct (`taipei_mrt_viaduct`) | Nanjing Fuxing MRT Station (`taipei_mrt_station`) | Crystal Shrine (`crystal_shrine` — OBJ/MTL/PNG/BVH) |
| :---: | :---: | :---: |
| ![Taipei MRT Viaduct](render/current-images/taipei_mrt_viaduct.png) | ![Taipei MRT Station](render/current-images/taipei_mrt_station.png) | ![Crystal Shrine](render/current-images/crystal_shrine.png) |

| Studio Spheres (`showcase`) |
| :---: |
| ![Studio Spheres](render/current-images/showcase.png) |

See [docs/GALLERY.md](docs/GALLERY.md) for render specs, [docs/DATA_LICENSES.md](docs/DATA_LICENSES.md) for open-data attributions (ODbL v1.0 / OGDL v1.0), and [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for architecture & memory layout details.

## Quick Commands (`Makefile`)

| Command | Action |
| :--- | :--- |
| `make check` | Full gate: version sync check, docs audit, unit tests, ASan+UBSan, Linux build, Windows `.exe` cross-compile, `render-cli`, and web embed build/validation |
| `make check-docs` | Verify every folder has a `README.md` (or `SKILL.md`) and `AGENTS.md` stays <= 4 KB |
| `make win` | Build standalone `build/raytracer.exe` (no Visual Studio; links only `opengl32`, `gdi32`, `user32`) |
| `make linux` | Build native Linux X11/GLX `build/raytracer` |
| `make test` | Run CPU tracer unit & `constexpr` layout tests |
| `make test-san` | Run CPU tracer tests under ASan + UBSan |
| `make render-examples` | Headlessly render all registered scenes (GPU-accelerated 512 SPP) to `render/current-images/*.png` |
| `make render-video` | Record a JSON camera script (`VIDEO_SCRIPT`, `VIDEO_OUT`) to H.264 `yuv420p` `.mp4` via persistent GPU `render_cli --script` + `ffmpeg` |
| `make taipei-fetch` / `make taipei-showcase` / `make taipei-full` | Fetch open-data Taipei OSM & Mapzen/SRTM DEM in parallel (`data/taipei/`, gitignored, incl. river/park multipolygons, cycleways & New Taipei rim) and build showcase (`assets/taipei/taipei_city.rtb`, **577,968** tris, **19.24 MB** RTB1) or full parametric blueprint (`build/taipei/taipei_city.rtp`, **125,952** deduplicated/sliver-filtered bldgs, **1,584** parks, **2,380** cycleways, **326,889** instances, **14.76 MB** RTP1) reusing **56** `assets/props/` units (**12,610** unique tris) |
| `make preview-taipei-views` / `make render-taipei-views` | Replay JSON-configured Taipei views (`assets/scenes/taipei_views.json`, **29 views**, defaults to `build/taipei/taipei_city.rtp`) at 64 SPP (`preview`), 128 SPP fast-iteration (`official`), or 512 SPP (`final`) |
| `./build/raytracer path/to/model.{obj,scene,rtb,rtp} [--script path.json]` | Open any standalone `.obj`, `.scene`, `.rtb`, or `.rtp` file directly, optionally playing a version-controlled JSON camera script (`--paused` to start paused) |
| `make web` | Extract and validate `web/blogspot-embed.html` from `web/index.html` |
| `make dashboard` | Launch local dev progress dashboard at `http://127.0.0.1:8765` (live halfway render preview + `/live` pop-out, CPU/RAM/GPU telemetry, task progress % & ETA, logs, renders + side-by-side compare, local `/web/` preview) |
| `make clean` | Remove `build/` |

On native Windows (CMD/PowerShell) with **w64devkit**, **MSYS2**, or **Zig**, run `build_win.bat`.

## Camera Scripting & MP4 Video Recording

All three frontends — native `./build/raytracer --script <file.json>`, headless `tools/render_video.py`, and the Web preview (`Play Tour` button or drag-drop `.json`) — share one `version: 1` JSON camera script schema (`src/scene/camera_script.cpp`, `web/src/camera_script.js`):

* Supports both discrete `keyframes` (`look_at` / `orbit`) and continuous arc-length `checkpoints` (`centripetal_catmull_rom` $\alpha = 0.5$ with global cosine-ramped cruise velocity, per-checkpoint `speed_scale`, automatic `look_ahead`, and run splits only on explicit `cut` or `hold > 0`).
* Sample scripts: [`assets/scenes/showcase_tour.json`](assets/scenes/showcase_tour.json) (6 s Studio Spheres loop), [`assets/scenes/taipei_tour.json`](assets/scenes/taipei_tour.json) (Taipei skyline → Xiangshan dusk → hard cut to Dazhi Bridge), [`assets/scenes/taipei_elevated_route.json`](assets/scenes/taipei_elevated_route.json) (4-act elevated Wenhu & Red Line MRT + Freeway 1 & Civic Blvd Elevated), and [`assets/scenes/taipei_wenhu_line.json`](assets/scenes/taipei_wenhu_line.json) (unbroken 109-checkpoint, 24-station end-to-end BR01–BR24 Wenhu Line showcase, `24.62 km`).
* Record MP4 video (persistent single-load GPU session, live frame preview at `http://127.0.0.1:8765/live`, optional `ffmpeg` H.264 `yuv420p` muxing):
  ```bash
  python3 tools/render_video.py --script assets/scenes/showcase_tour.json --out build/videos/showcase_tour.mp4
  python3 tools/render_video.py --script assets/scenes/taipei_wenhu_line.json --out build/videos/taipei_wenhu_line.mp4 --fps 24 --width 640 --height 360 --spp 16
  ```

## Web Preview (GitHub Pages & Blogspot)

* **Live Demo:** **[https://fsps60312.github.io/ray-tracing/web/](https://fsps60312.github.io/ray-tracing/web/)**
* **GitHub Pages:** Served via *Settings → Pages → Deploy from a branch* (`main` / `/ (root)`), exposing `web/index.html` at `/ray-tracing/web/`.
* **Blogspot Raw HTML:** Run `make web` and copy-paste the entire contents of [`web/blogspot-embed.html`](web/blogspot-embed.html) directly into a Blogspot post in *HTML view*. All CSS is strictly scoped under `.rt-app` so it will not affect your blog theme.
* **Backend:** Uses **WebGPU Compute** (WGSL storage buffers) when available and automatically falls back to **WebGL 2** ping-pong fragment shaders on older browsers.

## Versioning (SemVer 2.0.0)

* Single source of truth: [`VERSION`](VERSION), synced to `src/version.h`, `CHANGELOG.md`, and `web/index.html`.
* Check sync: `python3 tools/bump_version.py --check`
* Bump version: `python3 tools/bump_version.py [major|minor|patch|X.Y.Z]`

## Controls (Mouse-Only, Keyboard-Only, Touchscreen-Only, Touchpad-Only)

| Action | Mouse-Only | Keyboard-Only | Touchscreen-Only *(Web)* | Touchpad-Only |
| :--- | :--- | :--- | :--- | :--- |
| **Look (In-Place)** *(default)* | Left-drag (`Drag: Look`; eye stays fixed) | Arrow keys (`↑ ↓ ← →`) | 1-finger drag (`Look` tool) | 1-finger click/tap-drag (`Look`) |
| **Orbit** *(optional)* | Switch to `Drag: Orbit` | — | Switch to `Orbit` tool | Switch to `Orbit` |
| **Move / Pan** | Right-drag / Middle-drag (or `Drag: Pan`) | `W`/`A`/`S`/`D` + `Q`/`E` | 2-finger drag (or `Pan` tool) | 2-finger horizontal swipe / `2F: Pan` / `Drag: Pan` |
| **Move Speed** | `Move Speed` slider (`0.05–25.0`) | `[` (slower ÷1.5) / `]` (faster ×1.5) | `Move Speed` slider | `Move Speed` slider |
| **Zoom** | Mouse wheel (or `Drag: Zoom`) | `+`/`=` and `-`/`_` | 2-finger pinch (or `Zoom` tool) | 2-finger pinch or vertical scroll (or `Drag: Zoom`) |
| **Reset Camera** | `Reset Cam` button / double-click *(Web)* | `R` | `Reset Cam` / double-tap | `Reset Cam` / double-click *(Web)* |
| **Switch Scene** | Scene selector / `Next Scene` button | `N` (`1`–`4` on Web) | Scene selector | Scene selector / `Next Scene` |
| **Inspect Pixel *(Native)*** | `Drag: Inspect` + Left-click (`Shift+LMB`) | `Space` (center pixel) | — | `Drag: Inspect` + Tap |
| **Play/Pause Script** | `Play Tour` / `Play Script` button | `P` (auto-pauses on manual move) | `Play Tour` button | `Play Tour` button |
| **GPU / CPU Toggle *(Native)*** | UI panel button | `M` | — | UI panel button |

Hold `Shift` with keyboard movement/look/zoom for 2× speed. All sliders/buttons also work with standard mouse, touch, or keyboard tabbing. On Web, click the viewport to focus it for keyboard navigation.
