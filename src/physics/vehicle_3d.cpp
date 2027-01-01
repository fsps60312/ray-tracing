#include "physics/vehicle_3d.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace rt {
namespace {

constexpr double kGravity = 9.80665;
constexpr double kPi = 3.14159265358979323846;
constexpr std::array<double, 8> kGearRatios = {-3.38, 0.0, 3.82, 2.20, 1.52, 1.16, 0.92, 0.75}; // index = gear + 1
constexpr double kIdleRpm = 800.0;
constexpr double kRedlineRpm = 6800.0;

[[nodiscard]] double clampd(double v, double lo, double hi) noexcept {
    return std::clamp(v, lo, hi);
}

// Pacejka Magic Formula 1D curve: y(x) = D * sin(C * atan(B*x - E*(B*x - atan(B*x))))
[[nodiscard]] double pacejka(double x, double B, double C, double D, double E) noexcept {
    const double bx = B * x;
    return D * std::sin(C * std::atan(bx - E * (bx - std::atan(bx))));
}

} // namespace

Vehicle3D::Vehicle3D(const VehicleSpec& spec) : spec_(spec) {
    init_wheels();
    reset({0.0, spec_.com_height + spec_.wheel_radius, 0.0}, 0.0);
}

void Vehicle3D::init_wheels() noexcept {
    const double half_w = 0.5 * spec_.track;
    // 52% front / 48% rear static weight distribution (front axle closer to CoM).
    const double front_z = -0.48 * spec_.wheelbase;
    const double rear_z = 0.52 * spec_.wheelbase;
    const double hp_y = -0.02; // attachment slightly below chassis CoM

    // FL=0, FR=1, RL=2, RR=3 (-Z forward, +X right)
    const std::array<Vec3d, 4> hps = {
        Vec3d{-half_w, hp_y, front_z},
        Vec3d{ half_w, hp_y, front_z},
        Vec3d{-half_w, hp_y, rear_z},
        Vec3d{ half_w, hp_y, rear_z},
    };
    for (size_t i = 0u; i < 4u; ++i) {
        VehicleWheelState w{};
        w.hardpoint_local = hps[i];
        w.rest_length = spec_.susp_rest_length;
        w.min_length = spec_.susp_min_length;
        w.max_length = spec_.susp_max_length;
        w.radius = spec_.wheel_radius;
        w.is_front = (i < 2u);
        w.is_left = (i == 0u || i == 2u);
        w.prev_length = spec_.susp_rest_length;
        w.suspension_len = spec_.susp_rest_length;
        wheels_[i] = w;
    }
}

void Vehicle3D::reset(const Vec3d& pos_m, double yaw_rad) {
    body_.SetMassAndInertia(spec_.mass, spec_.inertia_local);
    body_.position = pos_m;
    body_.velocity = Vec3d{0.0};
    body_.orientation = Quatd::FromAxisAngle({0.0, 1.0, 0.0}, yaw_rad);
    body_.angular_velocity = Vec3d{0.0};
    body_.ResetForces();
    body_.Wake();
    body_.SaveSnapshot();

    steer_input_smooth_ = 0.0;
    rpm_ = kIdleRpm;
    gear_ = 1;
    shift_cooldown_ = 0.0;
    speed_ms_ = 0.0;
    last_throttle_ = 0.0;
    last_brake_ = 0.0;
    last_handbrake_ = false;
    last_accel_local_ = Vec3d{0.0};
    prev_vel_world_ = Vec3d{0.0};
    substeps_last_ = 0;
    hull_hits_last_ = 0;
    cam_initialized_ = false;

    for (auto& w : wheels_) {
        w.compression = 0.25;
        w.suspension_len = spec_.susp_rest_length * 0.85;
        w.prev_length = w.suspension_len;
        w.normal_load = spec_.mass * kGravity * 0.25;
        w.steer_angle = 0.0;
        w.spin_angle = 0.0;
        w.omega = 0.0;
        w.slip_ratio = 0.0;
        w.slip_angle = 0.0;
        w.combined_slip = 0.0;
        w.grounded = false;
    }
}

