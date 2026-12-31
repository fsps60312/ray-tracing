#include "io/rtb_loader.h"
#include "io/scene_loader.h"

#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv) {
    if (argc < 3 || argc > 5) {
        std::fprintf(stderr, "Usage: pack_rtb <input.scene|input.obj> <output.rtb> [--ground-res N]\n");
        return 2;
    }
    int ground_res = 1024;
    if (argc == 5 && std::string(argv[3]) == "--ground-res") {
        ground_res = std::atoi(argv[4]);
    }
    std::string err;
    const auto scene = rt::load_scene_from_file(argv[1], &err, ground_res);
    if (!scene) {
        std::fprintf(stderr, "[pack_rtb] ERROR loading %s: %s\n", argv[1], err.c_str());
        return 1;
    }
    if (!rt::write_rtb_raw(argv[2], *scene, &err)) {
        std::fprintf(stderr, "[pack_rtb] ERROR writing %s: %s\n", argv[2], err.c_str());
        return 1;
    }
    std::printf("[pack_rtb] Packed %s -> %s (%zu tri, %zu bvh, %zu inst, tlas=%d, %zu mat, atlas %dx%d)\n",
                argv[1], argv[2], scene->triangles.size(), scene->bvh_nodes.size(),
                scene->instances.size(), scene->tlas_root, scene->materials.size(),
                scene->atlas_width, scene->atlas_height);
    return 0;
}
