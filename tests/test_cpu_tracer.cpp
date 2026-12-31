#include "scene/scene.h"
#include "tracer/tracer.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

static void require(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        std::exit(1);
    }
}

int main() {
    using namespace rt;

    // 1. Verify std430-compatible struct sizes
    static_assert(sizeof(GpuSphere) == 48, "GpuSphere must be 48 bytes");
    static_assert(sizeof(GpuCamera) == 64, "GpuCamera must be 64 bytes");
    require(sizeof(GpuSphere) == 48, "sizeof(GpuSphere) == 48");
    require(sizeof(GpuCamera) == 64, "sizeof(GpuCamera) == 64");

    // 2. Build default scene and trace 2 full frames at 64x36
    Scene scene = create_default_scene();
    require(!scene.spheres.empty(), "default scene has spheres");

    constexpr int kW = 64;
    constexpr int kH = 36;
    CpuTracer tracer;
    tracer.resize(kW, kH);
    tracer.trace_full_frame(scene, 6);
    tracer.trace_full_frame(scene, 6);
    require(tracer.frame_index() == 2, "frame_index increments after 2 full frames");

    // 3. Verify all pixels are finite and have non-trivial luminance variance
    const float* px = tracer.pixels();
    double sum = 0.0;
    double sum_sq = 0.0;
    const int count = kW * kH;
    for (int i = 0; i < count; ++i) {
        float r = px[i * 4 + 0];
        float g = px[i * 4 + 1];
        float b = px[i * 4 + 2];
        float a = px[i * 4 + 3];
        require(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(a),
                "all output pixels are finite (no NaN/Inf)");
        double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        sum += lum;
        sum_sq += lum * lum;
    }
    double mean = sum / count;
    double variance = (sum_sq / count) - (mean * mean);
    std::printf("[test] Rendered %dx%d x2 frames: mean_lum=%.4f variance=%.4f\n", kW, kH, mean, variance);
    require(variance > 0.001, "rendered image has non-trivial brightness variance");

    // 4. Inspect center pixel (32, 18)
    PixelInspectResult res = tracer.inspect_pixel(scene, 32, 18, 6, true);
    require(res.valid, "inspect_pixel returns valid result");
    require(res.hit, "center pixel hits a sphere");
    float nlen = length(res.normal);
    require(std::fabs(nlen - 1.0f) < 0.01f, "hit normal is unit length");
    require(is_finite_vec3(res.color), "inspected color is finite");

    std::printf("ALL TESTS PASSED\n");
    return 0;
}