void Vehicle3D::spawn_on_ground(const IWorldCollider3D& collider, double x_m, double z_m, double yaw_rad) {
    const double probe_top_y = 600.0;
    const RayHit3D hit = collider.raycast({x_m, probe_top_y, z_m}, {0.0, -1.0, 0.0}, 1000.0);
    const double ground_y = hit.hit ? hit.point.y : 0.0;
    const double static_sag = (spec_.mass * kGravity * 0.25) / spec_.susp_k_front;
    const double rest_com_y = ground_y + spec_.wheel_radius + spec_.susp_rest_length - static_sag - 0.02;
    reset({x_m, rest_com_y, z_m}, yaw_rad);
    // Warm-settle for 0.35 s so suspension starts crisp and rock-steady.
    VehicleInput idle{};
    idle.handbrake = true;
    for (int i = 0; i < 21; ++i) {
        step(1.0 / 60.0, idle, collider);
    }
    body_.velocity = Vec3d{0.0};
    body_.angular_velocity = Vec3d{0.0};
    prev_vel_world_ = Vec3d{0.0};
    last_accel_local_ = Vec3d{0.0};
    gear_ = 1;
    shift_cooldown_ = 0.0;
    rpm_ = kIdleRpm;
    last_throttle_ = 0.0;
    last_brake_ = 0.0;
    last_handbrake_ = false;
    for (auto& w : wheels_) {
        w.omega = 0.0;
        w.spin_angle = 0.0;
    }
    cam_initialized_ = false;
}

void Vehicle3D::flip_upright(const IWorldCollider3D& collider) {
    // Preserve horizontal heading even when rolled completely upside down or vertical.
    const Vec3d fwd = body_.orientation.Forward();
    double yaw = 0.0;
    if (std::hypot(fwd.x, fwd.z) >= 0.1) {
        yaw = std::atan2(-fwd.x, -fwd.z);
    } else {
        const Vec3d up = body_.orientation.Up();
        if (std::hypot(up.x, up.z) >= 0.1) {
            yaw = std::atan2(-up.x, -up.z);
        }
    }

    // Probe directly beneath the car first so flipping under a viaduct won't snap onto the roof above.
    RayHit3D hit = collider.raycast({body_.position.x, body_.position.y + 4.0, body_.position.z},
                                    {0.0, -1.0, 0.0}, 12.0);
    if (!hit.hit) {
        hit = collider.raycast({body_.position.x, 600.0, body_.position.z},
                               {0.0, -1.0, 0.0}, 1000.0);
    }
    const double ground_y = hit.hit ? hit.point.y : 0.0;
    const double static_sag = (spec_.mass * kGravity * 0.25) / spec_.susp_k_front;
    const double rest_y = ground_y + spec_.wheel_radius + spec_.susp_rest_length - static_sag;

    body_.position.y = std::max(body_.position.y, rest_y) + 0.35;
    body_.orientation = Quatd::FromAxisAngle({0.0, 1.0, 0.0}, yaw);
    body_.velocity = Vec3d{0.0};
    body_.angular_velocity = Vec3d{0.0};
    body_.ResetForces();
    body_.Wake();
    body_.SaveSnapshot();

    prev_vel_world_ = Vec3d{0.0};
    last_accel_local_ = Vec3d{0.0};
    steer_input_smooth_ = 0.0;
    speed_ms_ = 0.0;
    last_throttle_ = 0.0;
    last_brake_ = 0.0;
    last_handbrake_ = false;
    gear_ = 1;
    shift_cooldown_ = 0.0;
    rpm_ = kIdleRpm;
    for (auto& w : wheels_) {
        w.omega = 0.0;
        w.suspension_len = spec_.susp_rest_length * 0.90;
        w.prev_length = w.suspension_len;
        w.compression = 0.20;
        w.slip_ratio = 0.0;
        w.slip_angle = 0.0;
        w.combined_slip = 0.0;
    }
}

double Vehicle3D::engine_torque(double rpm) const noexcept {
    // 2.0L Turbocharged I4 curve: 256 hp (191 kW) @ 4800 RPM, flat 380 N*m plateau 1800..4800 RPM.
    const double r = clampd(rpm, kIdleRpm, kRedlineRpm);
    if (r < 1800.0) {
        const double t = (r - kIdleRpm) / (1800.0 - kIdleRpm);
        return 210.0 + 170.0 * t;
    }
    if (r <= 4800.0) {
        return 380.0;
    }
    const double t = (r - 4800.0) / (kRedlineRpm - 4800.0);
    return 380.0 - 105.0 * t; // tapers cleanly to 275 N*m @ 6800 RPM
}

void Vehicle3D::reset_forces() noexcept {
    body_.ResetForces();
}

