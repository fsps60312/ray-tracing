#pragma once

#include "physics/collision_world_3d.h"

namespace rt {

struct Scene;
struct NavDemGrid;

// Bridges SI-meter physics raycasts to Scene::raycast_primary (static BVH + TLAS),
// ignoring the player's own dynamic vehicle mesh tail slice.
class SceneCollider3D final : public IWorldCollider3D {
public:
    SceneCollider3D(const Scene* scene,
                    double world_scale = 1.0,
                    const NavDemGrid* dem_fallback = nullptr) noexcept
        : scene_(scene), world_scale_(world_scale), dem_fallback_(dem_fallback) {}
    SceneCollider3D(const SceneCollider3D&) = delete;
    SceneCollider3D& operator=(const SceneCollider3D&) = delete;

    [[nodiscard]] double world_scale() const noexcept { return world_scale_; }
    void set_scene(const Scene* scene) noexcept { scene_ = scene; }
    void set_dem(const NavDemGrid* dem) noexcept { dem_fallback_ = dem; }

    [[nodiscard]] RayHit3D raycast(const Vec3d& origin_m,
                                   const Vec3d& dir_unit,
                                   double max_dist_m) const noexcept override;

private:
    const Scene* scene_ = nullptr;
    double world_scale_ = 1.0;
    const NavDemGrid* dem_fallback_ = nullptr;
};

} // namespace rt
