#pragma once

#include "physics/collision_world_3d.h"
#include "physics/rigid_body_3d.h"

#include <array>
#include <cstdint>

namespace rt {

struct VehicleInput {
    double throttle = 0.0;   // [0..1]
    double brake = 0.0;      // [0..1]
    double steer = 0.0;      // [-1..+1], +1 = steer right (matches D / Right Arrow)
    bool handbrake = false;
};

enum class VehicleCameraMode : int {
    Chase = 0,
    Hood = 1,
    BumperFpv = 2,
    Orbit = 3,
    Count = 4
};

struct VehicleSpec {
    // 2024 2.0L Turbo AWD Sport Sedan (BMW 330i xDrive / Genesis G70 class; SI units).
    double mass = 1540.0;                         // kg (1465 kg curb + 75 kg driver)
    Vec3d inertia_local{2450.0, 2680.0, 560.0};   // kg*m^2 (X=pitch, Y=yaw, Z=roll)
    double wheelbase = 2.75;                      // m
    double track = 1.58;                          // m
    double com_height = 0.52;                     // m above ground at rest

    double wheel_radius = 0.330;                  // m (225/45R18)
    double wheel_inertia = 1.05;                  // kg*m^2
    double susp_rest_length = 0.42;               // m
    double susp_min_length = 0.20;                // m
    double susp_max_length = 0.46;                // m
    double susp_k_front = 33200.0;                // N/m (~1.45 Hz flat-ride front)
    double susp_k_rear = 35000.0;                 // N/m (~1.55 Hz flat-ride rear)
    double susp_c_bump = 2250.0;                  // N*s/m (zeta_bump ~0.30)
    double susp_c_rebound = 4750.0;               // N*s/m (zeta_rebound ~0.65, 1:2.1 ratio)
    double arb_k_front = 19500.0;                 // N/m (front-biased for mild understeer)
    double arb_k_rear = 12500.0;                  // N/m

    double max_steer_low_rad = 35.0 * 3.141592653589793 / 180.0; // ~11.0 m turning circle
    double max_steer_high_rad = 9.0 * 3.141592653589793 / 180.0;
    double steer_rate = 3.2;                      // rad/s normalized steering ramp

    double brake_torque_max = 8000.0;             // N*m total (65/35 front/rear ventilated discs)
    double handbrake_torque = 3600.0;             // N*m per rear wheel
    double final_drive = 3.55;
    double awd_rear_bias = 0.65;                  // 35/65 front/rear AWD split
    double aero_drag_cd_a = 0.60;                 // Cd=0.27 * A=2.22 m^2
    double aero_downforce_f = 0.08;               // N / (m/s)^2
    double aero_downforce_r = 0.14;               // N / (m/s)^2
    double rolling_res_mu = 0.011;                // radial street tire on dry asphalt
    double tire_mu_long = 1.05;                   // UHP street tire peak longitudinal mu
    double tire_mu_lat = 1.02;                    // UHP street tire peak lateral mu

    // Hull OBB half-extents relative to body CoM (4.64 x 1.82 x 1.42 m body).
    Vec3d hull_half{0.91, 0.50, 2.32};
    double hull_center_y = 0.20;
};

static_assert(static_cast<int>(VehicleCameraMode::Count) == 4, "VehicleCameraMode::Count must match enum entries");
static_assert([]() consteval {
    constexpr VehicleSpec s{};
    return s.mass > 0.0 &&
           s.wheelbase > 0.0 &&
           s.track > 0.0 &&
           s.wheel_radius > 0.0 &&
           s.susp_min_length < s.susp_rest_length &&
           s.susp_rest_length < s.susp_max_length &&
           s.susp_k_front > 0.0 &&
           s.susp_k_rear > 0.0 &&
           s.max_steer_high_rad < s.max_steer_low_rad &&
           s.awd_rear_bias >= 0.0 &&
           s.awd_rear_bias <= 1.0;
}(), "Default VehicleSpec violates physical invariants");

struct VehicleWheelState {
    Vec3d hardpoint_local{};    // attachment point in chassis local space (m)
    double rest_length = 0.42;
    double min_length = 0.14;
    double max_length = 0.48;
    double radius = 0.33;
    bool is_front = false;
    bool is_left = false;