void Vehicle3D::update_drivetrain(double dt, double raw_throttle, double raw_brake, bool handbrake) noexcept {
    const double fwd_speed = dot(body_.velocity, body_.orientation.Forward());
    speed_ms_ = fwd_speed;
    shift_cooldown_ = std::max(0.0, shift_cooldown_ - dt);

    // Automatic reverse <-> first transition with safe stop hysteresis (using raw user pedals).
    if (gear_ >= 1 && !handbrake && raw_brake > 0.25 && raw_throttle < 0.05 && fwd_speed < 0.15) {
        gear_ = -1;
        shift_cooldown_ = 0.25;
    } else if (gear_ == -1 && raw_throttle > 0.20 && fwd_speed > -0.5) {
        gear_ = 1;
        shift_cooldown_ = 0.25;
    } else if (gear_ == 0) {
        gear_ = 1;
    }

    const double active_drive = (gear_ == -1) ? raw_brake : raw_throttle;
    const double ratio = kGearRatios[static_cast<size_t>(gear_ + 1)];
    double avg_wheel_omega = 0.0;
    for (const auto& w : wheels_) {
        avg_wheel_omega += w.omega;
    }
    avg_wheel_omega *= 0.25;
    const double wheel_rpm = std::fabs(avg_wheel_omega) * std::fabs(ratio) * spec_.final_drive * (60.0 / (2.0 * kPi));
    const double target_rpm = clampd(std::max(kIdleRpm + active_drive * 650.0, wheel_rpm), kIdleRpm, kRedlineRpm);
    rpm_ += (target_rpm - rpm_) * clampd(dt * 12.0, 0.0, 1.0);

    if (shift_cooldown_ <= 0.0 && !handbrake) {
        if (gear_ >= 1 && gear_ < 6 && rpm_ > 6400.0 && fwd_speed > 2.0) {
            ++gear_;
            shift_cooldown_ = 0.28;
        } else if (gear_ > 1 && rpm_ < 2200.0) {
            --gear_;
            shift_cooldown_ = 0.28;
        }
    }
}

