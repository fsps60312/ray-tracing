#pragma once

#include "scene/scene.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace rt {

// Parses a declarative .scene manifest from memory into a finalized Scene.
[[nodiscard]] std::optional<Scene> load_scene_from_text(std::string_view text,
                                                        const std::filesystem::path& base_dir = {},
                                                        std::string* out_error = nullptr);

// Loads a standalone Wavefront .obj OR a declarative .scene manifest into a finalized Scene
// (BVH built + RGBA8 texture atlas packed).
[[nodiscard]] std::optional<Scene> load_scene_from_file(const std::filesystem::path& path,
                                                        std::string* out_error = nullptr);

} // namespace rt
