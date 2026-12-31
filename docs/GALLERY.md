# Render Gallery

Example renders generated headlessly from the exact same `ScenePreset` definitions and ACES filmic tone-mapping pipeline used by the native app (`make render-examples`).

---

## Taipei City Showcase (Unreleased — Open-Data 12-District Pipeline)

*City-scale 8-bin SAH BVH (`stack[64]`, near-child-first traversal), wider city-scale camera bounds, `.mtl`-relative texture resolution, and modular zero-dependency `tools/taipei/` open-data pipeline.*

### Taipei City (`taipei_city`)
![Taipei City](renders/taipei_city.png)
* **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **70,043 triangles (SAH BVH)**, **1,830 real OpenStreetMap buildings** across all 12 districts
* **Showcases:** Taipei Basin + Yangmingshan/Datunshan/Xiangshan terrain, Tamsui/Keelung/Xindian rivers, Da'an Forest Park & major parks, procedural zero-trademark facade textures, and trademark-free silhouettes for Taipei 101, Nan Shan Plaza, Taipei Sky Tower, Fubon A25, Cathay Landmark, Shin Kong Life Tower, Taipei Dome, CKS Memorial Hall, Grand Hotel, and Miramar Ferris Wheel.
* **Data License:** © OpenStreetMap contributors (**ODbL v1.0**). See [DATA_LICENSES.md](DATA_LICENSES.md).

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
