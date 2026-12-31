#pragma once

#include "scene/scene.h"

#include <vector>

namespace rt {

struct InstanceBounds {
    Vec3 bmin{};
    Vec3 bmax{};
};

// Builds a compact BVH over `triangles`, reordering `triangles` in-place so leaf ranges
// are contiguous. Enforces max depth 48 so fixed shader traversal stacks [64] never overflow.
void build_bvh(std::vector<GpuTriangle>& triangles, std::vector<GpuBvhNode>& out_nodes);

// Builds a top-level acceleration structure (TLAS) over `instances` using their world AABBs,
// reordering `instances` and `bounds` in lockstep so leaf ranges are contiguous.
void build_tlas_bvh(std::vector<GpuInstance>& instances,
                    std::vector<InstanceBounds>& bounds,
                    std::vector<GpuBvhNode>& out_nodes);

} // namespace rt