void Vehicle3D::compute_forces(const VehicleInput& raw_input, const IWorldCollider3D& collider, double dt) {
    // When in reverse, S/Down accelerates backwards and W/Up brakes forwards.
    double eff_throttle = clampd(raw_input.throttle, 0.0, 1.0);
    double eff_brake = clampd(raw_input.brake, 0.0, 1.0);
    double target_steer = clampd(raw_input.steer, -1.0, 1.0);
    const bool handbrake = raw_input.handbrake;

    // Rate-limit steering input with quicker return-to-center.
    const double steer_rate = (std::fabs(target_steer) < 0.05) ? (spec_.steer_rate * 1.45) : spec_.steer_rate;
    const double max_d_steer = steer_rate * dt;
    steer_input_smooth_ += clampd(target_steer - steer_input_smooth_, -max_d_steer, max_d_steer);

    const double fwd_speed = dot(body_.velocity, body_.orientation.Forward());
    const double abs_speed = std::fabs(fwd_speed);

    // Update gear selection using raw user pedals BEFORE mapping effective drive/brake commands.
    update_drivetrain(dt, eff_throttle, eff_brake, handbrake);

    // Effective drive/brake swap cleanly while reversing.
    double drive_cmd = eff_throttle;
    double brake_cmd = eff_brake;
    if (gear_ == -1) {
        if (eff_brake > 0.05 && eff_throttle < 0.05) {
            drive_cmd = eff_brake;
            brake_cmd = 0.0;
        } else if (eff_throttle > 0.05 && fwd_speed < -0.2) {
            drive_cmd = 0.0;
            brake_cmd = eff_throttle;
        } else {
            drive_cmd = 0.0;
            brake_cmd = 0.0;
        }
    }
    last_throttle_ = drive_cmd;
    last_brake_ = brake_cmd;
    last_handbrake_ = handbrake;

    // Speed-sensitive max steer angle + Ackermann geometry.
    const double speed_t = clampd(abs_speed / 33.33, 0.0, 1.0); // 0..120 km/h
    const double max_lock = spec_.max_steer_low_rad + (spec_.max_steer_high_rad - spec_.max_steer_low_rad) * speed_t;
    // Positive user steer = right turn = negative yaw around +Y.
    const double center_steer = -steer_input_smooth_ * max_lock;

    if (std::fabs(center_steer) > 1e-4) {
        const double turn_r = spec_.wheelbase / std::tan(std::fabs(center_steer));
        const double half_tr = 0.5 * spec_.track;
        const double inner_ang = std::atan(spec_.wheelbase / std::max(0.5, turn_r - half_tr));
        const double outer_ang = std::atan(spec_.wheelbase / (turn_r + half_tr));
        if (center_steer > 0.0) { // steering left
            wheels_[0].steer_angle = inner_ang;
            wheels_[1].steer_angle = outer_ang;
        } else { // steering right
            wheels_[0].steer_angle = -outer_ang;
            wheels_[1].steer_angle = -inner_ang;
        }
    } else {
        wheels_[0].steer_angle = 0.0;
        wheels_[1].steer_angle = 0.0;
    }
    wheels_[2].steer_angle = 0.0;
    wheels_[3].steer_angle = 0.0;

    // Step 1: Suspension raycasts & normal load computation.
    const Vec3d car_up = body_.orientation.Up();
    const Vec3d ray_dir = -car_up;
    std::array<double, 4> spring_forces{};
    std::array<double, 4> raw_comp{};
    for (size_t i = 0u; i < 4u; ++i) {
        auto& w = wheels_[i];
        w.prev_length = w.suspension_len;
        const Vec3d hp_world = body_.position + body_.orientation.RotateVec(w.hardpoint_local);
        const double max_ray = w.max_length + w.radius;
        const RayHit3D hit = collider.raycast(hp_world, ray_dir, max_ray);
        if (hit.hit && hit.normal.y > 0.25) {
            w.grounded = true;
            w.contact_point = hit.point;
            w.contact_normal = hit.normal;
            w.surface_mu = hit.surface_mu;
            const double susp_len = clampd(hit.t - w.radius, w.min_length, w.max_length);
            w.suspension_len = susp_len;
            const double travel = std::max(0.0, w.rest_length - susp_len);
            w.compression = clampd((w.max_length - susp_len) / (w.max_length - w.min_length), 0.0, 1.0);
            raw_comp[i] = w.max_length - susp_len;

            const double susp_vel = (w.prev_length - susp_len) / std::max(dt, 1e-6); // + = compressing
            const double k = w.is_front ? spec_.susp_k_front : spec_.susp_k_rear;
            const double c = (susp_vel >= 0.0) ? spec_.susp_c_bump : spec_.susp_c_rebound;
            double f_n = k * travel + c * susp_vel;
            // Bump-stop progressive spring near full compression.
            if (susp_len <= w.min_length + 0.03) {
                f_n += 45000.0 * (w.min_length + 0.03 - susp_len);
            }
            spring_forces[i] = std::max(0.0, f_n);
        } else {
            w.grounded = false;
            w.suspension_len = w.max_length;
            w.compression = 0.0;
            w.normal_load = 0.0;
            w.slip_ratio = 0.0;
            w.slip_angle = 0.0;
            w.combined_slip = 0.0;
        }
    }

    // Step 2: Anti-roll bars (couple left & right wheel travel per axle).
    const double arb_f = (raw_comp[0] - raw_comp[1]) * spec_.arb_k_front;
    const double arb_r = (raw_comp[2] - raw_comp[3]) * spec_.arb_k_rear;
    if (wheels_[0].grounded || wheels_[1].grounded) {
        spring_forces[0] = std::max(0.0, spring_forces[0] + arb_f);
        spring_forces[1] = std::max(0.0, spring_forces[1] - arb_f);
    }
    if (wheels_[2].grounded || wheels_[3].grounded) {
        spring_forces[2] = std::max(0.0, spring_forces[2] + arb_r);
        spring_forces[3] = std::max(0.0, spring_forces[3] - arb_r);
    }

    // Step 3: Drive torque from 6-speed gearbox & engine curve (88% AWD efficiency).
    const double ratio = kGearRatios[static_cast<size_t>(gear_ + 1)];
    double rev_cut = 1.0;
    if (gear_ == -1 || gear_ == 6) {
        double avg_w = 0.0;
        for (const auto& w : wheels_) avg_w += std::fabs(w.omega);
        avg_w *= 0.25;
        const double drv_rpm = std::max(rpm_, avg_w * std::fabs(ratio) * spec_.final_drive * (60.0 / (2.0 * kPi)));
        if (drv_rpm > kRedlineRpm - 120.0) {
            rev_cut = clampd((kRedlineRpm + 80.0 - drv_rpm) / 200.0, 0.0, 1.0);
        }
    }
    const double total_drive_torque = engine_torque(rpm_) * drive_cmd * rev_cut * ratio * spec_.final_drive * 0.88;
    const double front_drive_t = total_drive_torque * (1.0 - spec_.awd_rear_bias) * 0.5;
    const double rear_drive_t = total_drive_torque * spec_.awd_rear_bias * 0.5;

    // Step 4: Per-wheel suspension normal force + Pacejka combined-slip tire forces + 4-ch ABS.
    const Quatd q_car = body_.orientation;
    for (size_t i = 0u; i < 4u; ++i) {
        auto& w = wheels_[i];
        const double drive_t = w.is_front ? front_drive_t : rear_drive_t;
        // 65/35 front/rear ventilated disc brake bias: 0.325 per front wheel, 0.175 per rear wheel.
        double brake_t = brake_cmd * spec_.brake_torque_max * (w.is_front ? 0.325 : 0.175)
                       + ((handbrake && !w.is_front) ? spec_.handbrake_torque : 0.0);

        if (!w.grounded) {
            // Free-spinning wheel in air: integrate inside update_velocity(sub_dt).
            wheel_net_torque_[i] = drive_t;
            wheel_brake_torque_[i] = brake_t;
            continue;
        }

        const double Fz = spring_forces[i];
        w.normal_load = Fz;

        // Suspension force acts along contact normal at the wheel attachment point.
        const Vec3d hp_world = body_.position + q_car.RotateVec(w.hardpoint_local);
        body_.AddForceAtWorldPoint(w.contact_normal * Fz, hp_world);

        // Tire frame projected onto contact plane.
        const Quatd q_wheel = (q_car * Quatd::FromAxisAngle({0.0, 1.0, 0.0}, w.steer_angle)).Normalized();
        Vec3d w_fwd = q_wheel.Forward();
        w_fwd = safe_normalize(w_fwd - w.contact_normal * dot(w_fwd, w.contact_normal), q_car.Forward());
        const Vec3d w_right = safe_normalize(cross(w_fwd, w.contact_normal), q_car.Right());

        const Vec3d v_pt = body_.GetVelocityAtWorldPoint(w.contact_point);
        const double v_long = dot(v_pt, w_fwd);
        const double v_lat = dot(v_pt, w_right);

        // Low-speed regularization eliminates parked creep/jitter below 1.5 m/s.
        const double v_abs = std::hypot(v_long, v_lat);
        const double denom_long = std::max(std::fabs(v_long), 1.5);
        const double wheel_surf_v = w.omega * w.radius;
        const double kappa = clampd((wheel_surf_v - v_long) / denom_long, -2.5, 2.5);
        const double alpha = std::atan2(v_lat, std::max(std::fabs(v_long), 1.5));

        w.slip_ratio = kappa;
        w.slip_angle = alpha;

        // 4-channel ABS modulation keeps wheels near peak longitudinal grip (~11-14% slip) under full braking.
        if (brake_cmd > 0.1 && !handbrake && std::fabs(v_long) > 2.5 && v_long * kappa < -0.14 * std::fabs(v_long)) {
            const double excess = std::fabs(kappa) - 0.14;
            brake_t *= clampd(1.0 - excess * 4.5, 0.15, 1.0);
        }

        // UHP 225/45R18 street tire load sensitivity + Pacejka Magic Formula curves.
        const double load_sens = clampd(1.05 - 0.000018 * Fz, 0.85, 1.10);
        const double peak_fx = spec_.tire_mu_long * w.surface_mu * load_sens * Fz;
        const double peak_fy = spec_.tire_mu_lat * w.surface_mu * load_sens * Fz;

        double fx_raw = pacejka(kappa, 12.0, 1.65, peak_fx, -0.30);
        double fy_raw = -pacejka(alpha, 11.5, 1.40, peak_fy, -0.40);

        // Blend gentle viscous damping at very low speeds so the car holds dead-still when parked/braked.
        if (v_abs < 1.5) {
            const double low_w = 1.0 - (v_abs / 1.5);
            const double damp_c = spec_.mass * 2.2 * low_w;
            fy_raw += clampd(-v_lat * damp_c, -peak_fy, peak_fy) * 0.65;
            if (brake_cmd > 0.1 || (handbrake && !w.is_front) || drive_cmd < 0.02) {
                fx_raw += clampd(-v_long * damp_c * 0.8, -peak_fx, peak_fx) * 0.65;
            }
        }

        // Friction ellipse combined-slip coupling.
        double fx = fx_raw;
        double fy = fy_raw;
        if (peak_fx > 1e-4 && peak_fy > 1e-4) {
            const double util = std::hypot(fx / peak_fx, fy / peak_fy);
            w.combined_slip = util;
            if (util > 1.0) {
                const double inv = 1.0 / util;
                fx *= inv;
                fy *= inv;
            }
        } else {
            w.combined_slip = 0.0;
        }

        // Rolling resistance along tire forward axis.
        if (std::fabs(v_long) > 0.05) {
            fx -= (v_long > 0.0 ? 1.0 : -1.0) * spec_.rolling_res_mu * Fz;
        }

        // Apply tire traction force at contact patch slightly raised (0.45 * susp arm) for realistic body roll/dive.
        const Vec3d tire_force = w_fwd * fx + w_right * fy;
        const Vec3d force_pt = w.contact_point + car_up * (w.radius * 0.35);
        body_.AddForceAtWorldPoint(tire_force, force_pt);

        // Defer wheel angular integration to update_velocity(sub_dt) for exact adaptive step parity.
        const double ground_t = -fx * w.radius;
        wheel_net_torque_[i] = drive_t + ground_t;
        wheel_brake_torque_[i] = brake_t;
    }

    // Step 5: Aerodynamic drag + front/rear downforce.
    const double v2 = length_sq(body_.velocity);
    if (v2 > 1e-4) {
        const double v = std::sqrt(v2);
        const Vec3d drag = body_.velocity * (-0.5 * 1.225 * spec_.aero_drag_cd_a * v);
        body_.AddForce(drag);

        const double df_f = spec_.aero_downforce_f * v2;
        const double df_r = spec_.aero_downforce_r * v2;
        body_.AddForceAtWorldPoint(-car_up * df_f, body_.position + q_car.RotateVec({0.0, 0.0, -0.5 * spec_.wheelbase}));
        body_.AddForceAtWorldPoint(-car_up * df_r, body_.position + q_car.RotateVec({0.0, 0.0,  0.5 * spec_.wheelbase}));
    }
}

