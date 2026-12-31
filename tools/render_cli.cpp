#include "math/math.h"
#include "scene/scene.h"
#include "tracer/tracer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

// Matches ACES filmic approximation in src/gfx/gfx_gl.cpp
[[nodiscard]] float aces_channel(float x) noexcept {
    constexpr float a = 2.51f;
    constexpr float b = 0.03f;
    constexpr float c = 2.43f;
    constexpr float d = 0.59f;
    constexpr float e = 0.14f;
    return rt::clampf((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

[[nodiscard]] uint8_t to_srgb_byte(float linear, float exposure) noexcept {
    const float exposed = std::max(linear, 0.0f) * exposure;
    const float mapped = aces_channel(exposed);
    const float gamma = std::pow(mapped, 1.0f / 2.2f);
    return static_cast<uint8_t>(rt::clampf(gamma * 255.0f + 0.5f, 0.0f, 255.0f));
}

bool render_preset_to_ppm(const rt::ScenePreset& preset,
                          int width,
                          int height,
                          int spp,
                          int max_bounces,
                          float exposure,
                          const std::filesystem::path& out_dir) {
    const rt::Scene scene = preset.build();
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const rt::GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<rt::Vec3> accum(pixel_count, rt::Vec3{0.0f, 0.0f, 0.0f});

    std::atomic<int> next_row{0};
    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads == 0u) num_threads = 4u;
    num_threads = std::min(num_threads, static_cast<unsigned int>(std::max(height, 1)));

    const auto worker = [&]() {
        while (true) {
            const int py = next_row.fetch_add(1, std::memory_order_relaxed);
            if (py >= height) break;
            for (int px = 0; px < width; ++px) {
                rt::Vec3 sum{0.0f, 0.0f, 0.0f};
                for (int s = 0; s < spp; ++s) {
                    sum += rt::cpu_trace_sample(scene, cam, px, py, width, height, s, max_bounces);
                }
                const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px);
                accum[idx] = sum / static_cast<float>(spp);
            }
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(num_threads);
    for (unsigned int i = 0; i < num_threads; ++i) {
        threads.emplace_back(worker);
    }
    for (auto& t : threads) {
        t.join();
    }

    std::filesystem::create_directories(out_dir);
    const std::string filename = std::string(preset.id) + ".ppm";
    const std::filesystem::path out_path = out_dir / filename;

    FILE* fp = std::fopen(out_path.string().c_str(), "wb");
    if (!fp) {
        std::fprintf(stderr, "[render_cli] Failed to open %s\n", out_path.string().c_str());
        return false;
    }

    std::fprintf(fp, "P6\n%d %d\n255\n", width, height);
    std::vector<uint8_t> row_bytes(static_cast<size_t>(width) * 3u);
    // Flip Y: CpuTracer uses GL bottom-left origin (py=0 is bottom); PPM is top-down.
    for (int py = height - 1; py >= 0; --py) {
        for (int px = 0; px < width; ++px) {
            const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px);
            const rt::Vec3& c = accum[idx];
            row_bytes[static_cast<size_t>(px) * 3u + 0u] = to_srgb_byte(c.x, exposure);
            row_bytes[static_cast<size_t>(px) * 3u + 1u] = to_srgb_byte(c.y, exposure);
            row_bytes[static_cast<size_t>(px) * 3u + 2u] = to_srgb_byte(c.z, exposure);
        }
        if (std::fwrite(row_bytes.data(), 1u, row_bytes.size(), fp) != row_bytes.size()) {
            std::fclose(fp);
            std::fprintf(stderr, "[render_cli] Write failed for %s\n", out_path.string().c_str());
            return false;
        }
    }

    std::fclose(fp);
    std::printf("[render_cli] Wrote %s (%dx%d, %d spp, %d bounces, %u threads)\n",
                out_path.string().c_str(), width, height, spp, max_bounces, num_threads);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    std::string_view scene_arg = "all";
    int width = 640;
    int height = 360;
    int spp = 48;
    int max_bounces = 6;
    float exposure = 1.0f;
    std::string out_dir = "docs/renders";

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        auto next_val = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "[render_cli] Missing value for %.*s\n",
                             static_cast<int>(arg.size()), arg.data());
                std::exit(2);
            }
            return argv[++i];
        };

        if (arg == "--scene") {
            scene_arg = next_val();
        } else if (arg == "--width") {
            width = std::atoi(next_val());
        } else if (arg == "--height") {
            height = std::atoi(next_val());
        } else if (arg == "--spp") {
            spp = std::atoi(next_val());
        } else if (arg == "--bounces") {
            max_bounces = std::atoi(next_val());
        } else if (arg == "--exposure") {
            exposure = static_cast<float>(std::atof(next_val()));
        } else if (arg == "--out-dir") {
            out_dir = next_val();
        } else {
            std::fprintf(stderr,
                         "Usage: render_cli [--scene <id|all>] [--width W] [--height H] "
                         "[--spp N] [--bounces B] [--exposure E] [--out-dir DIR]\n");
            return 2;
        }
    }

    if (width <= 0 || height <= 0 || spp <= 0 || max_bounces <= 0) {
        std::fprintf(stderr, "[render_cli] Invalid numeric parameters.\n");
        return 2;
    }

    const auto presets = rt::get_scene_presets();
    bool rendered_any = false;
    for (const auto& preset : presets) {
        if (scene_arg == "all" || scene_arg == preset.id) {
            if (!render_preset_to_ppm(preset, width, height, spp, max_bounces, exposure, out_dir)) {
                return 1;
            }
            rendered_any = true;
        }
    }

    if (!rendered_any) {
        std::fprintf(stderr, "[render_cli] Unknown scene id: %.*s\n",
                     static_cast<int>(scene_arg.size()), scene_arg.data());
        return 1;
    }
    return 0;
}
