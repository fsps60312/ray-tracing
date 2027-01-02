#pragma once

#ifdef __wasm__
#error "src/scene/console_cmd.h is desktop console-only and must not be included in WebAssembly builds."
#endif

#include <string>
#include <string_view>
#include <vector>

namespace rt {

struct Scene;
struct OfficialCameraView;
struct OfficialCameraMotion;

// Context mutated by execute_console_command().
// Why: Typed descriptor avoids positional parameter drift across CLI, desktop HUD, and tests.
// Depends on: Scene (src/scene/scene.h), OfficialCameraView/OfficialCameraMotion (src/scene/camera_script.h).
// Used by: src/main.cpp (live command bar), tests/test_cpu_tracer.cpp (unit test #28).
struct ConsoleCommandContext {
    Scene* scene = nullptr;
    float* exposure = nullptr;
    float* move_speed = nullptr;
    float* script_speed = nullptr;
    bool script_playing = false;
    int* max_bounces = nullptr;
    const std::vector<OfficialCameraView>* official_views = nullptr;
    const std::vector<OfficialCameraMotion>* official_motions = nullptr;
};

struct ConsoleCommandResult {
    bool ok = false;
    bool camera_changed = false;
    bool lighting_changed = false;
    bool toggle_drive = false;
    bool toggle_overlay = false;
    bool reset_cam = false;
    int jump_view_index = -1;
    int play_motion_index = -1;
    std::string message;
};

// Execute a single live console / hack command (same grammar as Web Preview Cmd bar):
//   - Official catalog jumps: `view <id>` (or bare `<view_id>`), `views`, `motion|tour <id>`, `motions|tours`
//   - Full CLI / flag lines: `[./build/raytracer ...] --cam tx,ty,tz,yaw,pitch,dist[,fov] [--sun x,y,z] [--sky S] [--sun-direct D] [--haze H] [--exposure E] [--bounces B]`
//   - Direct commands: `tp <x> <y> <z>`, `tp <x> <z>`, `gps <lat> <lon> [alt_m]`
//   - Tweaks: `fov <deg>`, `speed <v>`, `bounces <n>`, `sky <v>`, `exposure|exp <v>`, `haze <v>`, `sun <x> <y> <z>`, `sun_direct <v>`
//   - Actions: `drive`, `overlay`, `reset`, `help`
[[nodiscard]] ConsoleCommandResult execute_console_command(std::string_view raw_cmd,
                                                           ConsoleCommandContext& ctx);

} // namespace rt
