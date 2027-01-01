#pragma once

#include "physics/rigid_body_3d.h"

namespace rt {

struct RayHit3D {
    bool hit = false;
    double t = 0.0;
    Vec3d point{0.0, 0.0, 0.0};
    Vec3d normal{0.0, 1.0, 0.0};
    double surface_mu = 1.0;
};

// Abstract SI-meter 3D world raycast interface (decouples physics from Scene/BVH storage).
struct IWorldCollider3D {
    virtual ~IWorldCollider3D() = default;
    [[nodiscard]] virtual RayHit3D raycast(const Vec3d& origin_m,
                                           const Vec3d& dir_unit,
                                           double max_dist_m) const noexcept = 0;
};

} // namespace rt
