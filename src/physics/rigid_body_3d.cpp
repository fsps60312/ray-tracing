#include "physics/rigid_body_3d.h"

namespace rt {

void RigidBody3D::SetMassAndInertia(double m, const Vec3d& inertia_xyz) noexcept {
    mass = m;
    inv_mass = (m > 1e-12) ? (1.0 / m) : 0.0;
    inertia_local = inertia_xyz;
    inv_inertia_local = Vec3d(
        inertia_xyz.x > 1e-12 ? (1.0 / inertia_xyz.x) : 0.0,
        inertia_xyz.y > 1e-12 ? (1.0 / inertia_xyz.y) : 0.0,
        inertia_xyz.z > 1e-12 ? (1.0 / inertia_xyz.z) : 0.0
    );
}

void RigidBody3D::SaveSnapshot() noexcept {
    prev_position = position;
    prev_velocity = velocity;
    prev_orientation = orientation;
    prev_angular_velocity = angular_velocity;
}

void RigidBody3D::ResetForces() noexcept {
    force_accum = Vec3d{0.0};
    torque_accum = Vec3d{0.0};
}

void RigidBody3D::AddForce(const Vec3d& f) noexcept {
    if (inv_mass <= 0.0) return;
    force_accum += f;
}

void RigidBody3D::AddTorque(const Vec3d& tau) noexcept {
    if (inv_mass <= 0.0) return;
    torque_accum += tau;
}

void RigidBody3D::AddForceAtWorldPoint(const Vec3d& f, const Vec3d& world_pt) noexcept {
    if (inv_mass <= 0.0) return;
    force_accum += f;
    torque_accum += cross(world_pt - position, f);
}

Vec3d RigidBody3D::ApplyInvInertiaWorld(const Vec3d& world_vec) const noexcept {
    if (inv_mass <= 0.0) return Vec3d{0.0};
    const Vec3d local = orientation.Conjugate().RotateVec(world_vec);
    const Vec3d scaled(
        local.x * inv_inertia_local.x,
        local.y * inv_inertia_local.y,
        local.z * inv_inertia_local.z
    );
    return orientation.RotateVec(scaled);
}

Vec3d RigidBody3D::GetVelocityAtWorldPoint(const Vec3d& world_pt) const noexcept {
    return velocity + cross(angular_velocity, world_pt - position);
}

void RigidBody3D::ApplyImpulseAtPoint(const Vec3d& impulse, const Vec3d& world_pt) noexcept {
    if (inv_mass <= 0.0) return;
    if (sleeping) Wake();
    velocity += impulse * inv_mass;
    angular_velocity += ApplyInvInertiaWorld(cross(world_pt - position, impulse));
}

double RigidBody3D::GetMaxSafeDt(double remaining_dt, double max_step) const noexcept {
    constexpr double kMinStep = 1.0 / 960.0;
    constexpr double kMaxDisp = 0.04;   // meters per substep
    constexpr double kMaxAng = 0.025;   // radians per substep
    double dt = std::min(remaining_dt, max_step);
    if (dt <= kMinStep) return std::max(remaining_dt, 0.0);

    const double v = length(velocity);
    if (v > 1e-4) {
        dt = std::min(dt, kMaxDisp / v);
    }
    const double w = length(angular_velocity);
    if (w > 1e-4) {
        dt = std::min(dt, kMaxAng / w);
    }
    const double a = length(force_accum) * inv_mass;
    if (a > 1e-3) {
        dt = std::min(dt, std::sqrt(2.0 * kMaxDisp / a));
    }
    const Vec3d alpha = ApplyInvInertiaWorld(torque_accum);
    const double ang_a = length(alpha);
    if (ang_a > 1e-3) {
        dt = std::min(dt, std::sqrt(2.0 * kMaxAng / ang_a));
    }
    return std::max(kMinStep, std::min(dt, remaining_dt));
}

void RigidBody3D::IntegrateVelocity(double dt, const Vec3d& gravity,
                                    double linear_damping, double angular_damping) noexcept {
    if (sleeping || inv_mass <= 0.0 || dt <= 0.0) return;

    velocity += (gravity + force_accum * inv_mass) * dt;

    // Body-frame Euler gyroscopic equation: I * dw/dt + w x (I * w) = tau_body
    const Quatd inv_q = orientation.Conjugate();
    const Vec3d wb = inv_q.RotateVec(angular_velocity);
    const Vec3d tb = inv_q.RotateVec(torque_accum);
    const Vec3d iwb(inertia_local.x * wb.x, inertia_local.y * wb.y, inertia_local.z * wb.z);
    const Vec3d gyro = cross(wb, iwb);
    Vec3d wb_next(
        wb.x + (tb.x - gyro.x) * inv_inertia_local.x * dt,
        wb.y + (tb.y - gyro.y) * inv_inertia_local.y * dt,
        wb.z + (tb.z - gyro.z) * inv_inertia_local.z * dt
    );

    constexpr double kMaxOmega = 30.0;
    const double w_len = length(wb_next);
    if (w_len > kMaxOmega) {
        wb_next *= (kMaxOmega / w_len);
    }
    angular_velocity = orientation.RotateVec(wb_next);

    if (linear_damping > 0.0) {
        velocity *= std::exp(-linear_damping * dt);
    }
    if (angular_damping > 0.0) {
        angular_velocity *= std::exp(-angular_damping * dt);
    }

    constexpr double kMaxSpeed = 120.0;
    const double v_len = length(velocity);
    if (v_len > kMaxSpeed) {
        velocity *= (kMaxSpeed / v_len);
    }
}

void RigidBody3D::IntegratePosition(double dt) noexcept {
    if (sleeping || inv_mass <= 0.0 || dt <= 0.0) return;

    position += velocity * dt;
    const double w_len = length(angular_velocity);
    if (w_len > 1e-12) {
        const Quatd dq = Quatd::FromAxisAngle(angular_velocity * (1.0 / w_len), w_len * dt);
        orientation = (dq * orientation).Normalized();
    }
}

} // namespace rt
