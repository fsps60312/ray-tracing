#pragma once

#include "physics/vehicle_3d.h"
#include "scene/scene.h"

#include <vector>

namespace rt {

// Generates a world-space articulated sports sedan mesh (~372 tris) + base-0 mini-BVH
// + dynamic PBR materials (including dynamic brake & reverse light emission).
// All indices in out_bvh and out_shade.mat_pad.x are 0-based so the GPU uploader
// offsets them directly into the reserved Scene tail slice.
void build_dynamic_vehicle_mesh(const Vehicle3D& vehicle,
                                double world_scale,
                                std::vector<GpuTriGeom>& out_geom,
                                std::vector<GpuTriShade>& out_shade,
                                std::vector<GpuBvhNode>& out_bvh,
                                std::vector<GpuMaterial>& out_mats);

} // namespace rt
