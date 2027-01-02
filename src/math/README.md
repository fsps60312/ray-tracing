# `src/math/`

Header-only `constexpr` math and deterministic RNG shared by the CPU tracer, headless renderer, and unit tests.

## Files
- `math.h` — `Vec2`, `Vec3`, `Vec4`, `std::numbers::pi_v<float>`, `std::clamp`/`std::lerp` helpers, `dot`, `cross`, `reflect`, `refract`, `pcg_hash`, `Rng`, plus compile-time `static_assert` checks.
- `color.h` — ACES Filmic tone mapping (`aces_tonemap_channel`, `aces_tonemap`) and `linear_to_srgb_byte` shared by headless render tools.
- `world_pos.h` — strongly-typed large-world floating-origin coordinates (`TileCoord` `int32_t` 2 km grid + `WorldPos` local `float32` `[-10, +10)` = 55 bits of uniform `< 0.1 mm` precision, exact integer tile subtraction, `TileCoordHash`, and compile-time guards against raw `Vec3` mixing).

## Invariants
- Keep PCG hash constants identical to the GLSL/WGSL shaders (`747796405u`, `2891336453u`, `277803737u`) for reproducible GPU/CPU parity.
- Preserve `constexpr` + `noexcept` + `[[nodiscard]]` on pure math helpers.
