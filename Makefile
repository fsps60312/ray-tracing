# Zero-dependency DIY C++23 Ray Tracer Makefile
# Targets:
#   make win             - Cross-compile or build standalone build/raytracer.exe (no Visual Studio)
#   make linux           - Build native Linux X11/GLX build/raytracer
#   make test            - Build and run CPU tracer verification test
#   make test-san        - Build and run CPU tracer test with ASan + UBSan
#   make render-cli      - Build headless render CLI (auto EGL GPU -> CPU)
#   make render-examples - Render all ScenePresets headlessly to render/current-images/*.png
#   make test-wasm       - Run deterministic Wasm ABI/perf/memory verification
#   make test-web        - Run headless Chrome WebGPU verifier & benchmark
#   make web             - Bundle and validate web/index.html + web/blogspot-embed.html
#   make wasm            - Build optimized wasm32-wasi core (build/rt_core.wasm)
#   make dashboard       - Run local dev progress web dashboard (http://127.0.0.1:8765)
#   make check           - Auto-parallel gate: version sync, docs audit, test, test-san, test-wasm, linux, win, render-cli, wasm, web
#   make check-fast      - Fast inner-loop gate: docs audit + incremental unit test (supports TEST_FILTER=substr)
#   make taipei-fast     - Fast scoped Taipei rebuild (reuses static layers & caches, e.g. DISTRICTS=xinyi,daan)
#   make qa-render       - Fast first-pass QA render (640x360 @ 32 SPP by default)
#   make clean           - Remove build/ and intermediate OBJ_ROOT

CXX_LINUX := g++
PYTHON := python3
JOBS ?= $(shell nproc 2>/dev/null || echo 4)

DEPFLAGS := -MMD -MP
COMMON_FLAGS := -std=c++23 -O3 -fno-math-errno -Wall -Wextra -Wshadow -Wconversion -Wsign-conversion -Wnull-dereference -Werror=return-type -Werror=switch -Werror=unused-result -Werror=format -Werror=non-virtual-dtor $(DEPFLAGS) -Isrc
SAN_FLAGS := -std=c++23 -O1 -g -Wall -Wextra -Wshadow -Wconversion -Wsign-conversion -Wnull-dereference -Werror=return-type -Werror=switch -Werror=unused-result -Werror=format -Werror=non-virtual-dtor -fsanitize=address,undefined -fno-omit-frame-pointer $(DEPFLAGS) -Isrc

# Place intermediate .o/.d files on fast Linux ext4 (/tmp/rt-obj) on WSL2 while keeping final
# binaries in build/ so Windows Explorer and tools/dev_dashboard.py keep exact paths.
OBJ_ROOT ?= $(if $(wildcard /tmp),/tmp/rt-obj,build/obj)
OBJ_LINUX := $(OBJ_ROOT)/linux
OBJ_SAN := $(OBJ_ROOT)/san
OBJ_WIN := $(OBJ_ROOT)/win
OBJ_WIN_CLI := $(OBJ_ROOT)/win_cli
OBJ_WASM := $(OBJ_ROOT)/wasm

PHYSICS_SRCS := \
	src/physics/rigid_body_3d.cpp \
	src/physics/scene_collider.cpp \
	src/physics/vehicle_3d.cpp \
	src/physics/vehicle_mesh.cpp

WASM_SRCS := \
	src/wasm/wasm_api.cpp \
	src/ui/nav_overlay.cpp \
	$(PHYSICS_SRCS) \
	src/scene/scene.cpp \
	src/scene/bvh.cpp \
	src/scene/camera_script.cpp \
	src/io/deflate.cpp \
	src/io/ground_gen.cpp \
	src/io/hero_loader.cpp \
	src/io/obj_parse.cpp \
	src/io/png_loader.cpp \
	src/io/proc_mesh.cpp \
	src/io/proc_building_concave.cpp \
	src/io/rtb_loader.cpp \
	src/io/rtp_loader.cpp \
	src/io/world_tile.cpp

SCENE_IO_SRCS := \
	src/scene/scene.cpp \
	src/scene/bvh.cpp \
	src/scene/async_updater.cpp \
	src/scene/camera_script.cpp \
	src/io/deflate.cpp \
	src/io/ground_gen.cpp \
	src/io/hero_loader.cpp \
	src/io/obj_parse.cpp \
	src/io/png_loader.cpp \
	src/io/obj_loader.cpp \
	src/io/proc_mesh.cpp \
	src/io/proc_building_concave.cpp \
	src/io/rtb_loader.cpp \
	src/io/rtp_loader.cpp \
	src/io/world_tile.cpp \
	src/io/scene_loader.cpp

