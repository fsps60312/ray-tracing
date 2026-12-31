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
   *(Or for a single fast preview: `./build/render_cli --scene <id> --width 640 --height 360 --spp 48 --bounces 6 --out-dir docs/renders && python3 tools/ppm_to_png.py --remove-ppm docs/renders/<id>.ppm`.)*
4. **Visually Inspect:**
   - Open `docs/renders/<id>.png` with `read_file` and verify orientation (+Y up), exposure, reflections/refractions, and no NaN/black/clipped artifacts.
5. **Update Docs & Validate:**
   - Append an entry (version, settings, showcased features) to `docs/GALLERY.md`.
   - Optionally add the thumbnail to the `README.md` table.
   - Run `make check` to validate native builds and `web/blogspot-embed.html`.
