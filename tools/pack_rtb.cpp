#include "io/proc_mesh.h"
#include "io/rtb_loader.h"
#include "io/rtp_loader.h"
#include "io/scene_loader.h"

#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv) {
    bool write_rtp = false;
    int ground_res = 1024;
    int tri_budget = 1850000;
    std::string in_path;
    std::string out_path;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--rtp") {
            write_rtp = true;
        } else if (a == "--ground-res" && i + 1 < argc) {
            ground_res = std::atoi(argv[++i]);
        } else if (a == "--tri-budget" && i + 1 < argc) {
            tri_budget = std::atoi(argv[++i]);
        } else if (in_path.empty()) {
            in_path = a;
        } else if (out_path.empty()) {
            out_path = a;
        } else {
            std::fprintf(stderr, "Usage: pack_rtb [--rtp] <input.scene|input.obj> <output.rtb|output.rtp> [--ground-res N] [--tri-budget N]\n");
            return 2;
        }
    }
    if (in_path.empty() || out_path.empty()) {
        std::fprintf(stderr, "Usage: pack_rtb [--rtp] <input.scene|input.obj> <output.rtb|output.rtp> [--ground-res N] [--tri-budget N]\n");
        return 2;
    }

    std::string err;
    auto scene = rt::load_scene_from_file(in_path, &err, ground_res);
    if (!scene) {
        std::fprintf(stderr, "[pack_rtb] ERROR loading %s: %s\n", in_path.c_str(), err.c_str());
        return 1;
    }
    if (scene->blueprint && !write_rtp && tri_budget > 0) {
        scene->rebuild_adaptive_lod(tri_budget);
    }

    if (write_rtp) {
        if (!rt::write_rtp_raw(out_path, *scene, &err)) {
            std::fprintf(stderr, "[pack_rtb] ERROR writing %s: %s\n", out_path.c_str(), err.c_str());
            return 1;
        }
        const auto& bp = *scene->blueprint;
        std::printf("[pack_rtb] Packed RTP1 %s -> %s (%zu bld, %zu sweep, %zu pillar, %zu station, %zu prop_inst, atlas %dx%d)\n",
                    in_path.c_str(), out_path.c_str(),
                    bp.buildings.size(), bp.sweeps.size(), bp.pillars.size(),
                    bp.stations.size(), bp.prop_instances.size(),
                    scene->atlas_width, scene->atlas_height);
        return 0;
    }

    if (!rt::write_rtb_raw(out_path, *scene, &err)) {
        std::fprintf(stderr, "[pack_rtb] ERROR writing %s: %s\n", out_path.c_str(), err.c_str());
        return 1;
    }
    std::printf("[pack_rtb] Packed %s -> %s (%zu tri, %zu bvh, %zu inst, tlas=%d, %zu mat, atlas %dx%d)\n",
                in_path.c_str(), out_path.c_str(), scene->triangles.size(), scene->bvh_nodes.size(),
                scene->instances.size(), scene->tlas_root, scene->materials.size(),
                scene->atlas_width, scene->atlas_height);
    return 0;
}