CORE_SRCS := \
	src/main.cpp \
	src/gfx/gfx_gl.cpp \
	src/ui/ui.cpp \
	src/ui/ttf_font.cpp \
	src/ui/nav_overlay.cpp \
	src/scene/console_cmd.cpp \
	$(PHYSICS_SRCS) \
	$(SCENE_IO_SRCS) \
	src/tracer/gpu_tracer.cpp \
	src/tracer/cpu_tracer.cpp

WIN_SRCS := $(CORE_SRCS) src/platform/platform_win32.cpp
LINUX_SRCS := $(CORE_SRCS) src/platform/platform_linux.cpp
TEST_SRCS := tests/test_cpu_tracer.cpp src/ui/ttf_font.cpp src/scene/console_cmd.cpp $(PHYSICS_SRCS) $(SCENE_IO_SRCS) src/tracer/cpu_tracer.cpp
RENDER_CLI_SRCS := tools/render_cli.cpp tools/render_egl.cpp src/ui/ttf_font.cpp $(SCENE_IO_SRCS) src/tracer/cpu_tracer.cpp
PACK_RTB_SRCS := tools/pack_rtb.cpp src/ui/ttf_font.cpp $(SCENE_IO_SRCS)

LINUX_OBJS := $(patsubst %.cpp,$(OBJ_LINUX)/%.o,$(LINUX_SRCS))
TEST_OBJS := $(patsubst %.cpp,$(OBJ_LINUX)/%.o,$(TEST_SRCS))
SAN_OBJS := $(patsubst %.cpp,$(OBJ_SAN)/%.o,$(TEST_SRCS))
RENDER_CLI_OBJS := $(patsubst %.cpp,$(OBJ_LINUX)/%.o,$(RENDER_CLI_SRCS))
WIN_CLI_OBJS := $(patsubst %.cpp,$(OBJ_WIN_CLI)/%.o,$(RENDER_CLI_SRCS))
PACK_RTB_OBJS := $(patsubst %.cpp,$(OBJ_LINUX)/%.o,$(PACK_RTB_SRCS))
WIN_OBJS := $(patsubst %.cpp,$(OBJ_WIN)/%.o,$(WIN_SRCS))
WASM_OBJS := $(patsubst %.cpp,$(OBJ_WASM)/%.o,$(WASM_SRCS))

ALL_DEPS := $(sort $(LINUX_OBJS:.o=.d) $(TEST_OBJS:.o=.d) $(SAN_OBJS:.o=.d) $(RENDER_CLI_OBJS:.o=.d) $(WIN_CLI_OBJS:.o=.d) $(PACK_RTB_OBJS:.o=.d) $(WIN_OBJS:.o=.d) $(WASM_OBJS:.o=.d) $(OBJ_LINUX)/tests/nav_overlay_noui.d $(OBJ_SAN)/tests/nav_overlay_noui.d $(OBJ_WIN_CLI)/tests/nav_overlay_noui.d)

WIN_LIBS := -lopengl32 -lgdi32 -luser32
LINUX_LIBS := -lX11 -lGL -lm -pthread
TEST_LIBS := -lm -pthread

# Detect headless EGL for GPU-accelerated render_cli
HAS_EGL := $(shell test -f /usr/include/EGL/egl.h && echo 1)
ifeq ($(HAS_EGL),1)
	RENDER_CLI_FLAGS := -DRT_USE_EGL -pthread
	RENDER_CLI_LIBS := -lEGL -lGL -lm -pthread
else
	RENDER_CLI_FLAGS := -pthread
	RENDER_CLI_LIBS := -lm -pthread
endif

# Detect Windows compiler in priority order:
# 1. zig in PATH
# 2. .tools/zig/zig (local portable Zig)
# 3. /tmp/zig/zig (tmpfs portable Zig for fast WSL2 builds)
# 4. x86_64-w64-mingw32-g++
# 5. g++.exe
ZIG_PATH := $(shell which zig 2>/dev/null)
LOCAL_ZIG := $(wildcard .tools/zig/zig)
TMP_ZIG := $(wildcard /tmp/zig/zig)
MINGW_GXX := $(shell which x86_64-w64-mingw32-g++ 2>/dev/null)
WIN_GXX := $(shell which g++.exe 2>/dev/null)

ZIG_BIN :=
ifneq ($(ZIG_PATH),)
	ZIG_BIN := $(ZIG_PATH)
	WIN_CXX := ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache $(ZIG_PATH) c++ -target x86_64-windows-gnu
	WIN_LDFLAGS := -Wl,--subsystem,windows -static
