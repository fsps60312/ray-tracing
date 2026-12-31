#pragma once

#include <string_view>

// Single Source of Truth for built-in procedural sphere presets.
// C++ loads these directly via load_scene_from_text(); tools/build_web.py extracts the
// RT_SCENE_BEGIN/END blocks to inject the exact same definitions into web/index.html.

namespace rt::presets {

// RT_SCENE_BEGIN:showcase
inline constexpr std::string_view kShowcaseSceneText = R"(
camera target 0.0 0.85 0.0 yaw 0.35 pitch 0.22 distance 6.2 fov 45.0
sky 1.0
metal_roughness 0.08
sphere pos 0.0 -100.0 0.0 radius 100.0 albedo 0.42 0.44 0.48 mat diffuse rough 0.0 ior 1.5 emission 0.0
sphere pos 0.0 1.0 0.0 radius 1.0 albedo 0.88 0.78 0.58 mat metal rough 0.08 ior 1.5 emission 0.0
sphere pos -2.05 0.85 0.55 radius 0.85 albedo 0.97 0.99 1.0 mat dielectric rough 0.0 ior 1.5 emission 0.0
sphere pos 2.1 0.8 0.3 radius 0.8 albedo 0.78 0.27 0.22 mat diffuse rough 0.0 ior 1.5 emission 0.0
sphere pos -1.6 4.4 1.8 radius 1.1 albedo 1.0 0.88 0.72 mat emissive rough 0.0 ior 1.0 emission 6.5
sphere pos 1.85 0.42 1.75 radius 0.42 albedo 0.45 0.82 1.0 mat emissive rough 0.0 ior 1.0 emission 5.5
sphere pos -1.0 0.55 -2.3 radius 0.55 albedo 0.20 0.58 0.56 mat diffuse rough 0.0 ior 1.5 emission 0.0
sphere pos 1.65 0.65 -2.1 radius 0.65 albedo 0.85 0.88 0.92 mat metal rough 0.08 ior 1.5 emission 0.0
sphere pos -0.35 0.32 1.95 radius 0.32 albedo 0.86 0.84 0.79 mat diffuse rough 0.0 ior 1.5 emission 0.0
)";
// RT_SCENE_END:showcase

// RT_SCENE_BEGIN:cornell_orbs
inline constexpr std::string_view kCornellOrbsSceneText = R"(
camera target 0.0 1.75 -0.35 yaw 0.0 pitch 0.03 distance 6.1 fov 46.0
sky 0.14
metal_roughness 0.04
sphere pos 0.0 -60.0 0.0 radius 60.0 albedo 0.72 0.70 0.67 mat diffuse rough 0.0 ior 1.5 emission 0.0
sphere pos 0.0 64.6 0.0 radius 60.0 albedo 0.74 0.73 0.70 mat diffuse rough 0.0 ior 1.5 emission 0.0
sphere pos -63.35 2.3 0.0 radius 60.0 albedo 0.76 0.16 0.14 mat diffuse rough 0.0 ior 1.5 emission 0.0
sphere pos 63.35 2.3 0.0 radius 60.0 albedo 0.14 0.62 0.28 mat diffuse rough 0.0 ior 1.5 emission 0.0
sphere pos 0.0 2.3 -63.2 radius 60.0 albedo 0.74 0.73 0.70 mat diffuse rough 0.0 ior 1.5 emission 0.0
sphere pos 0.0 4.55 -0.35 radius 1.05 albedo 1.0 0.90 0.74 mat emissive rough 0.0 ior 1.0 emission 9.0
sphere pos 0.0 1.65 0.25 radius 0.92 albedo 0.98 0.99 1.0 mat dielectric rough 0.0 ior 1.52 emission 0.0
sphere pos -1.65 0.98 -1.15 radius 0.98 albedo 0.90 0.92 0.95 mat metal rough 0.04 ior 1.5 emission 0.0
sphere pos 1.62 0.80 -0.95 radius 0.80 albedo 0.94 0.74 0.34 mat metal rough 0.10 ior 1.5 emission 0.0
sphere pos -1.15 0.40 1.15 radius 0.40 albedo 0.88 0.86 0.82 mat diffuse rough 0.0 ior 1.5 emission 0.0
)";
// RT_SCENE_END:cornell_orbs

} // namespace rt::presets
