#pragma once

#ifdef __wasm__
#error "src/io/scene_loader.h is desktop filesystem-only and must not be included in WebAssembly builds."
#endif

#include "scene/scene.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace rt {

// Parses a declarative .scene manifest from memory into a finalized Scene.
[[nodiscard]] std::optional<Scene> load_scene_from_text(std::string_view text,
                                                        const std::filesystem::path& base_dir = {},
                                                        std::string* out_error = nullptr,
                                                        int ground_res = 2048);

// Loads a standalone Wavefront .obj, declarative .scene manifest, RTB1, or RTP1 binary into a Scene.
[[nodiscard]] std::optional<Scene> load_scene_from_file(const std::filesystem::path& path,
                                                        std::string* out_error = nullptr,
                                                        int ground_res = 2048,
                                                        bool build_initial_lod = true);

} // namespace rt
