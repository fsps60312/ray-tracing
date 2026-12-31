# Render Gallery

Example renders generated headlessly from the exact same `ScenePreset` definitions and ACES filmic tone-mapping pipeline used by the native app (`make render-examples`).

---

## Taipei City Showcase (Unreleased — Open-Data 12-District Pipeline)

*City-scale 8-bin SAH BVH (`stack[64]`, near-child-first traversal), wider city-scale camera bounds, `.mtl`-relative texture resolution, shared texture cache deduplication, Fresnel `Coat` glass/water shading (`MaterialType::Coat`), configurable golden-hour sun & exponential distance haze (`u_sun_dir_haze`), and modular zero-dependency `tools/taipei/` open-data pipeline.*

### Taipei City (`taipei_city`)
![Taipei City](renders/taipei_city.png)
* **Settings:** `800x450`, 512 SPP, 8 bounces, exposure `1.0`, **182,677 triangles (115,145 SAH BVH nodes)**, **4,280 real OpenStreetMap buildings** across all 12 districts, **11 MB** quad-deduped assets
* **Showcases:** Real Mapzen/SRTM `z=12` DEM terrain (zero foothill stair-steps), `1024×1024` baked ground map (elevation + hillshade + 1,356 OSM parks + 4,982 major roads + Songshan Airport runway RWY 10/28), Fresnel reflective Tamsui/Keelung/Xindian rivers and curtain-wall glass, **9 real 3D bridges** (including crimson Dazhi Bridge arch), 7 procedural zero-trademark facade palettes with LOD2 rooftop crowns, golden-hour side lighting with basin distance haze, and **15 trademark-free landmarks** (Taipei 101, Nan Shan Plaza, Taipei Sky Tower, Fubon A25, Cathay Landmark, Shin Kong Life Tower, Taipei Dome, CKS Memorial Hall, Grand Hotel, Miramar Ferris Wheel, Presidential Office, Taipei Main Station, TPAC, Taipei Music Center, Songshan Terminal).
* **Live Web Demo:** On GitHub Pages (`web/index.html`), clicking **Load Real OSM** fetches these exact 12-district meshes, MTL, and textures on demand (`web/blogspot-embed.html` stays 100% self-contained).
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