void Vehicle3D::update_velocity(double dt, const VehicleInput& /*input*/) {
    body_.IntegrateVelocity(dt, {0.0, -kGravity, 0.0}, 0.03, 0.08);
    for (size_t i = 0u; i < 4u; ++i) {
        auto& w = wheels_[i];
        const double net_t = wheel_net_torque_[i];
        const double brake_t = wheel_brake_torque_[i];
        if (brake_t > 0.0) {
            const double free_omega = w.omega + (net_t / spec_.wheel_inertia) * dt;
            const double max_brake_dw = (brake_t / spec_.wheel_inertia) * dt;
            if (std::fabs(free_omega) <= max_brake_dw) {
                w.omega = 0.0;
            } else {
                w.omega = free_omega - (free_omega > 0.0 ? 1.0 : -1.0) * max_brake_dw;
            }
        } else {
            w.omega += (net_t / spec_.wheel_inertia) * dt;
        }
        w.omega = clampd(w.omega, -140.0, 140.0);
        w.spin_angle += w.omega * dt;
    }
}

void Vehicle3D::update_position(double dt) {
    body_.IntegratePosition(dt);
}

void Vehicle3D::resolve_hull_collisions(const IWorldCollider3D& collider) {
    // 12 outward chassis probes (8 OBB corners + 4 bumper/side midpoints).
    const Vec3d h = spec_.hull_half;
    const double cy = spec_.hull_center_y;
    const std::array<Vec3d, 12> local_pts = {
        Vec3d{-h.x, cy - h.y + 0.14, -h.z}, Vec3d{ h.x, cy - h.y + 0.14, -h.z},
        Vec3d{-h.x, cy - h.y + 0.14,  h.z}, Vec3d{ h.x, cy - h.y + 0.14,  h.z},
        Vec3d{-h.x, cy + h.y,        -h.z}, Vec3d{ h.x, cy + h.y,        -h.z},
        Vec3d{-h.x, cy + h.y,         h.z}, Vec3d{ h.x, cy + h.y,         h.z},
        Vec3d{ 0.0, cy,              -h.z}, Vec3d{ 0.0, cy,               h.z},
        Vec3d{-h.x, cy,               0.0}, Vec3d{ h.x, cy,               0.0},
    };
    const Vec3d center_world = body_.position + body_.orientation.RotateVec({0.0, cy, 0.0});
    int hits = 0;
    constexpr double kRestitution = 0.22;
    constexpr double kWallMu = 0.35;

    for (const Vec3d& lp : local_pts) {
        const Vec3d pt_world = body_.position + body_.orientation.RotateVec(lp);
        const Vec3d delta = pt_world - center_world;
        const double dist = length(delta);
        if (dist < 1e-4) continue;
        const Vec3d dir = delta * (1.0 / dist);
        const RayHit3D hit = collider.raycast(center_world, dir, dist);
        if (!hit.hit) continue;
        // Ignore flat road hits on the bottom probes (handled by suspension).
        if (hit.normal.y > 0.72 && lp.y < cy) continue;

        const double pen = dist - hit.t;
        if (pen <= 0.0) continue;
        ++hits;

        const Vec3d n = hit.normal;
        // Positional Baumgarte separation (prevents tunneling through walls/buildings).
        body_.position += n * (pen * 0.85);

        const Vec3d r = hit.point - body_.position;
        const Vec3d v_pt = body_.GetVelocityAtWorldPoint(hit.point);
        const double vn = dot(v_pt, n);
        if (vn < 0.0) {
            const Vec3d rn = cross(r, n);
            const double ang_term = dot(n, cross(body_.ApplyInvInertiaWorld(rn), r));
            const double denom = body_.inv_mass + ang_term;
            const double jn = -(1.0 + kRestitution) * vn / std::max(denom, 1e-6);
            body_.ApplyImpulseAtPoint(n * jn, hit.point);

            // Coulomb sliding wall friction.
            const Vec3d vt = v_pt - n * vn;
            const double vt_len = length(vt);
            if (vt_len > 1e-4) {
                const Vec3d tdir = vt * (1.0 / vt_len);
                const Vec3d rt = cross(r, tdir);
                const double denom_t = body_.inv_mass + dot(tdir, cross(body_.ApplyInvInertiaWorld(rt), r));
                const double jt_unc = -vt_len / std::max(denom_t, 1e-6);
                const double jt = clampd(jt_unc, -kWallMu * jn, kWallMu * jn);
                body_.ApplyImpulseAtPoint(tdir * jt, hit.point);
            }
        }
    }
    hull_hits_last_ = hits;
}

