#pragma once

#include "scene/scene.h"

#include <vector>

namespace rt {

// Builds a compact BVH over `triangles`, reordering `triangles` in-place so leaf ranges
// are contiguous. Enforces max depth 28 so fixed shader traversal stacks [32] never overflow.
void build_bvh(std::vector<GpuTriangle>& triangles, std::vector<GpuBvhNode>& out_nodes);

} // namespace rt
