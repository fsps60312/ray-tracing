# `src/physics/`

Zero-dependency, double-precision 6-DOF 3D rigid-body & vehicle dynamics module (shared SSOT across native desktop C++23 and WebAssembly).

## Files
- `rigid_body_3d.{h,cpp}` — `Vec3d`, unit-quaternion `Quatd`, and `RigidBody3D` with body-frame Euler gyroscopic coupling, adaptive `GetMaxSafeDt()`, impulses, and damping.
- `collision_world_3d.h` — abstract `IWorldCollider3D` SI-meter raycast interface (`RayHit3D`).
- `scene_collider.{h,cpp}` — `SceneCollider3D` adapter over `Scene::raycast_primary()` (static BVH + TLAS) with world-scale conversion and optional `NavDemGrid` ground fallback.
- `vehicle_3d.{h,cpp}` — 4-phase adaptive sports-sedan simulator: 4-wheel raycast suspension + anti-roll bars, Ackermann speed-sensitive steering, Pacejka Magic Formula combined-slip tires with friction ellipse & low-speed regularization, 6-speed auto drivetrain, aerodynamics, 12-probe 3D hull collision solver, and 4-mode collision-aware camera rig (`Chase`, `Hood`, `BumperFpv`, `Orbit`).
- `vehicle_mesh.{h,cpp}` — procedural articulated sports-sedan mesh generator (glossy `Coat` chassis, tinted `Dielectric` glass, dynamic brake/reverse lights, 4 steered/spinning alloy wheels) + fast base-0 mini-BVH builder for the reserved GPU tail slice.

## Invariants
- Zero OpenGL, OS, or rendering dependencies inside `rigid_body_3d`, `collision_world_3d`, and `vehicle_3d`.
- Strict SI units in `double` precision (`m`, `kg`, `N`, `N·m`, `rad`, `s`).
- 4-phase adaptive synchronized substep loop (`ResetForces -> ComputeForces -> GetMaxSafeDt -> UpdateVelocity -> UpdatePosition -> ResolveHullCollisions`).
