---
name: add-render-scene
description: >-
  Use this skill whenever adding a new rendering feature, material, geometry, or
  example scene preset to showcase in docs/GALLERY.md, README.md, and web/index.html.
---

# Add Render Scene

1. **Register in C++ (`src/scene/scene.h` & `src/scene/scene.cpp`):**
   - Implement `Scene create_<id>_scene()` with framing tuned so the camera does not clip geometry.
   - Avoid giant spheres (`radius >= 500`) in float32 — use `radius = 60.0f` to `100.0f` to prevent acne.
   - Append a `ScenePreset{"<id>", "<Display Name>", "<description>", &create_<id>_scene}` entry to `kScenePresets`.
2. **Mirror in Web Preview (`web/index.html`):**
   - Add matching entry to `SCENES` (each sphere is 12 floats: `cx, cy, cz, r, ar, ag, ab, matType, rough, ior, emission, 0`).
   - Add `<option value="<id>"><Display Name></option>` to `<select data-role="scene">`.
   - Keep `MAX_SPHERES` >= the largest scene sphere count.
3. **Render Headlessly:**
   ```bash
   make render-examples
   ```
   *(Uses headless EGL GPU automatically when available; pass `--backend cpu` or `--backend gpu` to override. Single fast preview: `./build/render_cli --scene <id> --backend auto --width 800 --height 450 --spp 512 --bounces 8 --out-dir docs/renders && python3 tools/ppm_to_png.py --remove-ppm docs/renders/<id>.ppm`.)*
4. **Visually Inspect:**
   - Open `docs/renders/<id>.png` with `read_file` and verify orientation (+Y up), exposure, reflections/refractions, and no NaN/black/clipped artifacts.
5. **Update Docs & Validate:**
   - Append an entry (version, settings, showcased features) to `docs/GALLERY.md`.
   - Optionally add the thumbnail to the `README.md` table.
   - Run `make check` to validate native builds and `web/blogspot-embed.html`.

## Learned Notes
- **WSL2 Mesa D3D12 GPU path:** Headless EGL exposes `D3D12 (Intel(R) Iris(R) Xe Graphics)` at OpenGL 4.1 Core (no GL 4.3 compute). `render_cli` automatically picks the **GL 3.3+ Fragment FBO** path (`RGBA32F` additive blend, up to 64 spheres) — rendering `800x450` at 512 SPP in ~3.2s total (~14× faster than 8-thread CPU's ~45s).
- **Float32 sphere precision:** Use `radius = 60.0f..100.0f` (never `1000.0f`) for Cornell walls/floors to avoid single-precision intersection acne.
- **Visual parity check:** Always open every regenerated PNG via `read_file` before committing; verify +Y-up orientation (GL/CPU bottom-left flipped for PPM, WebGPU flips `uv.y = 1.0 - ...`), exposure, and absence of black/NaN artifacts.
- **Non-tiling ground map UV clamp:** Shaders wrap UVs via `fract(hit_uv); wrapped.y = 1.0 - wrapped.y;`. For non-tiling baked ground maps (`taipei_ground.png`), clamp mesh UVs to `[0.001, 0.999]` (`u = 0.001 + 0.998*fx`, `v = 0.999 - 0.998*fz`) so `fract(1.0) == 0.0` never causes edge stripes.
- **Compact OBJ exports:** In `tools/taipei/geometry.py`, deduplicate `v`/`vt`/`vn`, emit 4-vertex quad faces, and group `usemtl` blocks once per material — cuts total `assets/taipei/` disk size ~3× (29 MB → 11 MB) with zero geometry loss.
- **Fresnel `Coat` `.mtl` rule:** Keep conductive metals as `Pm >= 0.5 || illum == 3 || illum == 5` (`Metal`), and use `illum 2` + `Ks > 0.5` + `Pm 0.0` + `Ni 1.33/1.52` for Fresnel-coated glass/water (`MaterialType::Coat = 4`).
- **GitHub Pages asset URLs:** Resolve `../assets/` in `web/src/obj_loader.js` by stripping `/web`, `/web/`, or `/web/index.html` cleanly, and gate HTTP fetches with `data-rt-mode="standalone"` so `web/blogspot-embed.html` (`embed`) never issues external requests.

