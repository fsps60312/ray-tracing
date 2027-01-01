@echo off
setlocal

if not exist build mkdir build

set SRCS=src\main.cpp src\platform\platform_win32.cpp src\gfx\gfx_gl.cpp src\ui\ui.cpp src\scene\scene.cpp src\scene\bvh.cpp src\scene\async_updater.cpp src\io\deflate.cpp src\io\ground_gen.cpp src\io\png_loader.cpp src\io\obj_loader.cpp src\io\proc_mesh.cpp src\io\rtb_loader.cpp src\io\rtp_loader.cpp src\io\scene_loader.cpp src\tracer\gpu_tracer.cpp src\tracer\cpu_tracer.cpp
set FLAGS=-std=c++23 -O2 -Wall -Wextra -Wshadow -Wconversion -Wsign-conversion -Wnull-dereference -Werror=return-type -Isrc -static
set LIBS=-lopengl32 -lgdi32 -luser32

where g++ >nul 2>nul
if %ERRORLEVEL%==0 (
    echo [win] Building with g++...
    g++ %FLAGS% %SRCS% -o build\raytracer.exe -mwindows %LIBS%
    if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%
    echo [win] Done: build\raytracer.exe
    exit /b 0
)

where zig >nul 2>nul
if %ERRORLEVEL%==0 (
    echo [win] Building with zig c++...
    zig c++ -target x86_64-windows-gnu %FLAGS% %SRCS% -o build\raytracer.exe -Wl,--subsystem,windows %LIBS%
    if %ERRORLEVEL% NEQ 0 exit /b %ERRORLEVEL%
    echo [win] Done: build\raytracer.exe
    exit /b 0
)

echo Error: Neither g++ (w64devkit/MSYS2) nor zig was found in PATH.
exit /b 1
