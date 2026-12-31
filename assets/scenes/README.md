# `assets/scenes/`

Declarative plain-text `.scene` manifests supported by `src/io/scene_loader.cpp` and `tools/render_cli.cpp --file`.

## Files
- `crystal_shrine.scene` — *Crystal Shrine* showcase combining all 4 OBJ/MTL meshes, PNG textures, and accent spheres.
- `taipei_city.scene` — 12-district open-data Taipei City showcase referencing `street_detail.obj` and `include street_instances.scene`.
- `taipei_views.json` — version-controlled multi-location, multi-angle, and multi-lighting render catalog (`preview`/`official`) driven by `tools/render_views.py`.

## Format Directives
- `camera target x y z yaw y pitch p distance d fov f`
- `sky <intensity>` · `metal_roughness <r>` · `sun x y z` · `haze <d>` · `sun_direct <intensity>`
- `include <relative.scene>` — recursively includes sub-manifests (max depth 8) sharing one `ObjAssetCache`.
- `sphere pos x y z radius r albedo r g b mat <diffuse|metal|emissive|dielectric|coat> [rough r] [ior i] [emission e]`
- `mesh <path.obj> [pos x y z] [rot rx ry rz] [scale sx sy sz] [mat ...] [albedo r g b] [rough r] [ior i] [emission e]`
