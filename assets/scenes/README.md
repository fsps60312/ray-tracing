# `assets/scenes/`

Declarative plain-text `.scene` manifests supported by `src/io/scene_loader.cpp` and `tools/render_cli.cpp --file`.

## Files
- `crystal_shrine.scene` — *Crystal Shrine* showcase combining all 4 OBJ/MTL meshes, PNG textures, and accent spheres.

## Format Directives
- `camera target x y z yaw y pitch p distance d fov f`
- `sky <intensity>` · `metal_roughness <r>`
- `sphere pos x y z radius r albedo r g b mat <diffuse|metal|emissive|dielectric> [rough r] [ior i] [emission e]`
- `mesh <path.obj> [pos x y z] [rot rx ry rz] [scale sx sy sz] [mat ...] [albedo r g b] [rough r] [ior i] [emission e]`