void Vehicle3D::step(double frame_dt, const VehicleInput& input, const IWorldCollider3D& collider) {
    double remaining = clampd(frame_dt, 0.0, 0.05);
    if (remaining <= 1e-6) return;

    const Vec3d v_start = body_.velocity;
    double elapsed = 0.0;
    int steps = 0;

    while (remaining > 1e-6 && steps < 32) {
        body_.SaveSnapshot();
        reset_forces();
        compute_forces(input, collider, std::min(remaining, 1.0 / 240.0));
        const double sub_dt = body_.GetMaxSafeDt(remaining, 1.0 / 240.0);
        update_velocity(sub_dt, input);
        update_position(sub_dt);
        resolve_hull_collisions(collider);
        remaining -= sub_dt;
        elapsed += sub_dt;
        ++steps;
    }

    substeps_last_ = steps;
    if (elapsed > 1e-5) {
        const Vec3d a_world = (body_.velocity - v_start) * (1.0 / elapsed);
        const Vec3d a_local = body_.orientation.Conjugate().RotateVec(a_world);
        last_accel_local_ = last_accel_local_ * 0.72 + a_local * 0.28;
    }
    prev_vel_world_ = body_.velocity;
    speed_ms_ = dot(body_.velocity, body_.orientation.Forward());
}

