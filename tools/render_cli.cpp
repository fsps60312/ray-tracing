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
    std::filesystem::rename(tmp_path, out_path, ec);
    if (ec) {
        std::filesystem::remove(tmp_path, ec);
        return false;
    }
    return true;
}

void write_live_meta_atomic(const std::filesystem::path& ppm_path,
                            const std::string& scene_id,
                            int width,
                            int height,
                            int done_spp,
                            int total_spp,
                            double elapsed_s,
                            const std::string& backend,
                            bool active) {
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
                 "\"pct\":%.1f,\"elapsed_s\":%.2f,\"eta_s\":%.2f,\"backend\":\"%s\",\"active\":%s}\n",
                 scene_id.c_str(), width, height, done_spp, total_spp,
                 pct, elapsed_s, eta_s, backend.c_str(), active ? "true" : "false");
    std::fclose(fp);
    std::error_code ec;
    std::filesystem::rename(tmp_path, meta_path, ec);
    if (ec) std::filesystem::remove(tmp_path, ec);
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
    std::string file_arg;
    std::string out_name_arg;
    std::string cam_arg;
    BackendPref backend_pref = BackendPref::Auto;
    int width = 800;
    int height = 450;
    int spp = 512;
    int max_bounces = 8;
    int ground_res = 2048;
    int tri_budget = 1850000;
    float exposure = 1.0f;
    std::string sun_arg;
    std::optional<float> sky_override;
    std::optional<float> haze_override;
    std::optional<float> sun_direct_override;
    std::string live_ppm_arg;
    double live_interval_s = 1.5;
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
        else if (arg == "--tri-budget") tri_budget = std::max(2000, std::atoi(next_val()));
        else if (arg == "--exposure") exposure = static_cast<float>(std::atof(next_val()));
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
                         "Usage: render_cli [--scene <id|all> | --file <path.obj|path.scene>] "
                         "[--backend <auto|gpu|cpu>] [--width W] [--height H] [--spp N] "
                         "[--bounces B] [--ground-res N] [--tri-budget N] [--exposure E] [--cam tx,ty,tz,yaw,pitch,dist,fov] "
                         "[--sun x,y,z] [--sky S] [--haze H] [--sun-direct D] "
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
        const auto t_det0 = std::chrono::steady_clock::now();
        scene->update_ground_detail(std::min(ground_res, 4096));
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