else ifneq ($(LOCAL_ZIG),)
	ZIG_BIN := ./$(LOCAL_ZIG)
	WIN_CXX := ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache ./$(LOCAL_ZIG) c++ -target x86_64-windows-gnu
	WIN_LDFLAGS := -Wl,--subsystem,windows -static
else ifneq ($(TMP_ZIG),)
	ZIG_BIN := $(TMP_ZIG)
	WIN_CXX := ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache $(TMP_ZIG) c++ -target x86_64-windows-gnu
	WIN_LDFLAGS := -Wl,--subsystem,windows -static
else ifneq ($(MINGW_GXX),)
	WIN_CXX := $(MINGW_GXX)
	WIN_LDFLAGS := -static -mwindows
else ifneq ($(WIN_GXX),)
	WIN_CXX := $(WIN_GXX)
	WIN_LDFLAGS := -static -mwindows
else
	WIN_CXX :=
endif

ifneq ($(ZIG_BIN),)
	WASM_CXX := ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache $(ZIG_BIN) c++ -target wasm32-wasi
else
	WASM_CXX :=
endif
WASM_LTO ?= 1
WASM_LTO_FLAG := $(if $(filter 1,$(WASM_LTO)),-flto,)
WASM_FLAGS := -std=c++23 -O3 -fno-math-errno -fno-exceptions -fno-rtti -msimd128 -mbulk-memory -mnontrapping-fptoint -msign-ext $(WASM_LTO_FLAG) -ffunction-sections -fdata-sections -Wall -Wextra -Wshadow -Wconversion -Wsign-conversion -Wnull-dereference -Werror=return-type -Werror=switch -Werror=unused-result -Werror=format -Werror=non-virtual-dtor $(DEPFLAGS) -Isrc
WASM_LDFLAGS := -mexec-model=reactor $(WASM_LTO_FLAG) -Wl,-z,stack-size=1048576 -Wl,--gc-sections -Wl,--strip-all -Wl,--initial-memory=2097152 -Wl,--max-memory=2147483648

.PHONY: all win linux test test-san test-wasm test-web render-cli render-cli-win pack-rtb render-examples render-video taipei-fetch taipei-showcase taipei-full taipei-fast taipei-road-labels taipei-places sample-taipei-view qa-render wasm web dashboard check-version check-docs check-fast check-all check clean

all: win

# --- Per-TU compilation rules (incremental + parallel-safe) ---
$(OBJ_LINUX)/tools/render_cli.o: tools/render_cli.cpp
	@mkdir -p $(dir $@)
	$(CXX_LINUX) $(COMMON_FLAGS) $(RENDER_CLI_FLAGS) -c $< -o $@

$(OBJ_LINUX)/tools/render_egl.o: tools/render_egl.cpp
	@mkdir -p $(dir $@)
	$(CXX_LINUX) $(COMMON_FLAGS) $(RENDER_CLI_FLAGS) -c $< -o $@

$(OBJ_LINUX)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX_LINUX) $(COMMON_FLAGS) -c $< -o $@

$(OBJ_SAN)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX_LINUX) $(SAN_FLAGS) -c $< -o $@

$(OBJ_WIN)/%.o: %.cpp
ifeq ($(WIN_CXX),)
	$(error No Windows compiler found. Install zig, place portable zig in /tmp/zig/zig, or install x86_64-w64-mingw32-g++ / g++.exe)
endif
	@mkdir -p $(dir $@)
	$(WIN_CXX) $(COMMON_FLAGS) -c $< -o $@

$(OBJ_WIN_CLI)/%.o: %.cpp
ifeq ($(WIN_CXX),)
	$(error No Windows compiler found. Install zig, place portable zig in /tmp/zig/zig, or install x86_64-w64-mingw32-g++ / g++.exe)
endif
	@mkdir -p $(dir $@)
	$(WIN_CXX) $(COMMON_FLAGS) -g -c $< -o $@

$(OBJ_WASM)/%.o: %.cpp
ifeq ($(WASM_CXX),)
	$(error No Zig compiler found for wasm32-wasi. Install zig or place portable zig in /tmp/zig/zig)
endif
	@mkdir -p $(dir $@)
	$(WASM_CXX) $(WASM_FLAGS) -c $< -o $@

# --- Link targets ---
build/raytracer: $(LINUX_OBJS)
	@mkdir -p $(dir $@)
	@echo "[linux] Linking $@..."
	$(CXX_LINUX) $(LINUX_OBJS) -o $@ $(LINUX_LIBS)
	@echo "[linux] Done: $@"

