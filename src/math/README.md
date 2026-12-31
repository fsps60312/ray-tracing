# `src/math/`

Header-only `constexpr` math and deterministic RNG shared by the CPU tracer, headless renderer, and unit tests.

## Files
- `math.h` — `Vec2`, `Vec3`, `Vec4`, `std::numbers::pi_v<float>`, `std::clamp`/`std::lerp` helpers, `dot`, `cross`, `reflect`, `refract`, `pcg_hash`, `Rng`, plus compile-time `static_assert` checks.

## Invariants
- Keep PCG hash constants identical to the GLSL/WGSL shaders (`747796405u`, `2891336453u`, `277803737u`) for reproducible GPU/CPU parity.
- Preserve `constexpr` + `noexcept` + `[[nodiscard]]` on pure math helpers.
