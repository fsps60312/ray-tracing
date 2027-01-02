#include "io/scene_loader.h"
#include "io/world_tile.h"
#include "math/color.h"
#include "math/math.h"
#include "render_egl.h"
#include "scene/camera_script.h"
#include "scene/scene.h"
#include "tracer/tracer.h"
#include "ui/nav_overlay.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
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

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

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

bool atomic_replace_file(const std::filesystem::path& tmp_path,
                         const std::filesystem::path& dst_path) {
    std::error_code ec;
#ifdef _WIN32
    for (int attempt = 0; attempt < 5; ++attempt) {
        if (MoveFileExW(tmp_path.c_str(), dst_path.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::filesystem::remove(tmp_path, ec);
    return false;
#else
    std::filesystem::rename(tmp_path, dst_path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        return false;
    }
    return true;
#endif
}

bool write_ppm_rgb_atomic(const std::filesystem::path& out_path,
                          int width,
                          int height,
                          std::span<const rt::Vec3> accum,
                          float exposure) {
    std::error_code ec;
    if (out_path.has_parent_path()) {
        std::filesystem::create_directories(out_path.parent_path(), ec);
    }
    const std::filesystem::path tmp_path = out_path.string() + ".tmp";
    if (!write_ppm_rgb(tmp_path, width, height, accum, exposure)) return false;
    return atomic_replace_file(tmp_path, out_path);
}

void write_live_meta_atomic(const std::filesystem::path& ppm_path,
                            const std::string& scene_id,
                            int width,
                            int height,
                            int done_spp,
                            int total_spp,
                            double elapsed_s,
                            const std::string& backend,
                            bool active,
                            std::string_view unit = "SPP") {
    const std::filesystem::path meta_path = ppm_path.string() + ".json";
    const std::filesystem::path tmp_path = meta_path.string() + ".tmp";
    const double pct = (total_spp > 0) ? (100.0 * static_cast<double>(done_spp) / static_cast<double>(total_spp)) : 0.0;
    const double eta_s = (done_spp > 0 && active && done_spp < total_spp)
                             ? elapsed_s * static_cast<double>(total_spp - done_spp) / static_cast<double>(done_spp)
                             : 0.0;
    FILE* fp = std::fopen(tmp_path.string().c_str(), "wb");
    if (!fp) return;
    std::fprintf(fp,
                 "{\"scene\":\"%s\",\"width\":%d,\"height\":%d,\"done\":%d,\"total\":%d,"
                 "\"pct\":%.1f,\"elapsed_s\":%.2f,\"eta_s\":%.2f,\"backend\":\"%s\",\"unit\":\"%.*s\",\"active\":%s}\n",
                 scene_id.c_str(), width, height, done_spp, total_spp,
                 pct, elapsed_s, eta_s, backend.c_str(),
                 static_cast<int>(unit.size()), unit.data(), active ? "true" : "false");
    std::fclose(fp);
    (void)atomic_replace_file(tmp_path, meta_path);
}

[[nodiscard]] std::vector<rt::Vec3> render_scene_cpu(
    const rt::Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    unsigned int& out_threads,
    const rt::cli::PreviewCallback& on_preview = {},
    double preview_interval_s = 1.5) {
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const rt::GpuCamera cam = scene.camera.compute_gpu_camera(aspect);
    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<rt::Vec3> accum(pixel_count, rt::Vec3{0.0f, 0.0f, 0.0f});

    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads == 0u) num_threads = 4u;
    num_threads = std::min(num_threads, static_cast<unsigned int>(std::max(height, 1)));
    out_threads = num_threads;
    const auto t_start = std::chrono::steady_clock::now();
    auto last_report = t_start;
    auto last_preview = t_start;

    constexpr int kTileSize = 16;
    const int tiles_x = (width + kTileSize - 1) / kTileSize;
    const int tiles_y = (height + kTileSize - 1) / kTileSize;
    const int total_tiles = tiles_x * tiles_y;

    if (on_preview) {
        // Sample-major progressive passes with 16x16 tiled work-stealing for cache locality.
        const double safe_interval = std::max(0.3, preview_interval_s);
        std::vector<rt::Vec3> preview_buf(pixel_count);
        for (int s = 0; s < spp; ++s) {
            std::atomic<int> next_tile{0};
            const auto worker = [&]() {
                while (true) {
                    const int tid = next_tile.fetch_add(1, std::memory_order_relaxed);
                    if (tid >= total_tiles) break;
                    const int tx = tid % tiles_x;
                    const int ty = tid / tiles_x;
                    const int x0 = tx * kTileSize;
                    const int y0 = ty * kTileSize;
                    const int x1 = std::min(x0 + kTileSize, width);
                    const int y1 = std::min(y0 + kTileSize, height);
                    for (int py = y0; py < y1; ++py) {
                        const size_t row_off = static_cast<size_t>(py) * static_cast<size_t>(width);
                        for (int px = x0; px < x1; ++px) {
                            accum[row_off + static_cast<size_t>(px)] +=
                                rt::cpu_trace_sample(scene, cam, px, py, width, height, s, max_bounces);
                        }
                    }
                }
            };
            std::vector<std::thread> threads;
            threads.reserve(num_threads);
            for (unsigned int i = 0; i < num_threads; ++i) threads.emplace_back(worker);
            for (auto& t : threads) t.join();

            const int completed = s + 1;
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration<double>(now - last_report).count() >= 1.5 || completed == spp) {
                const double elapsed = std::chrono::duration<double>(now - t_start).count();
                const double pct = 100.0 * static_cast<double>(completed) / static_cast<double>(spp);
                const double eta = (completed > 0) ? elapsed * static_cast<double>(spp - completed) / static_cast<double>(completed) : 0.0;
                std::printf("[progress] stage=render_cpu done=%d total=%d pct=%.1f elapsed_s=%.1f eta_s=%.1f label=CPU %d/%d spp\n",
                            completed, spp, pct, elapsed, eta, completed, spp);
                std::fflush(stdout);
                last_report = now;
            }
            if (completed < spp && std::chrono::duration<double>(now - last_preview).count() >= safe_interval) {
                const float inv = 1.0f / static_cast<float>(completed);
                for (size_t i = 0; i < pixel_count; ++i) preview_buf[i] = accum[i] * inv;
                on_preview(completed, spp, preview_buf);
                last_preview = now;
            }
        }
        const float inv_spp = 1.0f / static_cast<float>(spp);
        for (size_t i = 0; i < pixel_count; ++i) accum[i] *= inv_spp;
        return accum;
    }

    std::atomic<int> next_tile{0};
    std::atomic<int> tiles_done{0};
    std::atomic<long long> last_report_ms{0};
    const float inv_spp = 1.0f / static_cast<float>(spp);
    const auto worker = [&]() {
        while (true) {
            const int tid = next_tile.fetch_add(1, std::memory_order_relaxed);
            if (tid >= total_tiles) break;
            const int tx = tid % tiles_x;
            const int ty = tid / tiles_x;
            const int x0 = tx * kTileSize;
            const int y0 = ty * kTileSize;
            const int x1 = std::min(x0 + kTileSize, width);
            const int y1 = std::min(y0 + kTileSize, height);
            for (int py = y0; py < y1; ++py) {
                const size_t row_off = static_cast<size_t>(py) * static_cast<size_t>(width);
                for (int px = x0; px < x1; ++px) {
                    rt::Vec3 sum{0.0f, 0.0f, 0.0f};
                    for (int s = 0; s < spp; ++s) {
                        sum += rt::cpu_trace_sample(scene, cam, px, py, width, height, s, max_bounces);
                    }
                    accum[row_off + static_cast<size_t>(px)] = sum * inv_spp;
                }
            }
            const int done = tiles_done.fetch_add(1, std::memory_order_relaxed) + 1;
            const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                    std::chrono::steady_clock::now() - t_start)
                                    .count();
            long long prev = last_report_ms.load(std::memory_order_relaxed);
            if ((now_ms - prev >= 1500 && last_report_ms.compare_exchange_strong(prev, now_ms)) ||
                done == total_tiles) {
                const double elapsed = static_cast<double>(now_ms) / 1000.0;
                const double pct = 100.0 * static_cast<double>(done) / static_cast<double>(std::max(total_tiles, 1));
                const double eta = (done > 0) ? elapsed * static_cast<double>(total_tiles - done) / static_cast<double>(done) : 0.0;
                std::printf("[progress] stage=render_cpu done=%d total=%d pct=%.1f elapsed_s=%.1f eta_s=%.1f label=CPU %d/%d tiles\n",
                            done, total_tiles, pct, elapsed, eta, done, total_tiles);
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
    bool scene_explicit = false;
    std::string file_arg;
    std::string script_arg;
    std::string out_name_arg;
    std::string cam_arg;
    std::string frame_prefix = "frame_";
    BackendPref backend_pref = BackendPref::Auto;
    int width = 800;
    bool width_explicit = false;
    int height = 450;
    bool height_explicit = false;
    int spp = 512;
    bool spp_explicit = false;
    int sparse_rays = 0;
    int max_bounces = 8;
    bool bounces_explicit = false;
    int ground_res = 2048;
    bool ground_res_explicit = false;
    int tri_budget = 1850000;
    bool tri_budget_explicit = false;
    float fps_override = 0.0f;
    int start_frame = 0;
    int end_frame = -1;
    float exposure = 1.0f;
    bool exposure_explicit = false;
    std::string sun_arg;
    std::optional<float> sky_override;
    std::optional<float> haze_override;
    std::optional<float> sun_direct_override;
    std::string live_ppm_arg;
    double live_interval_s = 1.5;
    bool gpu_info_only = false;
    std::string out_dir = "render/current-images";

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

        if (arg == "--scene") { scene_arg = next_val(); scene_explicit = true; }
        else if (arg == "--file") file_arg = next_val();
        else if (arg == "--script") script_arg = next_val();
        else if (arg == "--fps") fps_override = static_cast<float>(std::atof(next_val()));
        else if (arg == "--start-frame") start_frame = std::max(0, std::atoi(next_val()));
        else if (arg == "--end-frame") end_frame = std::atoi(next_val());
        else if (arg == "--frame-prefix") frame_prefix = next_val();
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
        else if (arg == "--width") { width = std::atoi(next_val()); width_explicit = true; }
        else if (arg == "--height") { height = std::atoi(next_val()); height_explicit = true; }
        else if (arg == "--spp") { spp = std::atoi(next_val()); spp_explicit = true; }
        else if (arg == "--sparse-rays") { sparse_rays = std::max(0, std::atoi(next_val())); }
        else if (arg == "--bounces") { max_bounces = std::atoi(next_val()); bounces_explicit = true; }
        else if (arg == "--ground-res") { ground_res = std::atoi(next_val()); ground_res_explicit = true; }
        else if (arg == "--tri-budget") { tri_budget = std::max(2000, std::atoi(next_val())); tri_budget_explicit = true; }
        else if (arg == "--exposure") { exposure = static_cast<float>(std::atof(next_val())); exposure_explicit = true; }
        else if (arg == "--sun") sun_arg = next_val();
        else if (arg == "--sky") sky_override = static_cast<float>(std::atof(next_val()));
        else if (arg == "--haze") haze_override = static_cast<float>(std::atof(next_val()));
        else if (arg == "--sun-direct") sun_direct_override = static_cast<float>(std::atof(next_val()));
        else if (arg == "--live-ppm") live_ppm_arg = next_val();
        else if (arg == "--live-interval") live_interval_s = std::max(0.3, std::atof(next_val()));
        else if (arg == "--gpu-info") gpu_info_only = true;
        else if (arg == "--out-dir") out_dir = next_val();
        else {
            std::fprintf(stderr,
                         "Usage: render_cli [--scene <id|all> | --file <path> | --script <script.json>] "
                         "[--backend <auto|gpu|cpu>] [--width W] [--height H] [--spp N] "
                         "[--bounces B] [--ground-res N] [--tri-budget N] [--exposure E] [--fps F] "
                         "[--start-frame N] [--end-frame N] [--frame-prefix STR] "
                         "[--cam tx,ty,tz,yaw,pitch,dist,fov] [--sun x,y,z] [--sky S] [--haze H] [--sun-direct D] "
                         "[--live-ppm PATH] [--live-interval SEC] [--out-name NAME] [--out-dir DIR] [--gpu-info]\n");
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

    auto render_one = [&](const std::string& id, const rt::Scene& scene,
                          double load_s, double lod_s, double detail_s) -> bool {
        const std::filesystem::path out_path = std::filesystem::path(out_dir) / (id + ".ppm");
        const std::filesystem::path live_path(live_ppm_arg);
        const bool use_live = !live_ppm_arg.empty();
        const auto t0 = std::chrono::steady_clock::now();

        auto make_preview_cb = [&](const std::string& backend_name) -> rt::cli::PreviewCallback {
            if (!use_live) return {};
            return [&, backend_name](int done_spp, int total_spp, std::span<const rt::Vec3> linear_rgb) {
                if (write_ppm_rgb_atomic(live_path, width, height, linear_rgb, exposure)) {
                    const double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    write_live_meta_atomic(live_path, id, width, height, done_spp, total_spp, el, backend_name, true);
                }
            };
        };

        std::optional<std::vector<rt::Vec3>> gpu_pixels;
        std::string gpu_label;
        if (sparse_rays > 0) {
            rt::CpuTracer ct;
            ct.resize(width, height);
            ct.trace_sparse_frame(scene, max_bounces, sparse_rays, true);
            const auto t_render_end = std::chrono::steady_clock::now();
            const double r_s = std::chrono::duration<double>(t_render_end - t0).count();
            const auto px_f = ct.pixels();
            const size_t pc = static_cast<size_t>(width) * static_cast<size_t>(height);
            std::vector<rt::Vec3> lin(pc);
            for (size_t i = 0u; i < pc; ++i) {
                lin[i] = rt::Vec3{px_f[i * 4u + 0u], px_f[i * 4u + 1u], px_f[i * 4u + 2u]};
            }
            if (!write_ppm_rgb(out_path, width, height, lin, exposure)) return false;
            const double i_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_render_end).count();
            const double pct_cov = 100.0 * static_cast<double>(ct.known_pixel_count()) / static_cast<double>(pc);
            std::printf("[render_cli] Sparse CPU (%d rays, %d known = %.1f%%): wrote %s (%dx%d, %d bounces) in %.2fs (io=%.2fs)\n",
                        sparse_rays, ct.known_pixel_count(), pct_cov, out_path.string().c_str(),
                        width, height, max_bounces, r_s, i_s);
            std::fflush(stdout);
            return true;
        }
        if (use_gpu) {
            const std::string bname = egl.has_compute() ? "GPU Compute" : "GPU FBO";
            gpu_pixels = rt::cli::render_scene_gpu(
                egl, scene, width, height, spp, max_bounces, gpu_label,
                make_preview_cb(bname), live_interval_s);
            if (!gpu_pixels && backend_pref == BackendPref::Gpu) return false;
        }

        double render_s = 0.0;
        double io_s = 0.0;
        if (gpu_pixels) {
            const auto t_render_end = std::chrono::steady_clock::now();
            render_s = std::chrono::duration<double>(t_render_end - t0).count();
            if (!write_ppm_rgb(out_path, width, height, *gpu_pixels, exposure)) return false;
            if (use_live && write_ppm_rgb_atomic(live_path, width, height, *gpu_pixels, exposure)) {
                write_live_meta_atomic(live_path, id, width, height, spp, spp, render_s, gpu_label, false);
            }
            io_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_render_end).count();
            std::printf("[render_cli] GPU (%s | %s): wrote %s (%dx%d, %d spp, %d bounces, %zu tri) in %.2fs\n",
                        gpu_label.c_str(), egl.renderer().c_str(), out_path.string().c_str(),
                        width, height, spp, max_bounces, scene.triangles.size(), render_s + io_s);
        } else {
            unsigned int nthreads = 0u;
            const auto cpu_pixels = render_scene_cpu(
                scene, width, height, spp, max_bounces, nthreads,
                make_preview_cb("CPU"), live_interval_s);
            const auto t_render_end = std::chrono::steady_clock::now();
            render_s = std::chrono::duration<double>(t_render_end - t0).count();
            if (!write_ppm_rgb(out_path, width, height, cpu_pixels, exposure)) return false;
            if (use_live && write_ppm_rgb_atomic(live_path, width, height, cpu_pixels, exposure)) {
                write_live_meta_atomic(live_path, id, width, height, spp, spp, render_s, "CPU", false);
            }
            io_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_render_end).count();
            std::printf("[render_cli] CPU (%u threads): wrote %s (%dx%d, %d spp, %d bounces, %zu tri) in %.2fs\n",
                        nthreads, out_path.string().c_str(), width, height, spp, max_bounces,
                        scene.triangles.size(), render_s + io_s);
        }
        const double ms_per_spp = (spp > 0) ? (render_s * 1000.0 / static_cast<double>(spp)) : 0.0;
        const double total_s = load_s + lod_s + detail_s + render_s + io_s;
        std::printf("[timing] render_cli(%s): load=%.2fs lod=%.2fs detail=%.2fs render=%.2fs (%.1f ms/spp) io=%.2fs total=%.2fs\n",
                    id.c_str(), load_s, lod_s, detail_s, render_s, ms_per_spp, io_s, total_s);
        if (gpu_pixels && ms_per_spp > 350.0) {
            std::printf("[timing][SLOW] render_cli(%s): GPU %.1f ms/spp exceeds 350 ms/spp threshold — inspect BLAS/TLAS overlap or culling!\n",
                        id.c_str(), ms_per_spp);
        }
        if (load_s > 15.0 || lod_s > 8.0 || detail_s > 5.0) {
            std::printf("[timing][SLOW] render_cli(%s): setup stage slow (load=%.2fs lod=%.2fs detail=%.2fs)\n",
                        id.c_str(), load_s, lod_s, detail_s);
        }
        std::fflush(stdout);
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

    if (!script_arg.empty()) {
        std::string err;
        auto script = rt::load_camera_script_file(script_arg, &err);
        if (!script) {
            std::fprintf(stderr, "[render_cli] ERROR: %s\n", err.c_str());
            return 1;
        }
        const int eff_w = width_explicit ? width : script->width;
        const int eff_h = height_explicit ? height : script->height;
        const int eff_spp = spp_explicit ? spp : script->spp;
        const int eff_bounces = bounces_explicit ? max_bounces : script->bounces;
        const int eff_ground_res = ground_res_explicit ? ground_res : script->ground_res;
        const int eff_tri_budget = tri_budget_explicit ? tri_budget : script->tri_budget;
        const float eff_fps = (fps_override > 0.0f) ? fps_override : script->fps;
        if (eff_w <= 0 || eff_h <= 0 || eff_spp <= 0 || eff_bounces <= 0 || eff_fps <= 0.0f) {
            std::fprintf(stderr, "[render_cli] ERROR: invalid script render settings.\n");
            return 2;
        }

        // Resolve scene source: explicit --file > --scene > script.scene_file > fallback > preset > default
        std::string chosen_file;
        std::optional<rt::Scene> loaded_scene;
        std::string scene_label;
        const auto t_load0 = std::chrono::steady_clock::now();
        if (!file_arg.empty()) {
            chosen_file = file_arg;
        } else if (!scene_explicit) {
            if (!script->scene_file.empty() && std::filesystem::exists(script->scene_file)) {
                chosen_file = script->scene_file;
            } else if (!script->fallback_scene_file.empty() && std::filesystem::exists(script->fallback_scene_file)) {
                chosen_file = script->fallback_scene_file;
            }
        }
        if (!chosen_file.empty()) {
            std::string load_err;
            loaded_scene = rt::load_scene_from_file(chosen_file, &load_err, eff_ground_res, false);
            if (!loaded_scene) {
                std::fprintf(stderr, "[render_cli] ERROR: %s\n", load_err.c_str());
                return 1;
            }
            scene_label = chosen_file;
        } else {
            const std::string_view preset_id = scene_explicit ? scene_arg : std::string_view(script->preset);
            if (!preset_id.empty()) {
                loaded_scene = rt::create_scene_by_id(preset_id);
                scene_label = std::string(preset_id);
            }
            if (!loaded_scene) {
                const auto presets = rt::get_scene_presets();
                loaded_scene = presets[0].build();
                scene_label = std::string(presets[0].id);
            }
        }
        const double load_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_load0).count();
        rt::Scene& sc = *loaded_scene;
        sc.tri_budget = eff_tri_budget;
        const float dur = script->duration();
        const int total_frames = (dur <= 1e-5f)
                                     ? 1
                                     : std::max(1, static_cast<int>(std::lround(dur * eff_fps)));
        const int f0 = std::clamp(start_frame, 0, total_frames);
        const int f1 = (end_frame < 0) ? total_frames : std::clamp(end_frame, f0, total_frames);
        const int frame_count = f1 - f0;
        if (frame_count <= 0) {
            std::fprintf(stderr, "[render_cli] ERROR: empty frame range [%d, %d) of %d\n", f0, f1, total_frames);
            return 2;
        }
        std::printf("[render_video] script=%s scene=%s backend=%s (%s) frames=[%d,%d)/%d fps=%.2f dur=%.2fs res=%dx%d spp=%d bounces=%d load=%.2fs\n",
                    script_arg.c_str(), scene_label.c_str(),
                    use_gpu ? (egl.has_compute() ? "GL Compute" : "GL FBO") : "CPU",
                    use_gpu ? egl.renderer().c_str() : "multi-thread",
                    f0, f1, total_frames, static_cast<double>(eff_fps), static_cast<double>(dur),
                    eff_w, eff_h, eff_spp, eff_bounces, load_s);
        std::fflush(stdout);

        double lod_total_s = 0.0;
        double detail_total_s = 0.0;
        double render_total_s = 0.0;
        double io_total_s = 0.0;
        rt::RoadLabelIndex sign_roads;
        bool sign_roads_tried = false;
        rt::StreetSignCache sign_cache;
        const auto t_seq0 = std::chrono::steady_clock::now();

        for (int f = f0; f < f1; ++f) {
            const float t = (total_frames == 1)
                                ? 0.0f
                                : (script->loop
                                       ? (static_cast<float>(f) / eff_fps)
                                       : ((static_cast<float>(f) / static_cast<float>(total_frames - 1)) * dur));
            const rt::CameraSample samp = script->evaluate(t);
            float frame_exposure = exposure_explicit ? exposure : 1.0f;
            script->apply_to(sc, frame_exposure, t);
            if (exposure_explicit) frame_exposure = exposure;
            if (!apply_scene_overrides(sc)) return 2;

            bool lod_rebuilt = false;
            if (sc.blueprint) {
                const auto t_lod0 = std::chrono::steady_clock::now();
                const float move_thresh = (f == f0 || samp.is_cut) ? 0.0f : 2.0f;
                lod_rebuilt = sc.update_adaptive_lod(move_thresh);
                lod_total_s += std::chrono::duration<double>(std::chrono::steady_clock::now() - t_lod0).count();
            }
            if ((sc.sign_cantilever_blas_idx >= 0 || sc.sign_pole_blas_idx >= 0) && (f == f0 || lod_rebuilt)) {
                if (!sign_roads_tried) {
                    sign_roads_tried = true;
                    (void)sign_roads.load_default_taipei(false);
                }
                if (sign_roads.loaded()) {
                    (void)rt::update_scene_street_signs(sc, sign_roads, sign_cache);
                }
            }
            if (sc.ground_mat_index >= 0) {
                const auto t_det0 = std::chrono::steady_clock::now();
                sc.update_ground_detail(std::min(eff_ground_res, 4096));
                detail_total_s += std::chrono::duration<double>(std::chrono::steady_clock::now() - t_det0).count();
            }

            const auto t_ren0 = std::chrono::steady_clock::now();
            std::optional<std::vector<rt::Vec3>> pixels;
            std::string mode_label;
            if (use_gpu) {
                pixels = rt::cli::render_scene_gpu_session(
                    egl, sc, eff_w, eff_h, eff_spp, eff_bounces, mode_label, /*quiet_progress=*/true);
                if (!pixels && backend_pref == BackendPref::Gpu) return 1;
                if (!pixels) use_gpu = false;
            }
            if (!pixels) {
                unsigned int nthreads = 0u;
                pixels = render_scene_cpu(sc, eff_w, eff_h, eff_spp, eff_bounces, nthreads);
            }
            render_total_s += std::chrono::duration<double>(std::chrono::steady_clock::now() - t_ren0).count();

            char fname[128]{};
            std::snprintf(fname, sizeof(fname), "%s%05d.ppm", frame_prefix.c_str(), f);
            const std::filesystem::path frame_path = std::filesystem::path(out_dir) / fname;
            const auto t_io0 = std::chrono::steady_clock::now();
            if (!write_ppm_rgb(frame_path, eff_w, eff_h, *pixels, frame_exposure)) return 1;
            io_total_s += std::chrono::duration<double>(std::chrono::steady_clock::now() - t_io0).count();

            const int done = (f - f0) + 1;
            const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_seq0).count();
            if (!live_ppm_arg.empty()) {
                const std::filesystem::path live_path(live_ppm_arg);
                if (write_ppm_rgb_atomic(live_path, eff_w, eff_h, *pixels, frame_exposure)) {
                    const std::string live_label = script->name.empty() ? scene_label : script->name;
                    write_live_meta_atomic(live_path, live_label, eff_w, eff_h, done, frame_count,
                                           elapsed, use_gpu ? mode_label : "CPU", (f + 1) < f1, "frames");
                }
            }
            const double pct = 100.0 * static_cast<double>(done) / static_cast<double>(frame_count);
            const double eta = elapsed * static_cast<double>(frame_count - done) / static_cast<double>(done);
            std::printf("[progress] stage=render_video done=%d total=%d pct=%.1f elapsed_s=%.1f eta_s=%.1f label=Frame %d/%d\n",
                        done, frame_count, pct, elapsed, eta, f + 1, total_frames);
            std::fflush(stdout);
        }

        const double seq_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_seq0).count();
        const double avg_s = seq_s / static_cast<double>(frame_count);
        std::printf("[timing] stage=render_video frames=%d load_s=%.2f lod_s=%.2f detail_s=%.2f render_s=%.2f io_s=%.2f total_s=%.2f avg_frame_s=%.3f\n",
                    frame_count, load_s, lod_total_s, detail_total_s, render_total_s, io_total_s,
                    load_s + seq_s, avg_s);
        std::fflush(stdout);
        return 0;
    }

    if (!file_arg.empty()) {
        std::string err;
        const auto t_load0 = std::chrono::steady_clock::now();
        auto scene = rt::load_scene_from_file(file_arg, &err, ground_res, false);
        const double load_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_load0).count();
        if (!scene) {
            std::fprintf(stderr, "[render_cli] ERROR: %s\n", err.c_str());
            return 1;
        }
        if (!apply_scene_overrides(*scene)) return 2;
        double lod_s = 0.0;
        if (scene->blueprint) {
            const auto t_lod0 = std::chrono::steady_clock::now();
            scene->rebuild_adaptive_lod(tri_budget);
            lod_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_lod0).count();
            const auto& ls = scene->lod_stats;
            std::printf("[render_cli] Adaptive LOD: q=%.3f, tri=%zu/%d (bld L0=%zu L1=%zu L2=%zu L3=%zu cull=%zu | swp L0=%zu L1=%zu L2=%zu tex=%zu | inst=%zu/%zu)\n",
                        static_cast<double>(ls.quality_scale), ls.total_tris, ls.tri_budget,
                        ls.bld_lod0, ls.bld_lod1, ls.bld_lod2, ls.bld_lod3, ls.bld_culled,
                        ls.sweep_lod0, ls.sweep_lod1, ls.sweep_lod2, ls.sweep_tex_only,
                        ls.inst_active, ls.inst_active + ls.inst_culled);
        }
        if (scene->sign_cantilever_blas_idx >= 0 || scene->sign_pole_blas_idx >= 0) {
            rt::RoadLabelIndex sign_roads;
            rt::StreetSignCache sign_cache;
            if (sign_roads.load_default_taipei(false)) {
                (void)rt::update_scene_street_signs(*scene, sign_roads, sign_cache);
            }
        }
        if (scene->world_manifest && scene->world_tiles) {
            const auto t_lod0 = std::chrono::steady_clock::now();
            (void)scene->rebase_floating_origin();
            const auto plan = rt::plan_active_tile_window(*scene->world_manifest, scene->origin_tile, scene->camera.position());
            (void)rt::stream_world_tiles_from_disk(*scene->world_manifest, *scene->world_tiles, plan);
            const auto ws = rt::assemble_world_tiles_into_scene(*scene, *scene->world_manifest, *scene->world_tiles);
            lod_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_lod0).count();
            std::printf("[render_cli] World tiles: origin=(%d,%d) active=%zu blas_rebuilt=%zu inst=%zu tri=%zu (%.1f ms)\n",
                        scene->origin_tile.tx, scene->origin_tile.tz, ws.active_tiles, ws.blas_rebuilt,
                        ws.tlas_instances, ws.total_tris, ws.assemble_ms);
        }
        const auto t_det0 = std::chrono::steady_clock::now();
        if (scene->world_manifest && scene->world_tiles) {
            (void)rt::update_world_ground_detail(*scene, *scene->world_manifest, *scene->world_tiles,
                                                 std::min(ground_res, 2048));
        } else {
            scene->update_ground_detail(std::min(ground_res, 4096));
        }
        const double detail_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_det0).count();
        const std::string stem = out_name_arg.empty()
                                     ? std::filesystem::path(file_arg).stem().string()
                                     : out_name_arg;
        return render_one(stem, *scene, load_s, lod_s, detail_s) ? 0 : 1;
    }

    const auto presets = rt::get_scene_presets();
    bool rendered_any = false;
    for (const auto& preset : presets) {
        if (scene_arg != "all" && scene_arg != preset.id) continue;
        rendered_any = true;
        const auto t_load0 = std::chrono::steady_clock::now();
        rt::Scene sc = preset.build();
        const double load_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_load0).count();
        if (!apply_scene_overrides(sc)) return 2;
        const auto t_det0 = std::chrono::steady_clock::now();
        sc.update_ground_detail(std::min(ground_res, 4096));
        const double detail_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t_det0).count();
        const std::string stem = (!out_name_arg.empty() && scene_arg != "all")
                                     ? out_name_arg
                                     : std::string(preset.id);
        if (!render_one(stem, sc, load_s, 0.0, detail_s)) return 1;
    }
    if (!rendered_any) {
        std::fprintf(stderr, "[render_cli] Unknown scene id: %.*s\n",
                     static_cast<int>(scene_arg.size()), scene_arg.data());
        return 1;
    }
    return 0;
}