build/raytracer.exe: $(WIN_OBJS)
	@mkdir -p $(dir $@)
	@echo "[win] Linking $@..."
	$(WIN_CXX) $(WIN_OBJS) -o $@ $(WIN_LDFLAGS) $(WIN_LIBS)
	@echo "[win] Done: $@"

build/test_cpu_tracer: $(TEST_OBJS) $(OBJ_LINUX)/tests/nav_overlay_noui.o
	@mkdir -p $(dir $@)
	@echo "[test] Linking $@..."
	$(CXX_LINUX) $(TEST_OBJS) $(OBJ_LINUX)/tests/nav_overlay_noui.o -o $@ $(TEST_LIBS)

build/test_cpu_tracer_san: $(SAN_OBJS) $(OBJ_SAN)/tests/nav_overlay_noui.o
	@mkdir -p $(dir $@)
	@echo "[test-san] Linking $@..."
	$(CXX_LINUX) $(SAN_OBJS) $(OBJ_SAN)/tests/nav_overlay_noui.o -o $@ -fsanitize=address,undefined $(TEST_LIBS)

$(OBJ_LINUX)/tests/nav_overlay_noui.o: src/ui/nav_overlay.cpp
	@mkdir -p $(dir $@)
	$(CXX_LINUX) $(COMMON_FLAGS) -DRT_NAV_NO_UI -c $< -o $@

$(OBJ_SAN)/tests/nav_overlay_noui.o: src/ui/nav_overlay.cpp
	@mkdir -p $(dir $@)
	$(CXX_LINUX) $(SAN_FLAGS) -DRT_NAV_NO_UI -c $< -o $@

build/render_cli: $(RENDER_CLI_OBJS) $(OBJ_LINUX)/tests/nav_overlay_noui.o
	@mkdir -p $(dir $@)
	@echo "[render] Linking $@ (EGL=$(if $(HAS_EGL),on,off))..."
	$(CXX_LINUX) $(RENDER_CLI_OBJS) $(OBJ_LINUX)/tests/nav_overlay_noui.o -o $@ $(RENDER_CLI_LIBS)

build/render_cli.exe: $(WIN_CLI_OBJS) $(OBJ_WIN_CLI)/tests/nav_overlay_noui.o
	@mkdir -p $(dir $@)
	@echo "[render-win] Linking $@..."
	$(WIN_CXX) $(WIN_CLI_OBJS) $(OBJ_WIN_CLI)/tests/nav_overlay_noui.o -o $@ -Wl,--subsystem,console -static $(WIN_LIBS)
	@echo "[render-win] Done: $@"

$(OBJ_WIN_CLI)/tests/nav_overlay_noui.o: src/ui/nav_overlay.cpp
	@mkdir -p $(dir $@)
	$(WIN_CXX) $(COMMON_FLAGS) -g -DRT_NAV_NO_UI -c $< -o $@

build/pack_rtb: $(PACK_RTB_OBJS) $(OBJ_LINUX)/tests/nav_overlay_noui.o
	@mkdir -p $(dir $@)
	@echo "[pack_rtb] Linking $@..."
	$(CXX_LINUX) $(PACK_RTB_OBJS) $(OBJ_LINUX)/tests/nav_overlay_noui.o -o $@ -lm -pthread

build/rt_core.wasm: $(WASM_OBJS)
	@mkdir -p $(dir $@)
	@echo "[wasm] Linking $@..."
	$(WASM_CXX) $(WASM_OBJS) -o $@ $(WASM_LDFLAGS)
	@$(PYTHON) -c "import pathlib,zlib; b=pathlib.Path('$@').read_bytes(); c=zlib.compress(b,9); print(f'[wasm] Done: $@ raw={len(b)} B, zlib={len(c)} B')"

# --- High-level targets ---
win: build/raytracer.exe
linux: build/raytracer
render-cli: build/render_cli
render-cli-win: build/render_cli.exe
pack-rtb: build/pack_rtb
wasm: build/rt_core.wasm

TEST_FILTER ?=
test: build/test_cpu_tracer
	@echo "[test] Running build/test_cpu_tracer$(if $(TEST_FILTER), --only $(TEST_FILTER),)..."
	./build/test_cpu_tracer$(if $(TEST_FILTER), --only $(TEST_FILTER),)

test-san: build/test_cpu_tracer_san
	@echo "[test-san] Running build/test_cpu_tracer_san (ASan+UBSan)$(if $(TEST_FILTER), --only $(TEST_FILTER),)..."
	./build/test_cpu_tracer_san$(if $(TEST_FILTER), --only $(TEST_FILTER),)

