#include "io/scene_loader.h"
#include "math/color.h"
#include "math/math.h"
#include "render_egl.h"
#include "scene/scene.h"
#include "tracer/tracer.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

enum class BackendPref { Auto, Gpu, Cpu };

bool write_ppm_rgb(const std::filesystem::path& out_path,
                   int width,
                   int height,
                   std::span<const rt::Vec3> accum,
                   float exposure) {
    FILE* fp = std::fopen(out_path.string().c_str(), "wb");
    if (!fp) {
        std::fprintf(stderr, "[render_cli] Failed to open %s\n", out_path.string().c_str());
        return false;
    }

    std::fprintf(fp, "P6\n%d %d\n255\n", width, height);
    std::vector<uint8_t> row_bytes(static_cast<size_t>(width) * 3u);
    for (int py = height - 1; py >= 0; --py) {
        for (int px = 0; px < width; ++px) {
            const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px);
            const rt::Vec3& c = accum[idx];
            row_bytes[static_cast<size_t>(px) * 3u + 0u] = rt::linear_to_srgb_byte(c.x, exposure);
            row_bytes[static_cast<size_t>(px) * 3u + 1u] = rt::linear_to_srgb_byte(c.y, exposure);
            row_bytes[static_cast<size_t>(px) * 3u + 2u] = rt::linear_to_srgb_byte(c.z, exposure);
        }
        if (std::fwrite(row_bytes.data(), 1u, row_bytes.size(), fp) != row_bytes.size()) {
            std::fclose(fp);
            std::fprintf(stderr, "[render_cli] Write failed for %s\n", out_path.string().c_str());
            return false;
        }
    }

    std::fclose(fp);
    return true;
}

[[nodiscard]] std::vector<rt::Vec3> render_scene_cpu(
    const rt::Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    unsigned int& out_threads) {
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const rt::GpuCamera cam = scene.camera.compute_gpu_camera(aspect);
    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<rt::Vec3> accum(pixel_count, rt::Vec3{0.0f, 0.0f, 0.0f});

    std::atomic<int> next_row{0};
    std::atomic<int> rows_done{0};
    std::atomic<long long> last_report_ms{0};
    const auto t_start = std::chrono::steady_clock::now();
    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads == 0u) num_threads = 4u;
    num_threads = std::min(num_threads, static_cast<unsigned int>(std::max(height, 1)));
    out_threads = num_threads;

    const auto worker = [&]() {
        while (true) {
            const int py = next_row.fetch_add(1, std::memory_order_relaxed);
            if (py >= height) break;
            for (int px = 0; px < width; ++px) {
                rt::Vec3 sum{0.0f, 0.0f, 0.0f};
                for (int s = 0; s < spp; ++s) {
                    sum += rt::cpu_trace_sample(scene, cam, px, py, width, height, s, max_bounces);
                }
                accum[static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)] =
                    sum / static_cast<float>(spp);
            }
            const int done = rows_done.fetch_add(1, std::memory_order_relaxed) + 1;
            const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - t_start)
                                    .count();
            long long prev = last_report_ms.load(std::memory_order_relaxed);
            if ((now_ms - prev >= 1500 && last_report_ms.compare_exchange_strong(prev, now_ms)) ||
                done == height) {
                const double elapsed = static_cast<double>(now_ms) / 1000.0;
                const double pct = 100.0 * static_cast<double>(done) / static_cast<double>(std::max(height, 1));
                const double eta = (done > 0) ? elapsed * static_cast<double>(height - done) / static_cast<double>(done) : 0.0;
                std::printf("[progress] stage=render_cpu done=%d total=%d pct=%.1f elapsed_s=%.1f eta_s=%.1f label=CPU %d/%d rows\n",
                            done, height, pct, elapsed, eta, done, height);
                std::fflush(stdout);
            }
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(num_threads);
    for (unsigned int i = 0; i < num_threads; ++i) threads.emplace_back(worker);
    for (auto& t : threads) t.join();
    return accum;
}

} // namespace

