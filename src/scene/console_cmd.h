#pragma once

#ifdef __wasm__
#error "src/scene/console_cmd.h is desktop console-only and must not be included in WebAssembly builds."
#endif

#include <string>
#include <string_view>

namespace rt {

struct Scene;

// Context mutated by execute_console_command().
// Why: Typed descriptor avoids positional parameter drift across CLI, desktop HUD, and tests.
// Depends on: Scene (src/scene/scene.h).
// Used by: src/main.cpp (live command bar), tests/test_cpu_tracer.cpp (unit test #28).
struct ConsoleCommandContext {
    Scene* scene = nullptr;
    float* exposure = nullptr;
    float* move_speed = nullptr;
    int* max_bounces = nullptr;
};

struct ConsoleCommandResult {
    bool ok = false;
    bool camera_changed = false;
    bool lighting_changed = false;
    bool toggle_drive = false;
    bool toggle_overlay = false;
    bool reset_cam = false;
    std::string message;
};

// Execute a single live console / hack command (same grammar as Web Preview Cmd bar):
//   - Full CLI / flag lines: `[./build/raytracer ...] --cam tx,ty,tz,yaw,pitch,dist[,fov] [--sun x,y,z] [--sky S] [--sun-direct D] [--haze H] [--exposure E] [--bounces B]`
//   - Direct commands: `tp <x> <y> <z>`, `tp <x> <z>`, `gps <lat> <lon> [alt_m]`
//   - Tweaks: `fov <deg>`, `speed <v>`, `bounces <n>`, `sky <v>`, `exposure|exp <v>`, `haze <v>`, `sun <x> <y> <z>`, `sun_direct <v>`
//   - Actions: `drive`, `overlay`, `reset`, `help`
[[nodiscard]] ConsoleCommandResult execute_console_command(std::string_view raw_cmd,
                                                           ConsoleCommandContext& ctx);

} // namespace rt
