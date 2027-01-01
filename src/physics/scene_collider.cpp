#include "physics/scene_collider.h"

#include "scene/scene.h"
#include "ui/nav_overlay.h"

#include <cmath>

namespace rt {

RayHit3D SceneCollider3D::raycast(const Vec3d& origin_m,
                                  const Vec3d& dir_unit,
                                  double max_dist_m) const noexcept {
    RayHit3D out{};
    if (!scene_ || world_scale_ <= 1e-9 || max_dist_m <= 0.0) {
        return out;
    }

    const Vec3 ro{
        static_cast<float>(origin_m.x * world_scale_),
        static_cast<float>(origin_m.y * world_scale_),
        static_cast<float>(origin_m.z * world_scale_),
    };
    const Vec3 rd{
        static_cast<float>(dir_unit.x),
        static_cast<float>(dir_unit.y),
        static_cast<float>(dir_unit.z),
    };
    const float max_t = static_cast<float>(max_dist_m * world_scale_);
    const float min_t = static_cast<float>(std::max(1e-5, 0.005 * world_scale_));

    const SceneRayHit hit = scene_->raycast_primary(ro, rd, max_t, min_t);
    if (hit.hit) {
        const double inv_s = 1.0 / world_scale_;
        out.hit = true;
        out.t = static_cast<double>(hit.t) * inv_s;
        out.point = origin_m + dir_unit * out.t;
        out.normal = safe_normalize(
            {static_cast<double>(hit.normal.x),
             static_cast<double>(hit.normal.y),
             static_cast<double>(hit.normal.z)},
            {0.0, 1.0, 0.0}
        );
        // Slightly lower grip on very steep walls or grass/sidewalk; full asphalt grip on flat roads.
        out.surface_mu = (out.normal.y > 0.85) ? 1.05 : 0.72;
        return out;
    }

    // Optional DEM fallback strictly for mostly-downward wheel rays if fine mesh misses.
    if (dem_fallback_ && dir_unit.y < -0.5) {
        const float gx = static_cast<float>(origin_m.x * world_scale_);
        const float gz = static_cast<float>(origin_m.z * world_scale_);
        const double ground_y_m = static_cast<double>(dem_fallback_->sample_y(gx, gz)) / world_scale_;
        const double t = (ground_y_m - origin_m.y) / dir_unit.y;
        if (t >= 0.0 && t <= max_dist_m) {
            out.hit = true;
            out.t = t;
            out.point = origin_m + dir_unit * t;
            out.normal = {0.0, 1.0, 0.0};
            out.surface_mu = 1.0;
        }
    }
    return out;
}

} // namespace rt
