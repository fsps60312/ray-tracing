# Zero-dependency DIY C++23 Ray Tracer Makefile
# Targets:
#   make win             - Cross-compile or build standalone build/raytracer.exe (no Visual Studio)
#   make linux           - Build native Linux X11/GLX build/raytracer
#   make test            - Build and run CPU tracer verification test
#   make test-san        - Build and run CPU tracer test with ASan + UBSan
#   make render-examples - Render all ScenePresets headlessly to docs/renders/*.png
#   make web             - Extract and validate web/blogspot-embed.html
#   make check           - Full gate: version sync, docs audit, test, test-san, linux, win, render-cli, web
#   make clean           - Remove build/

CXX_LINUX := g++
PYTHON := python3
COMMON_FLAGS := -std=c++23 -O2 -Wall -Wextra -Wshadow -Wconversion -Wsign-conversion -Wnull-dereference -Werror=return-type -Isrc
SAN_FLAGS := -std=c++23 -O1 -g -Wall -Wextra -Wshadow -Wconversion -Wsign-conversion -Wnull-dereference -Werror=return-type -fsanitize=address,undefined -fno-omit-frame-pointer -Isrc

CORE_SRCS := \
	src/main.cpp \
	src/gfx/gfx_gl.cpp \
	src/ui/ui.cpp \
	src/scene/scene.cpp \
	src/scene/bvh.cpp \
	src/io/deflate.cpp \
	src/io/png_loader.cpp \
	src/io/obj_loader.cpp \
	src/io/scene_loader.cpp \
	src/tracer/gpu_tracer.cpp \
	src/tracer/cpu_tracer.cpp

WIN_SRCS := $(CORE_SRCS) src/platform/platform_win32.cpp
LINUX_SRCS := $(CORE_SRCS) src/platform/platform_linux.cpp
SCENE_IO_SRCS := src/scene/scene.cpp src/scene/bvh.cpp src/io/deflate.cpp src/io/png_loader.cpp src/io/obj_loader.cpp src/io/scene_loader.cpp
TEST_SRCS := tests/test_cpu_tracer.cpp $(SCENE_IO_SRCS) src/tracer/cpu_tracer.cpp
RENDER_CLI_SRCS := tools/render_cli.cpp tools/render_egl.cpp $(SCENE_IO_SRCS) src/tracer/cpu_tracer.cpp

WIN_LIBS := -lopengl32 -lgdi32 -luser32
LINUX_LIBS := -lX11 -lGL -lm

# Detect headless EGL for GPU-accelerated render_cli
HAS_EGL := $(shell test -f /usr/include/EGL/egl.h && echo 1)
ifeq ($(HAS_EGL),1)
	RENDER_CLI_FLAGS := -DRT_USE_EGL -pthread
	RENDER_CLI_LIBS := -lEGL -lGL -lm
else
	RENDER_CLI_FLAGS := -pthread
	RENDER_CLI_LIBS := -lm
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

ifneq ($(ZIG_PATH),)
	WIN_CXX := ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache $(ZIG_PATH) c++ -target x86_64-windows-gnu
	WIN_LDFLAGS := -Wl,--subsystem,windows -static
else ifneq ($(LOCAL_ZIG),)
	WIN_CXX := ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache ./$(LOCAL_ZIG) c++ -target x86_64-windows-gnu
	WIN_LDFLAGS := -Wl,--subsystem,windows -static
else ifneq ($(TMP_ZIG),)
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

.PHONY: all win linux test test-san render-cli render-examples web check-docs check clean

all: win

build:
	@mkdir -p build

win: build
ifeq ($(WIN_CXX),)
	$(error No Windows compiler found. Install zig, place portable zig in /tmp/zig/zig, or install x86_64-w64-mingw32-g++ / g++.exe)
endif
	@echo "[win] Building build/raytracer.exe..."
	$(WIN_CXX) $(COMMON_FLAGS) $(WIN_SRCS) -o build/raytracer.exe $(WIN_LDFLAGS) $(WIN_LIBS)
	@echo "[win] Done: build/raytracer.exe"

linux: build
	@echo "[linux] Building build/raytracer..."
	$(CXX_LINUX) $(COMMON_FLAGS) $(LINUX_SRCS) -o build/raytracer $(LINUX_LIBS)
	@echo "[linux] Done: build/raytracer"

test: build
	@echo "[test] Building and running build/test_cpu_tracer..."
	$(CXX_LINUX) $(COMMON_FLAGS) $(TEST_SRCS) -o build/test_cpu_tracer -lm
	./build/test_cpu_tracer

test-san: build
	@echo "[test-san] Building and running build/test_cpu_tracer_san (ASan+UBSan)..."
	$(CXX_LINUX) $(SAN_FLAGS) $(TEST_SRCS) -o build/test_cpu_tracer_san -lm
	./build/test_cpu_tracer_san

render-cli: build
	@echo "[render] Building build/render_cli (EGL=$(if $(HAS_EGL),on,off))..."
	$(CXX_LINUX) $(COMMON_FLAGS) $(RENDER_CLI_FLAGS) $(RENDER_CLI_SRCS) -o build/render_cli $(RENDER_CLI_LIBS)

render-examples: render-cli
	./build/render_cli --scene all --backend auto --width 800 --height 450 --spp 512 --bounces 8 --out-dir docs/renders
	$(PYTHON) tools/ppm_to_png.py --remove-ppm docs/renders

web:
	$(PYTHON) tools/build_web.py

check-docs:
	$(PYTHON) tools/check_docs.py

check:
	$(PYTHON) tools/bump_version.py --check
	$(MAKE) check-docs
	$(MAKE) test
	$(MAKE) test-san
	$(MAKE) linux
	$(MAKE) win
	$(MAKE) render-cli
	$(MAKE) web
	@echo "[check] ALL CHECKS PASSED"

clean:
	rm -rf build
