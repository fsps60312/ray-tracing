#pragma once

#include <algorithm>
#include <cmath>

namespace rt {

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    constexpr Vec3d() noexcept = default;
    constexpr explicit Vec3d(double s) noexcept : x(s), y(s), z(s) {}
    constexpr Vec3d(double x_, double y_, double z_) noexcept : x(x_), y(y_), z(z_) {}

    [[nodiscard]] constexpr Vec3d operator-() const noexcept { return {-x, -y, -z}; }
    [[nodiscard]] constexpr Vec3d operator+(const Vec3d& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    [[nodiscard]] constexpr Vec3d operator-(const Vec3d& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    [[nodiscard]] constexpr Vec3d operator*(double s) const noexcept { return {x * s, y * s, z * s}; }
    [[nodiscard]] constexpr Vec3d operator/(double s) const noexcept {
        const double inv = 1.0 / s;
        return {x * inv, y * inv, z * inv};
    }

    constexpr Vec3d& operator+=(const Vec3d& o) noexcept { x += o.x; y += o.y; z += o.z; return *this; }
    constexpr Vec3d& operator-=(const Vec3d& o) noexcept { x -= o.x; y -= o.y; z -= o.z; return *this; }
    constexpr Vec3d& operator*=(double s) noexcept { x *= s; y *= s; z *= s; return *this; }
};

[[nodiscard]] constexpr Vec3d operator*(double s, const Vec3d& v) noexcept { return v * s; }

[[nodiscard]] constexpr double dot(const Vec3d& a, const Vec3d& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] constexpr Vec3d cross(const Vec3d& a, const Vec3d& b) noexcept {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

[[nodiscard]] constexpr double length_sq(const Vec3d& v) noexcept { return dot(v, v); }
[[nodiscard]] inline double length(const Vec3d& v) noexcept { return std::sqrt(length_sq(v)); }

[[nodiscard]] inline Vec3d safe_normalize(const Vec3d& v, const Vec3d& fallback = {0.0, 1.0, 0.0}) noexcept {
    const double len = length(v);
    if (len > 1e-12) {
        return v * (1.0 / len);
    }
    return fallback;
}

// Singularity-free unit quaternion in double precision (adapted from Digging-Game-4).
struct Quatd {
    double w = 1.0;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;

    constexpr Quatd() noexcept = default;
    constexpr Quatd(double w_, double x_, double y_, double z_) noexcept : w(w_), x(x_), y(y_), z(z_) {}

    [[nodiscard]] static constexpr Quatd Identity() noexcept { return Quatd{}; }

    [[nodiscard]] static Quatd FromAxisAngle(const Vec3d& axis, double angle_rad) noexcept {
        const Vec3d n = safe_normalize(axis, {0.0, 1.0, 0.0});
        const double half = 0.5 * angle_rad;
        const double s = std::sin(half);
        return Quatd(std::cos(half), n.x * s, n.y * s, n.z * s);
    }

    // Intrinsic Y (yaw) -> X (pitch) -> Z (roll) rotation matching OpenGL camera convention (-Z forward).
    [[nodiscard]] static Quatd FromEulerYXZ(double yaw, double pitch, double roll) noexcept {
        const Quatd qy = FromAxisAngle({0.0, 1.0, 0.0}, yaw);
        const Quatd qx = FromAxisAngle({1.0, 0.0, 0.0}, pitch);
        const Quatd qz = FromAxisAngle({0.0, 0.0, 1.0}, roll);
        return (qy * qx * qz).Normalized();
    }

    [[nodiscard]] constexpr Quatd Conjugate() const noexcept { return Quatd(w, -x, -y, -z); }

    [[nodiscard]] Quatd Normalized() const noexcept {
        const double len = std::sqrt(w * w + x * x + y * y + z * z);
        if (len <= 1e-15) return Quatd{};
        const double inv = 1.0 / len;
        return Quatd(w * inv, x * inv, y * inv, z * inv);
    }

    [[nodiscard]] constexpr Quatd operator*(const Quatd& r) const noexcept {
        return Quatd(
            w * r.w - x * r.x - y * r.y - z * r.z,
            w * r.x + x * r.w + y * r.z - z * r.y,
            w * r.y - x * r.z + y * r.w + z * r.x,
            w * r.z + x * r.y - y * r.x + z * r.w
        );
    }

    [[nodiscard]] constexpr Vec3d RotateVec(const Vec3d& v) const noexcept {
        const Vec3d qv(x, y, z);
        const Vec3d t = cross(qv, v) * 2.0;
        return v + t * w + cross(qv, t);
    }

    [[nodiscard]] constexpr Vec3d Forward() const noexcept { return RotateVec({0.0, 0.0, -1.0}); }
    [[nodiscard]] constexpr Vec3d Right() const noexcept { return RotateVec({1.0, 0.0, 0.0}); }
    [[nodiscard]] constexpr Vec3d Up() const noexcept { return RotateVec({0.0, 1.0, 0.0}); }
};

// Full double-precision 6-DOF rigid body with 4-phase adaptive substep interface,
// principal-axis inertia tensor, and body-frame Euler gyroscopic coupling.
struct RigidBody3D {
    Vec3d position{0.0, 0.0, 0.0};
    Vec3d velocity{0.0, 0.0, 0.0};
    Vec3d force_accum{0.0, 0.0, 0.0};

    Quatd orientation{};
    Vec3d angular_velocity{0.0, 0.0, 0.0}; // world-space rad/s
    Vec3d torque_accum{0.0, 0.0, 0.0};     // world-space N*m

    Vec3d prev_position{0.0, 0.0, 0.0};
    Vec3d prev_velocity{0.0, 0.0, 0.0};
    Quatd prev_orientation{};
    Vec3d prev_angular_velocity{0.0, 0.0, 0.0};

    double mass = 1.0;
    double inv_mass = 1.0;
    Vec3d inertia_local{1.0, 1.0, 1.0};
    Vec3d inv_inertia_local{1.0, 1.0, 1.0};

    bool sleeping = false;
    double sleep_timer = 0.0;

    void SetMassAndInertia(double m, const Vec3d& inertia_xyz) noexcept;
    void Wake() noexcept { sleeping = false; sleep_timer = 0.0; }
    void SaveSnapshot() noexcept;

    void ResetForces() noexcept;
    void AddForce(const Vec3d& f) noexcept;
    void AddTorque(const Vec3d& tau) noexcept;
    void AddForceAtWorldPoint(const Vec3d& f, const Vec3d& world_pt) noexcept;

    [[nodiscard]] Vec3d ApplyInvInertiaWorld(const Vec3d& world_vec) const noexcept;
    [[nodiscard]] Vec3d GetVelocityAtWorldPoint(const Vec3d& world_pt) const noexcept;
    void ApplyImpulseAtPoint(const Vec3d& impulse, const Vec3d& world_pt) noexcept;

    [[nodiscard]] double GetMaxSafeDt(double remaining_dt, double max_step = 1.0 / 240.0) const noexcept;
    void IntegrateVelocity(double dt, const Vec3d& gravity,
                           double linear_damping = 0.0, double angular_damping = 0.0) noexcept;
    void IntegratePosition(double dt) noexcept;
};

} // namespace rt