    double compression = 0.0;   // [0..1]
    double prev_length = 0.42;
    double suspension_len = 0.42;
    double normal_load = 0.0;   // Fz (N)
    double steer_angle = 0.0;   // rad around +Y (positive = steer left)
    double spin_angle = 0.0;    // rad around +X
    double omega = 0.0;         // rad/s
    double slip_ratio = 0.0;
    double slip_angle = 0.0;
    double combined_slip = 0.0; // [0..1+] normalized utilization for HUD
    bool grounded = false;
    Vec3d contact_point{};
    Vec3d contact_normal{0.0, 1.0, 0.0};
    double surface_mu = 1.0;
};

struct VehicleCameraPose {
    Vec3d eye_world{};
    Vec3d target_world{};
    float fov_deg = 56.0f;
};

struct VehicleTelemetry {
    double speed_kmh = 0.0;
    double speed_ms = 0.0;
    double rpm = 850.0;
    int gear = 1;               // -1=R, 0=N, 1..6
    double steer_deg = 0.0;
    double throttle = 0.0;
    double brake = 0.0;
    bool handbrake = false;
    double g_lat = 0.0;
    double g_lon = 0.0;
    double pitch_deg = 0.0;
    double roll_deg = 0.0;
    int grounded_count = 0;
    std::array<double, 4> wheel_comp{};
    std::array<double, 4> wheel_slip{};
    std::array<double, 3> car_pos_world{};
    double car_yaw_rad = 0.0;
    std::array<double, 3> cam_eye{};
    std::array<double, 3> cam_target{};
    float cam_fov = 56.0f;
    int cam_mode = 0;
    int substeps_last = 0;
    int hull_hits_last = 0;
};

// Double-precision 4-phase adaptive 6-DOF sports sedan simulator.
// Local convention: -Z = forward, +X = right, +Y = up (matches OpenGL & OrbitCamera).
class Vehicle3D {
public:
    explicit Vehicle3D(const VehicleSpec& spec = VehicleSpec{});
    Vehicle3D(const Vehicle3D&) = delete;
    Vehicle3D& operator=(const Vehicle3D&) = delete;
    Vehicle3D(Vehicle3D&&) noexcept = default;
    Vehicle3D& operator=(Vehicle3D&&) noexcept = default;

    void reset(const Vec3d& pos_m, double yaw_rad = 0.0);
    void spawn_on_ground(const IWorldCollider3D& collider, double x_m, double z_m, double yaw_rad = 0.0);
    void flip_upright(const IWorldCollider3D& collider);

    // 4-phase synchronized adaptive substep loop:
    //   ResetForces -> ComputeForces -> GetMaxSafeDt -> UpdateVelocity -> UpdatePosition -> ResolveHullCollisions
    void step(double frame_dt, const VehicleInput& input, const IWorldCollider3D& collider);

    [[nodiscard]] VehicleCameraPose compute_camera(VehicleCameraMode mode,
                                                   const IWorldCollider3D& collider,
                                                   double world_scale,
                                                   double dt,
                                                   double orbit_yaw_offset = 0.0,
                                                   double orbit_pitch = 0.24);

    [[nodiscard]] VehicleTelemetry telemetry(double world_scale,
                                             const VehicleCameraPose& cam,
                                             VehicleCameraMode mode) const noexcept;

    [[nodiscard]] const VehicleSpec& spec() const noexcept { return spec_; }
    [[nodiscard]] const RigidBody3D& body() const noexcept { return body_; }
    [[nodiscard]] RigidBody3D& body() noexcept { return body_; }
    [[nodiscard]] const std::array<VehicleWheelState, 4>& wheels() const noexcept { return wheels_; }
    [[nodiscard]] int gear() const noexcept { return gear_; }
    [[nodiscard]] double rpm() const noexcept { return rpm_; }
    [[nodiscard]] double speed_ms() const noexcept { return speed_ms_; }
    [[nodiscard]] double throttle_applied() const noexcept { return last_throttle_; }
    [[nodiscard]] double brake_applied() const noexcept { return last_brake_; }
    [[nodiscard]] bool handbrake_applied() const noexcept { return last_handbrake_; }
    [[nodiscard]] double yaw_rad() const noexcept;
    [[nodiscard]] double pitch_deg() const noexcept;
    [[nodiscard]] double roll_deg() const noexcept;
    [[nodiscard]] int grounded_count() const noexcept;

private:
    void init_wheels() noexcept;
    void reset_forces() noexcept;
    void compute_forces(const VehicleInput& input, const IWorldCollider3D& collider, double dt);
    void update_velocity(double dt, const VehicleInput& input);
    void update_position(double dt);
    void resolve_hull_collisions(const IWorldCollider3D& collider);
    void update_drivetrain(double dt, double throttle, double brake, bool handbrake) noexcept;
    [[nodiscard]] double engine_torque(double rpm) const noexcept;

    VehicleSpec spec_;
    RigidBody3D body_;
    std::array<VehicleWheelState, 4> wheels_{};
    std::array<double, 4> wheel_net_torque_{};
    std::array<double, 4> wheel_brake_torque_{};

    double steer_input_smooth_ = 0.0; // [-1..+1]
    double rpm_ = 850.0;
    int gear_ = 1;                    // -1=R, 0=N, 1..6
    double shift_cooldown_ = 0.0;
    double speed_ms_ = 0.0;
    double last_throttle_ = 0.0;
    double last_brake_ = 0.0;
    bool last_handbrake_ = false;
    Vec3d last_accel_local_{0.0};
    Vec3d prev_vel_world_{0.0};
    int substeps_last_ = 0;
    int hull_hits_last_ = 0;

    // Camera spring state
    bool cam_initialized_ = false;
    Vec3d cam_eye_smooth_{0.0};
    Vec3d cam_target_smooth_{0.0};
    double cam_fov_smooth_ = 56.0;
};

} // namespace rt