VehicleCameraPose Vehicle3D::compute_camera(VehicleCameraMode mode,
                                            const IWorldCollider3D& collider,
                                            double world_scale,
                                            double dt,
                                            double orbit_yaw_offset,
                                            double orbit_pitch) {
    const Vec3d fwd = body_.orientation.Forward();
    const Vec3d up = body_.orientation.Up();
    const Vec3d flat_fwd = safe_normalize({fwd.x, 0.0, fwd.z}, {0.0, 0.0, -1.0});
    const double speed_kmh = std::fabs(speed_ms_) * 3.6;

    Vec3d desired_eye{};
    Vec3d desired_target{};
    double desired_fov = 56.0 + clampd(speed_kmh / 140.0, 0.0, 1.0) * 10.0;

    switch (mode) {
        case VehicleCameraMode::Hood:
            desired_eye = body_.position + body_.orientation.RotateVec({0.0, 0.62, -0.55});
            desired_target = desired_eye + fwd * 18.0 + up * -0.4;
            desired_fov = 60.0 + clampd(speed_kmh / 140.0, 0.0, 1.0) * 8.0;
            cam_eye_smooth_ = desired_eye;
            cam_target_smooth_ = desired_target;
            cam_fov_smooth_ = desired_fov;
            cam_initialized_ = true;
            break;

        case VehicleCameraMode::BumperFpv:
            desired_eye = body_.position + body_.orientation.RotateVec({0.0, 0.16, -2.18});
            desired_target = desired_eye + fwd * 22.0;
            desired_fov = 64.0 + clampd(speed_kmh / 140.0, 0.0, 1.0) * 10.0;
            cam_eye_smooth_ = desired_eye;
            cam_target_smooth_ = desired_target;
            cam_fov_smooth_ = desired_fov;
            cam_initialized_ = true;
            break;

        case VehicleCameraMode::Orbit: {
            const double dist = 6.2;
            const double yaw = yaw_rad() + orbit_yaw_offset;
            const double cp = std::cos(orbit_pitch);
            const Vec3d off{std::sin(yaw) * cp * dist, std::sin(orbit_pitch) * dist + 0.8, std::cos(yaw) * cp * dist};
            desired_target = body_.position + Vec3d{0.0, 0.45, 0.0};
            desired_eye = desired_target + off;
            cam_eye_smooth_ = desired_eye;
            cam_target_smooth_ = desired_target;
            cam_fov_smooth_ = 52.0;
            cam_initialized_ = true;
            break;
        }

        case VehicleCameraMode::Chase:
        default: {
            desired_target = body_.position + Vec3d{0.0, 0.72, 0.0} + flat_fwd * 2.2;
            desired_eye = body_.position - flat_fwd * 5.6 + Vec3d{0.0, 2.10, 0.0};
            if (!cam_initialized_) {
                cam_eye_smooth_ = desired_eye;
                cam_target_smooth_ = desired_target;
                cam_fov_smooth_ = desired_fov;
                cam_initialized_ = true;
            } else {
                const double k_eye = 1.0 - std::exp(-9.5 * clampd(dt, 0.001, 0.1));
                const double k_tgt = 1.0 - std::exp(-16.0 * clampd(dt, 0.001, 0.1));
                cam_eye_smooth_ = cam_eye_smooth_ + (desired_eye - cam_eye_smooth_) * k_eye;
                cam_target_smooth_ = cam_target_smooth_ + (desired_target - cam_target_smooth_) * k_tgt;
                cam_fov_smooth_ += (desired_fov - cam_fov_smooth_) * (1.0 - std::exp(-6.0 * clampd(dt, 0.001, 0.1)));
            }
            break;
        }
    }

    // Spring-arm obstacle pull-in so buildings/walls never occlude Chase/Orbit cameras.
    Vec3d final_eye = cam_eye_smooth_;
    if (mode == VehicleCameraMode::Chase || mode == VehicleCameraMode::Orbit) {
        const Vec3d anchor = body_.position + Vec3d{0.0, 0.85, 0.0};
        const Vec3d arm = final_eye - anchor;
        const double arm_len = length(arm);
        if (arm_len > 0.5) {
            const RayHit3D hit = collider.raycast(anchor, arm * (1.0 / arm_len), arm_len);
            if (hit.hit && hit.t > 0.6 && hit.t < arm_len) {
                final_eye = anchor + arm * ((hit.t - 0.35) / arm_len);
            }
        }
    }

    return VehicleCameraPose{
        final_eye * world_scale,
        cam_target_smooth_ * world_scale,
        static_cast<float>(cam_fov_smooth_),
    };
}

