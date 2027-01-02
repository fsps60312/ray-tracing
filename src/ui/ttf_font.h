#pragma once

#ifdef __wasm__
#error "Desktop-only CJK TTF font must never be compiled into rt_core.wasm"
#endif

// Why: Zero-dependency C++23 TrueType (.ttf) parser and 4x-supersampled scanline rasterizer
//      for Traditional Chinese HUD labels and cross-platform 3D street-name signs.
// Depends on: src/ui/embedded_cjk_ttf.h (generated subset), src/io/deflate.h.
// Used by: src/ui/ui.cpp, src/ui/nav_overlay.cpp, tests/test_cpu_tracer.cpp.

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rt {

// Decode one UTF-8 codepoint from `s` starting at `pos` and advance `pos`.
// Invalid lead/continuation bytes return U+FFFD and advance by 1 byte.
[[nodiscard]] uint32_t decode_utf8(std::string_view s, size_t& pos) noexcept;

// True if `s` contains any multi-byte UTF-8 sequence (byte >= 0x80).
[[nodiscard]] inline bool has_non_ascii_utf8(std::string_view s) noexcept {
    for (const char ch : s) {
        if (static_cast<uint8_t>(ch) >= 0x80u) return true;
    }
    return false;
}

// Why: Bounds-safe span target + named style prevent raw pointer overflow and RGBA channel swaps.
// Used by: TtfFont::blit_text_rgba, src/ui/nav_overlay.cpp, tests/test_cpu_tracer.cpp.
struct TtfBlitTarget {
    std::span<uint8_t> rgba;
    int width = 0;
    int height = 0;
};

struct TtfBlitStyle {
    float x = 0.0f;
    float baseline_y = 0.0f;
    float pixel_height = 16.0f;
    uint8_t r = 255u;
    uint8_t g = 255u;
    uint8_t b = 255u;
    uint8_t a = 255u;
};

class TtfFont {
public:
    TtfFont() = default;
    TtfFont(const TtfFont&) = delete;
    TtfFont& operator=(const TtfFont&) = delete;
    TtfFont(TtfFont&&) = default;
    TtfFont& operator=(TtfFont&&) = default;

    struct GlyphBitmap {
        int w = 0;
        int h = 0;
        int bearing_x = 0; // pixels from pen_x to left edge of bitmap
        int bearing_y = 0; // pixels above baseline to top edge of bitmap
        float advance = 0.0f;
        std::vector<uint8_t> alpha; // row-major top-down, size w*h
    };

    bool load_from_ttf(std::span<const uint8_t> ttf_bytes);
    bool load_embedded_cjk();

    // Shared lazily-initialized embedded CJK + ASCII subset font (never compiled into Wasm).
    [[nodiscard]] static const TtfFont& shared_cjk();

    [[nodiscard]] bool loaded() const noexcept { return loaded_; }
    [[nodiscard]] uint16_t upem() const noexcept { return upem_; }
    [[nodiscard]] int ascent() const noexcept { return ascent_; }
    [[nodiscard]] int descent() const noexcept { return descent_; }

    [[nodiscard]] uint16_t lookup_glyph(uint32_t codepoint) const noexcept;
    [[nodiscard]] float glyph_advance(uint32_t codepoint, float pixel_height) const noexcept;
    bool rasterize_glyph(uint32_t codepoint, float pixel_height, GlyphBitmap& out) const;

    [[nodiscard]] float measure_text_width(std::string_view utf8, float pixel_height) const noexcept;
    [[nodiscard]] std::string truncate_utf8_width(std::string_view utf8, float pixel_height, float max_px) const;

    void blit_text_rgba(const TtfBlitTarget& target,
                        std::string_view utf8,
                        const TtfBlitStyle& style) const;

private:
    struct ContourPt {
        float x = 0.0f;
        float y = 0.0f;
        bool on_curve = true;
    };

    struct Edge {
        float x0, y0, x1, y1;
    };

    [[nodiscard]] bool extract_glyph_contours(uint16_t gid,
                                              std::vector<std::vector<ContourPt>>& out,
                                              int depth) const;
    [[nodiscard]] bool extract_simple_glyph(uint16_t gid,
                                            std::vector<std::vector<ContourPt>>& out) const;

    bool loaded_ = false;
    std::vector<uint8_t> data_;
    uint16_t upem_ = 256u;
    int16_t ascent_ = 200;
    int16_t descent_ = -56;
    uint16_t num_glyphs_ = 0u;
    uint16_t num_hmetrics_ = 0u;
    int16_t loc_format_ = 1;
    uint32_t hmtx_off_ = 0u;
    uint32_t loca_off_ = 0u;
    uint32_t glyf_off_ = 0u;
    std::unordered_map<uint32_t, uint16_t> cmap_;
};

} // namespace rt