int main(int argc, char** argv) {
    std::string_view scene_arg = "all";
    std::string file_arg;
    std::string out_name_arg;
    std::string cam_arg;
    BackendPref backend_pref = BackendPref::Auto;
    int width = 800;
    int height = 450;
    int spp = 512;
    int max_bounces = 8;
    int ground_res = 2048;
    float exposure = 1.0f;
    std::string sun_arg;
    std::optional<float> sky_override;
    std::optional<float> haze_override;
    std::optional<float> sun_direct_override;
    bool gpu_info_only = false;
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

        if (arg == "--scene") scene_arg = next_val();
        else if (arg == "--file") file_arg = next_val();
        else if (arg == "--out-name") out_name_arg = next_val();
        else if (arg == "--cam") cam_arg = next_val();
        else if (arg == "--backend") {
            const std::string_view b(next_val());
            if (b == "auto") backend_pref = BackendPref::Auto;
            else if (b == "gpu") backend_pref = BackendPref::Gpu;
            else if (b == "cpu") backend_pref = BackendPref::Cpu;
            else {
                std::fprintf(stderr, "[render_cli] Unknown backend: %.*s\n",
                             static_cast<int>(b.size()), b.data());
                return 2;
            }
        }
        else if (arg == "--width") width = std::atoi(next_val());
        else if (arg == "--height") height = std::atoi(next_val());
        else if (arg == "--spp") spp = std::atoi(next_val());
        else if (arg == "--bounces") max_bounces = std::atoi(next_val());
        else if (arg == "--ground-res") ground_res = std::atoi(next_val());
        else if (arg == "--exposure") exposure = static_cast<float>(std::atof(next_val()));
        else if (arg == "--sun") sun_arg = next_val();
        else if (arg == "--sky") sky_override = static_cast<float>(std::atof(next_val()));
        else if (arg == "--haze") haze_override = static_cast<float>(std::atof(next_val()));
        else if (arg == "--sun-direct") sun_direct_override = static_cast<float>(std::atof(next_val()));
        else if (arg == "--gpu-info") gpu_info_only = true;
        else if (arg == "--out-dir") out_dir = next_val();
        else {
            std::fprintf(stderr,
                         "Usage: render_cli [--scene <id|all> | --file <path.obj|path.scene>] "
                         "[--backend <auto|gpu|cpu>] [--width W] [--height H] [--spp N] "
                         "[--bounces B] [--ground-res N] [--exposure E] [--cam tx,ty,tz,yaw,pitch,dist,fov] "
                         "[--sun x,y,z] [--sky S] [--haze H] [--sun-direct D] "
                         "[--out-name NAME] [--out-dir DIR] [--gpu-info]\n");
            return 2;
        }
    }

    if (gpu_info_only) {
        rt::cli::HeadlessEglContext egl;
        const bool egl_compiled = rt::cli::egl_compiled_in();
        const bool gpu_ok = egl_compiled ? egl.init(false) : false;
        std::string esc_renderer;
        for (char c : egl.renderer()) {
            if (c == '\\' || c == '"') {
                esc_renderer.push_back('\\');
                esc_renderer.push_back(c);
            } else if (static_cast<unsigned char>(c) >= 0x20u) {
                esc_renderer.push_back(c);
            }
        }
        std::printf("{\"egl_compiled\":%s,\"gpu_available\":%s,\"has_compute\":%s,\"renderer\":\"%s\"}\n",
                    egl_compiled ? "true" : "false",
                    gpu_ok ? "true" : "false",
                    egl.has_compute() ? "true" : "false",
                    esc_renderer.c_str());
        return 0;
    }

    if (width <= 0 || height <= 0 || spp <= 0 || max_bounces <= 0) {
        std::fprintf(stderr, "[render_cli] Invalid numeric parameters.\n");
        return 2;
    }

    if constexpr (!rt::cli::egl_compiled_in()) {
        if (backend_pref == BackendPref::Gpu) {
            std::fprintf(stderr, "[render_cli] ERROR: built without EGL support (-DRT_USE_EGL).\n");
            return 1;
        }
    }

    rt::cli::HeadlessEglContext egl;
    bool use_gpu = false;
    if (backend_pref != BackendPref::Cpu && rt::cli::egl_compiled_in()) {
        use_gpu = egl.init(backend_pref == BackendPref::Gpu);
        if (!use_gpu && backend_pref == BackendPref::Gpu) {
            std::fprintf(stderr, "[render_cli] ERROR: --backend gpu requested, but no EGL OpenGL context available.\n");
            return 1;
        }
    }

    std::filesystem::create_directories(out_dir);

    auto render_one = [&](const std::string& id, const rt::Scene& scene) -> bool {
        const std::filesystem::path out_path = std::filesystem::path(out_dir) / (id + ".ppm");
        const auto t0 = std::chrono::steady_clock::now();

        std::optional<std::vector<rt::Vec3>> gpu_pixels;
        std::string gpu_label;
        if (use_gpu) {
            gpu_pixels = rt::cli::render_scene_gpu(egl, scene, width, height, spp, max_bounces, gpu_label);
            if (!gpu_pixels && backend_pref == BackendPref::Gpu) return false;
        }

        if (gpu_pixels) {
            const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!write_ppm_rgb(out_path, width, height, *gpu_pixels, exposure)) return false;
            std::printf("[render_cli] GPU (%s | %s): wrote %s (%dx%d, %d spp, %d bounces, %zu tri) in %.2fs\n",
                        gpu_label.c_str(), egl.renderer().c_str(), out_path.string().c_str(),
                        width, height, spp, max_bounces, scene.triangles.size(), sec);
        } else {
            unsigned int nthreads = 0u;
            const auto cpu_pixels = render_scene_cpu(scene, width, height, spp, max_bounces, nthreads);
            const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!write_ppm_rgb(out_path, width, height, cpu_pixels, exposure)) return false;
            std::printf("[render_cli] CPU (%u threads): wrote %s (%dx%d, %d spp, %d bounces, %zu tri) in %.2fs\n",
                        nthreads, out_path.string().c_str(), width, height, spp, max_bounces,
                        scene.triangles.size(), sec);
        }
        return true;
    };

    auto apply_scene_overrides = [&](rt::Scene& scene) -> bool {
        if (!cam_arg.empty()) {
            float tx = 0, ty = 0, tz = 0, yaw = 0, pitch = 0, dist = 0, fov = 45;
            if (std::sscanf(cam_arg.c_str(), "%f,%f,%f,%f,%f,%f,%f",
                            &tx, &ty, &tz, &yaw, &pitch, &dist, &fov) != 7) {
                std::fprintf(stderr, "[render_cli] ERROR: --cam expects tx,ty,tz,yaw,pitch,dist,fov\n");
                return false;
            }
            scene.camera.target = {tx, ty, tz};
            scene.camera.yaw = yaw;
            scene.camera.pitch = pitch;
            scene.camera.distance = dist;
            scene.camera.fov_deg = fov;
        }
        if (!sun_arg.empty()) {
            float sx = 0, sy = 0, sz = 0;
            if (std::sscanf(sun_arg.c_str(), "%f,%f,%f", &sx, &sy, &sz) != 3) {
                std::fprintf(stderr, "[render_cli] ERROR: --sun expects x,y,z\n");
                return false;
            }
            const rt::Vec3 s{sx, sy, sz};
            if (rt::length_sq(s) > 1e-8f) scene.sun_dir = rt::normalize(s);
        }
        if (sky_override) scene.sky_intensity = std::max(0.0f, *sky_override);
        if (haze_override) scene.haze_density = std::max(0.0f, *haze_override);
        if (sun_direct_override) scene.sun_direct = std::max(0.0f, *sun_direct_override);
        return true;
    };

    if (!file_arg.empty()) {
        std::string err;
        auto scene = rt::load_scene_from_file(file_arg, &err, ground_res);
        if (!scene) {
            std::fprintf(stderr, "[render_cli] ERROR: %s\n", err.c_str());
            return 1;
        }
        if (!apply_scene_overrides(*scene)) return 2;
        const std::string stem = out_name_arg.empty()
                                     ? std::filesystem::path(file_arg).stem().string()
                                     : out_name_arg;
        return render_one(stem, *scene) ? 0 : 1;
    }

    const auto presets = rt::get_scene_presets();
    bool rendered_any = false;
    for (const auto& preset : presets) {
        if (scene_arg != "all" && scene_arg != preset.id) continue;
        rendered_any = true;
        rt::Scene sc = preset.build();
        if (!apply_scene_overrides(sc)) return 2;
        const std::string stem = (!out_name_arg.empty() && scene_arg != "all")
                                     ? out_name_arg
                                     : std::string(preset.id);
        if (!render_one(stem, sc)) return 1;
    }
    if (!rendered_any) {
        std::fprintf(stderr, "[render_cli] Unknown scene id: %.*s\n",
                     static_cast<int>(scene_arg.size()), scene_arg.data());
        return 1;
    }
    return 0;
}