double Vehicle3D::yaw_rad() const noexcept {
    const Vec3d f = body_.orientation.Forward();
    return std::atan2(-f.x, -f.z);
}

double Vehicle3D::pitch_deg() const noexcept {
    const Vec3d f = body_.orientation.Forward();
    return std::asin(clampd(f.y, -1.0, 1.0)) * (180.0 / kPi);
}

double Vehicle3D::roll_deg() const noexcept {
    const Vec3d r = body_.orientation.Right();
    return std::asin(clampd(-r.y, -1.0, 1.0)) * (180.0 / kPi);
}

int Vehicle3D::grounded_count() const noexcept {
    int c = 0;
    for (const auto& w : wheels_) {
        if (w.grounded) ++c;
    }
    return c;
}

VehicleTelemetry Vehicle3D::telemetry(double world_scale,
                                      const VehicleCameraPose& cam,
                                      VehicleCameraMode mode) const noexcept {
    VehicleTelemetry t{};
    t.speed_ms = speed_ms_;
    t.speed_kmh = speed_ms_ * 3.6;
    t.rpm = rpm_;
    t.gear = gear_;
    t.steer_deg = steer_input_smooth_ * (spec_.max_steer_low_rad * 180.0 / kPi);
    t.throttle = last_throttle_;
    t.brake = last_brake_;
    t.handbrake = last_handbrake_;
    t.g_lat = last_accel_local_.x / kGravity;
    t.g_lon = -last_accel_local_.z / kGravity;
    t.pitch_deg = pitch_deg();
    t.roll_deg = roll_deg();
    t.grounded_count = grounded_count();
    for (size_t i = 0u; i < 4u; ++i) {
        t.wheel_comp[i] = wheels_[i].compression;
        t.wheel_slip[i] = clampd(wheels_[i].combined_slip, 0.0, 1.5);
    }
    t.car_pos_world = {body_.position.x * world_scale, body_.position.y * world_scale, body_.position.z * world_scale};
    t.car_yaw_rad = yaw_rad();
    t.cam_eye = {cam.eye_world.x, cam.eye_world.y, cam.eye_world.z};
    t.cam_target = {cam.target_world.x, cam.target_world.y, cam.target_world.z};
    t.cam_fov = cam.fov_deg;
    t.cam_mode = static_cast<int>(mode);
    t.substeps_last = substeps_last_;
    t.hull_hits_last = hull_hits_last_;
    return t;
}

} // namespace rt
