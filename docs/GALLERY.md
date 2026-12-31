# Render Gallery

Example renders generated headlessly from the exact same `ScenePreset` definitions and ACES filmic tone-mapping pipeline used by the native app (`make render-examples`).

---

## v0.3.0 — 2027-01-01

*City-scale 8-bin SAH BVH (`stack[64]`, near-child-first traversal), `.rtb` (`RTB1`) prebuilt-SAH-BVH binary format (zlib + embedded PNG atlas), Direct Sun NEE shadows (`u_sun_direct`), Fresnel `Coat` glass/water (`MaterialType::Coat`), golden-hour sky & exponential distance haze (`u_sun_dir_haze`), 2-tier OBB urban fabric, and modular zero-dependency `tools/taipei/` open-data pipeline.*

### Taipei City (`taipei_city`)
![Taipei City](renders/taipei_city.png)
* **Version:** `v0.3.0` | **Settings (official render):** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **`--ground-res 4096`** on-the-fly synthesized ground/roads, rendered from full **71,389-building** `build/taipei/taipei_city.rtb` (**1,298,619 valid triangles**, **809,141 SAH BVH nodes**, 22.73 MB compressed) in 54.15 s on Intel Iris Xe EGL GPU.
* **Showcases:** Direct Sun NEE golden-hour shadows across the entire basin, **558 KB `RTG1` vector ground map** synthesizing **19,344 detailed OSM road ways** (motorways, ramps, arterials, medians, residential streets, alleys, roundabouts, lane markings, Songshan RWY 10/28) + 1,356 parks + green riverside parks (`河濱公園`) + forested SRTM `z=12` DEM hills **on the fly at 1K/2K/4K**, Fresnel-reflective rivers & glass towers, authentic Taipei rooftops (concrete + waterproof green paint), **9 real 3D bridges** (crimson Dazhi Bridge arch), and **15 trademark-free landmarks**.
* **Live Web Demo:** GitHub Pages (`web/index.html`) ships the compact **16,580-building** showcase (`assets/taipei/taipei_city.rtb`, **6.50 MB**, 305,117 tris, embedded 558 KB `RTG1` + prebuilt SAH BVH) fetched in one request via **Load Real OSM**, with an interactive **Ground 1K / 2K / 4K** on-the-fly HTML5 `<canvas>` road-texture synthesizer; users can also drag-and-drop any `.rtb` (including the 22.73 MB full city!). `web/blogspot-embed.html` stays 100% self-contained.
* **Data License:** © OpenStreetMap contributors (**ODbL v1.0**) · Terrain: Mapzen / Tilezen (NASA/USGS SRTM, GMTED2010, ETOPO1). See [DATA_LICENSES.md](DATA_LICENSES.md).

### Taipei City — Street View (`taipei_street_view`)
![Taipei Street View](renders/taipei_street_view.png)
* **Version:** `v0.3.1` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **`--ground-res 4096`** on-the-fly synthesized ground/roads, rendered from full **71,389-building** `build/taipei/taipei_city.rtb` (**1,303,491 valid triangles**, **812,407 SAH BVH nodes**, **4,872-tri 1 cm intersection streetscape**) in 99.17 s on Intel Iris Xe EGL GPU.
* **Command:** `./build/render_cli --file build/taipei/taipei_city.rtb --ground-res 4096 --cam 43.7969,0.7225,16.1972,-1.4016,-0.2059,1.00,65.0 --out-name taipei_street_view --out-dir docs/renders --backend auto --width 800 --height 450 --spp 512 --bounces 8`
* **Showcases:** True **1.70 m pedestrian eye-level view** standing on the SW sidewalk corner of Xinyi Rd Sec. 4 & Keelung Rd waiting for a red light: foreground concrete sidewalk, yellow tactile paving (`導盲磚`), steel bollards, raised 20 cm curb, crisp white zebra crosswalk (`斑馬線`), Taiwanese cantilever horizontal traffic light & dual far-corner pedestrian signals glowing vivid emissive **RED**, boulevard street trees & curved lamps, and Taipei 101 towering straight up to its spire inside the frame.
* **Data License:** © OpenStreetMap contributors (**ODbL v1.0**) · Terrain: Mapzen / Tilezen (NASA/USGS SRTM, GMTED2010, ETOPO1). See [DATA_LICENSES.md](DATA_LICENSES.md).

---

## v0.2.0 — 2027-01-01

*Open/portable 3D asset pipeline (`.obj` / `.mtl` / `.png` / `.scene`), BVH triangle acceleration, shelf-packed `RGBA8` texture atlas, and Web drag-and-drop loading.*

### Crystal Shrine (`crystal_shrine`)
![Crystal Shrine](renders/crystal_shrine.png)
* **Version:** `v0.2.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **1,276 triangles (BVH)**
* **Showcases:** 4 portable Wavefront `.obj`/`.mtl` meshes (`shrine_floor`, `shrine_arch`, `torus_knot`, `crystal_gem`), 2 decoded 256×256 PNG textures (veined marble & walnut wood grain), smooth-shaded brushed-gold torus, faceted crystal refraction (`IOR 1.52`), and emissive arch bar light.

---

## v0.1.0 — 2026-12-31

*Initial C++23 zero-dependency GPU/CPU path tracer, multi-scene registry, and WebGPU/WebGL 2 preview.*

### Studio Spheres (`showcase`)
![Studio Spheres](renders/showcase.png)
* **Version:** `v0.1.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Open sky sun reflection, brushed gold metal, dielectric glass (`IOR 1.5`), terracotta diffuse, and dual warm/cool emissive orbs.

### Prism Atrium (`cornell_orbs`)
![Prism Atrium](renders/cornell_orbs.png)
* **Version:** `v0.1.0` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Enclosed crimson/emerald Cornell-style atrium using radius-60 bounding spheres (avoiding float32 acne), diffuse color bleeding, central crystal glass refraction (`IOR 1.52`), and chrome/gold reflections.

---

<!-- Template for appending future feature renders:
## vX.Y.Z — YYYY-MM-DD

*Short summary of what new rendering feature was added.*

### Scene Title (`preset_id`)
![Scene Title](renders/preset_id.png)
* **Version:** `vX.Y.Z` | **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`
* **Showcases:** Key lighting/material/geometry features demonstrated.
-->
