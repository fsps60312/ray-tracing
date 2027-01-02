#pragma once

#include "math/math.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace rt {

// Single-source-of-truth triangle record emitted by the pure in-memory Wavefront .OBJ parser.
// Why: Shared between Desktop `src/io/obj_loader.cpp` (with .mtl/.png/ObjAssetCache) and
//      Wasm `src/wasm/wasm_api.cpp` (`rt_obj_parse` used by `web/index.html` and `web/heroes.html`)
//      so C++ and JavaScript never maintain diverging .OBJ parsers.
// Depends on: Vec2, Vec3 (src/math/math.h).
// Used by: src/io/obj_parse.cpp, src/io/obj_loader.cpp, src/wasm/wasm_api.cpp, tests/test_cpu_tracer.cpp.
struct ParsedRawTri {
    Vec3 p0{}, p1{}, p2{};
    Vec3 n0{}, n1{}, n2{};
    Vec2 uv0{}, uv1{}, uv2{};
    bool has_n0 = false;
    bool has_n1 = false;
    bool has_n2 = false;
    size_t mtl_slot = 0u;
};

struct ParsedObjText {
    std::vector<std::string> mtl_libs;
    std::vector<std::string> mtl_names;
    std::vector<ParsedRawTri> tris;
    Vec3 bmin{0.0f, 0.0f, 0.0f};
    Vec3 bmax{0.0f, 0.0f, 0.0f};
    bool has_bounds = false;
};

// Pure, bounds-safe, zero-filesystem Wavefront .OBJ text parser (supports negative indices,
// polygon fan triangulation, `mtllib`, and `usemtl` material slots).
[[nodiscard]] ParsedObjText parse_obj_text(std::string_view text);

} // namespace rt
