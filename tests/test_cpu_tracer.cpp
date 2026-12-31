#include "math/math.h"
#include "scene/scene.h"
#include "tracer/tracer.h"
#include "ui/font8x8.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <span>
#include <type_traits>

static void require(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        std::exit(1);
    }
}

int main() {
    using namespace rt;

    // 1. Compile-time layout, math, and constexpr font atlas verification
    static_assert(std::is_trivially_copyable_v<GpuSphere>);
    static_assert(std::is_standard_layout_v<GpuSphere>);
    static_assert(sizeof(GpuSphere) == 48, "GpuSphere must be 48 bytes");
    static_assert(alignof(GpuSphere) == 16);

    static_assert(std::is_trivially_copyable_v<GpuCamera>);
    static_assert(std::is_standard_layout_v<GpuCamera>);
    static_assert(sizeof(GpuCamera) == 64, "GpuCamera must be 64 bytes");
    static_assert(alignof(GpuCamera) == 16);

    static_assert(clampf(-2.0f, 0.0f, 1.0f) == 0.0f);
    static_assert(clampf(2.0f, 0.0f, 1.0f) == 1.0f);
    static_assert(dot(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == 0.0f);
    static_assert(cross(Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}) == Vec3{1.0f, 0.0f, 0.0f});
    static_assert(reflect(Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 1.0f, 0.0f});
    static_assert(pcg_hash(42u) != pcg_hash(43u));

    static constexpr auto kAtlas = build_font_atlas();
    static_assert(kAtlas[static_cast<size_t>((kFontAtlasSize - 1) * kFontAtlasSize + (kFontAtlasSize - 1))] == 255u);
    static_assert(kAtlas[0] == 0u);

    // 2. Build default scene and trace 2 full frames at 64x36
    const Scene scene = create_default_scene();
    require(!scene.spheres.empty(), "default scene has spheres");

    constexpr int kW = 64;
    constexpr int kH = 36;
    CpuTracer tracer;
    tracer.resize(kW, kH);
    tracer.trace_full_frame(scene, 6);
    tracer.trace_full_frame(scene, 6);
    require(tracer.frame_index() == 2, "frame_index increments after 2 full frames");

    // 3. Verify all pixels are finite and have non-trivial luminance variance
    const std::span<const float> px = tracer.pixels();
    constexpr size_t kCount = static_cast<size_t>(kW) * static_cast<size_t>(kH);
    require(px.size() == kCount * 4u, "pixel span size matches width * height * 4");

    double sum = 0.0;
    double sum_sq = 0.0;
    for (size_t i = 0; i < kCount; ++i) {
        const float r = px[i * 4u + 0u];
        const float g = px[i * 4u + 1u];
        const float b = px[i * 4u + 2u];
        const float a = px[i * 4u + 3u];
        require(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(a),
                "all output pixels are finite (no NaN/Inf)");
        const double lum = 0.2126 * static_cast<double>(r) +
                           0.7152 * static_cast<double>(g) +
                           0.0722 * static_cast<double>(b);
        sum += lum;
        sum_sq += lum * lum;
    }
    const double mean = sum / static_cast<double>(kCount);
    const double variance = (sum_sq / static_cast<double>(kCount)) - (mean * mean);
    std::printf("[test] Rendered %dx%d x2 frames: mean_lum=%.4f variance=%.4f\n", kW, kH, mean, variance);
    require(variance > 0.001, "rendered image has non-trivial brightness variance");

    // 4. Inspect center pixel (32, 18)
    const auto res = tracer.inspect_pixel(scene, 32, 18, 6, true);
    require(res.has_value(), "inspect_pixel returns a result");
    require(res->hit, "center pixel hits a sphere");
    const float nlen = length(res->normal);
    require(std::fabs(nlen - 1.0f) < 0.01f, "hit normal is unit length");
    require(is_finite_vec3(res->color), "inspected color is finite");

    std::printf("ALL TESTS PASSED\n");
    return 0;
}