test-wasm: wasm
	@echo "[test-wasm] Running tools/test_wasm.mjs..."
	node tools/test_wasm.mjs

test-web: web
	@echo "[test-web] Running tools/bench_web.mjs..."
	node tools/bench_web.mjs

render-examples: build/render_cli
	./build/render_cli --scene all --backend auto --width 800 --height 450 --spp 512 --bounces 8 --out-dir render/current-images
	$(PYTHON) tools/ppm_to_png.py --remove-ppm render/current-images

VIDEO_SCRIPT ?= assets/scenes/taipei_tour.json
VIDEO_OUT ?= build/videos/taipei_tour.mp4
render-video: build/render_cli
	$(PYTHON) tools/render_video.py --script $(VIDEO_SCRIPT) --out $(VIDEO_OUT)

taipei-fetch:
	$(PYTHON) tools/taipei/fetch_open_data.py --districts all --mode summary

taipei-showcase: pack-rtb
	$(PYTHON) tools/taipei/build_city.py --profile showcase --out-dir assets/taipei --scene-out assets/scenes/taipei_city.scene
	./build/pack_rtb assets/scenes/taipei_city.scene assets/taipei/taipei_city.rtb --tri-budget 620000
	$(PYTHON) tools/compress_rtb.py assets/taipei/taipei_city.rtb

taipei-full: pack-rtb
	$(PYTHON) tools/taipei/build_city.py --profile full --out-dir build/taipei --scene-out build/taipei/taipei_city.scene
	./build/pack_rtb --rtp build/taipei/taipei_city.scene build/taipei/taipei_city.rtp
	$(PYTHON) tools/compress_rtb.py build/taipei/taipei_city.rtp

DISTRICTS ?= xinyi,daan
taipei-fast: pack-rtb
	$(PYTHON) tools/taipei/build_city.py --profile full --out-dir build/taipei --scene-out build/taipei/taipei_city.scene --reuse-static --skip-street-detail --only-districts $(DISTRICTS)
	./build/pack_rtb --rtp build/taipei/taipei_city.scene build/taipei/taipei_city.rtp

SCENE ?= build/taipei/taipei_city.rtp
QA_W ?= 640
QA_H ?= 360
QA_SPP ?= 32
QA_BOUNCES ?= 4
QA_OUT ?= build/taipei/qa_audit
QA_NAME ?= qa_view
CAM ?=
qa-render: render-cli
	./build/render_cli --file $(SCENE) --backend auto --width $(QA_W) --height $(QA_H) --spp $(QA_SPP) --bounces $(QA_BOUNCES) $(if $(CAM),--cam $(CAM),) --out-dir $(QA_OUT) --out-name $(QA_NAME)
	$(PYTHON) tools/ppm_to_png.py --remove-ppm $(QA_OUT)

taipei-road-labels:
	$(PYTHON) tools/taipei/build_road_labels.py

taipei-places:
	$(PYTHON) tools/taipei/addresses.py

SAMPLE_COUNT ?= 3
SAMPLE_SPP ?= 64
SAMPLE_MODE ?= auto
sample-taipei-view: render-cli
	$(PYTHON) tools/sample_taipei_view.py --count $(SAMPLE_COUNT) --spp $(SAMPLE_SPP) --mode $(SAMPLE_MODE) --render

preview-taipei-views: render-cli
	$(PYTHON) tools/render_views.py --config assets/scenes/taipei_views.json --profile preview --all

render-taipei-views: render-cli
	$(PYTHON) tools/render_views.py --config assets/scenes/taipei_views.json --profile official --all

web: wasm
	$(PYTHON) tools/build_web.py

dashboard:
	$(PYTHON) tools/dev_dashboard.py --port 8765

# Ensure web/index.html is generated before checking version sync under parallel make.
check-version: web
	$(PYTHON) tools/bump_version.py --check

check-docs:
	$(PYTHON) tools/check_docs.py

test-world:
	$(PYTHON) tools/world/test_world_pipeline.py

check-fast: check-docs test
	@echo "[check-fast] OK"

check-all: check-version check-docs test test-san test-wasm test-world linux win render-cli pack-rtb wasm web

check:
	@$(MAKE) --no-print-directory -j$(JOBS) --output-sync=target check-all
	@echo "[check] ALL CHECKS PASSED (jobs=$(JOBS))"

clean:
	rm -rf build $(OBJ_ROOT)

-include $(ALL_DEPS)
