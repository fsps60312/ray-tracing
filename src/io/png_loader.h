#pragma once

#include <cstddef>
#include <cstdint>
#ifndef __wasm__
#include <filesystem>
#endif
#include <optional>
#include <span>
#include <vector>

namespace rt {

struct ImageRgba8 {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels; // width * height * 4, top-down RGBA8
};

// Pure-C++23 zero-dependency PNG decoder (8-bit Grayscale/RGB/Indexed/GrayAlpha/RGBA,
// non-interlaced, full RFC 1950/1951 DEFLATE inflate with stored/fixed/dynamic Huffman).
[[nodiscard]] std::optional<ImageRgba8> decode_png_rgba(std::span<const uint8_t> bytes);
#ifndef __wasm__
[[nodiscard]] std::optional<ImageRgba8> load_png_rgba(const std::filesystem::path& path);
#endif

} // namespace rt
