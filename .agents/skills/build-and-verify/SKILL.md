---
name: build-and-verify
description: >-
  Use this skill when building, verifying, or troubleshooting Linux, Windows,
  sanitizer (ASan+UBSan), or web builds in this ray-tracing repository, or when
  /tmp/zig is missing after a WSL2 restart.
---

# Build and Verify

## Full Verification Gate
Run the single-command auto-parallel check (zero warnings required under strict C++23 flags):
```bash
make check
```
`make check` runs `check-all` with `-j$(JOBS) --output-sync=target` (`JOBS` defaults to `nproc`) over incremental shared-object directories:
- `OBJ_ROOT` defaults to `/tmp/rt-obj` (fast Linux ext4 on WSL2, keeping final binaries in `build/` for Windows Explorer & `dev_dashboard.py`):
  - `$(OBJ_ROOT)/linux/` — shared across `raytracer`, `test_cpu_tracer`, and `render_cli` (with `-DRT_USE_EGL` scoped to `tools/render_cli.o` and `tools/render_egl.o`).
  - `$(OBJ_ROOT)/san/` — ASan + UBSan objects for `test_cpu_tracer_san`.
  - `$(OBJ_ROOT)/win/` — Zig/MinGW cross-compiled objects for `raytracer.exe`.
  - `$(OBJ_ROOT)/wasm/` — Zig `wasm32-wasi` objects (`WASM_LTO=0` disables LTO for fast inner-loop dev builds; keep `WASM_LTO=1` for `make check`/release).

### Fast Inner-Loop Targets (Day-to-Day Iteration)
- `make check-fast` — docs audit + incremental `test_cpu_tracer` (skip Win/ASan/Wasm LTO).
- `make test TEST_FILTER=concave` (or `./build/test_cpu_tracer --list` / `--only <substr>`) — run only matching test cases (`< 0.5 s`).
- `make taipei-fast DISTRICTS=xinyi,daan` — rebuild only named districts while reusing static assets/street detail and skipping level-9 `compress_rtb.py`. Backed by `tools/taipei/cache.py` (`TAIPEI_CACHE_DIR=/tmp/rt-taipei-cache`, `TAIPEI_NO_CACHE=1` to bypass).
- `make qa-render CAM=... QA_NAME=...` — fast first-pass `640×360 @ 32 SPP` render + PNG conversion; bump `QA_W`/`QA_H`/`QA_SPP` only after geometry passes visual inspection.
- Automatic `-MMD -MP` header dependency tracking (`-include $(ALL_DEPS)`).
- `check-version` depends on `web` (and `tools/build_web.py` uses atomic temp+`os.replace` writes) to avoid races with `bump_version.py --check`.

Measured WSL2 (8-core) timings: cold `make clean && make check` ~38s (down from 101s), single-TU edit ~9.3s, no-op `make check` ~4.3s.

Executed gates:
1. `make wasm` (`build/rt_core.wasm` via Zig `wasm32-wasi`)
2. `make web` (bundles `web/src/` + zlib-compressed `rt_core.wasm` + preset SSOTs into `web/index.html` & `web/blogspot-embed.html`)
3. `python3 tools/bump_version.py --check`
4. `make check-docs` (`tools/check_docs.py`)
5. `make test` (CPU layout, `constexpr`, variance, pixel inspect)
6. `make test-san` (ASan + UBSan)
7. `make test-wasm` (`tools/test_wasm.mjs`: WASI import surface, CameraScript round-trip, RTP1 LOD/ground/memory bounds)
8. `make linux` (`build/raytracer`)
9. `make win` (`build/raytracer.exe` via Zig / MinGW)
10. `make render-cli` (`build/render_cli`)
11. `make pack-rtb` (`build/pack_rtb`)

Use `make test-web` (`node tools/bench_web.mjs`) for deterministic headless Chrome WebGPU verification instead of ad-hoc scripts.

## If `make win` Fails Because `/tmp/zig` Is Missing
WSL2 clears `/tmp` on reboot. Re-install portable Zig on Linux tmpfs (**never** extract onto `/mnt/c` — 9p is extremely slow):
```bash
curl -fsSL https://ziglang.org/download/index.json -o /tmp/zig-index.json
URL=$(python3 -c 'import json; d=json.load(open("/tmp/zig-index.json")); v=[k for k in d if k!="master"][0]; print(d[v]["x86_64-linux"]["tarball"])')
curl -fsSL "$URL" -o /tmp/zig.tar.xz
mkdir -p /tmp/zig && tar -xJf /tmp/zig.tar.xz -C /tmp/zig --strip-components=1
```
*(Run only the `curl` commands outside the sandbox if network is blocked.)*

## Inspecting `build/raytracer.exe`
Confirm PE32+ x86-64 GUI (`subsystem=2`) without extra dependencies:
```bash
python3 -c '
import struct
d=open("build/raytracer.exe","rb").read()
pe=struct.unpack_from("<I",d,0x3C)[0]
m,n=struct.unpack_from("<HH",d,pe+4)
mg=struct.unpack_from("<H",d,pe+24)[0]
sub=struct.unpack_from("<H",d,pe+24+68)[0]
print(f"machine=0x{m:x} magic=0x{mg:x} subsystem={sub} size={len(d)}")
'
```

## Stage Timing & Slow-Stage Anomaly Protocol
Measure wall-clock timing on every build, pack, and render stage (`[timing] ...` lines in `render_cli`, `pack_rtb`, `render_views.py`, and `build_city.py`).

Expected WSL2 / Intel Iris Xe baselines:
- `make check`: cold `~38 s`, single-TU `~9–15 s`, no-op `~4 s`
- `build_city.py`: `showcase` `~15–25 s`, `full` `~90–140 s` (`districts` `~60–95 s`, `street_detail` `~15–25 s`, other stages `< 10 s`)
- `pack_rtb` + `compress_rtb.py`: `~6–18 s`
- `render_cli.exe` (`128 SPP`, `800×450`): `load_s` `~0.45–0.8 s`, `lod_s` `~0.3–1.2 s`, `detail_s` `~0.3–0.6 s`, `render_s` `~3–25 s` (`25–200 ms/spp`), `io_s` `< 0.3 s`, `ppm_to_png` `< 0.5 s`
- `tools/render_video.py` (persistent GL Compute session, `640×360`): `showcase_tour` `144 f @ 32 SPP` = `7.14 s` (`47 ms/f` + `1.76 s` `ffmpeg`); `taipei_tour` `.rtp` `48 f @ 16 SPP` = `48.67 s` (`load=0.45 s`, `avg=0.967 s/f` incl. LOD rebuilds, `ffmpeg=1.52 s`)

Whenever any stage prints `[timing][SLOW]` or runs `> 2×` baseline:
1. **Stop immediately** instead of letting long batches run.
2. Run a 4-SPP or single-stage A/B probe to isolate the culprit (e.g., overlapping BLAS triangles / GPU SIMD warp divergence, excessive TLAS instances, 9p `stat()` storm, or `O(N^2)` Python loop).
3. Fix the root cause and re-measure before resuming.

## Learned Notes
- **WSL2 9p stall:** Extracting Zig onto `/mnt/c` stalls (>120s); extracting to `/tmp/zig` finishes in ~12s and keeps `ZIG_GLOBAL_CACHE_DIR`/`ZIG_LOCAL_CACHE_DIR` fast.
- **GCC 11.4.0 DWARF+ASan hang:** Stack-allocated 16 KB `constexpr` arrays (e.g., `build_font_atlas()`) hang `g++ -g -fsanitize=address,undefined`; always mark them `static constexpr`.
- **GCC 11 C++23 subset:** `<expected>`, `<format>`, and `<print>` are unavailable (Zig also omits `<print>` by default). Stick to `<span>`, `<numbers>`, `<bit>`, `<concepts>`, `<optional>`, `<array>`, `<string_view>`, and `std::to_underlying`.
- **Zig Windows subsystem:** Zig ignores `-mwindows` with a warning and emits `subsystem=3` (console); pass `-Wl,--subsystem,windows` for a clean GUI binary (`subsystem=2`).
- **Zig parallel `-c` & `std::thread`:** Parallel `zig c++ -target x86_64-windows-gnu -c` succeeds cleanly with zero cache-lock contention when `ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache` live on tmpfs, and static linking of `std::thread` works with no extra `-pthread` flag.
- **Linux `-pthread`:** Always include `-pthread` in `LINUX_LIBS`, `TEST_LIBS`, and `RENDER_CLI_LIBS` for `std::thread` in `CpuTracer`.
- **Mesa GLX typedef clash:** `/usr/include/GL/glxext.h` declares `PFNGLXSWAPINTERVALEXTPROC` returning `void`. Prefix custom GLX typedefs with `RT_`.
- **WSL2 Mesa D3D12 2 s WDDM TDR & teardown hang:** On 180k+ triangle scenes, submitting 64 SPP before flushing in `tools/render_egl.cpp` trips Windows WDDM's 2 s GPU reset and silently yields an all-black buffer. On 1.3M+ tri street-canyon views, even 2 SPP can trigger `D3D12: Removing Device` (`GL error 0x505`), after which `eglTerminate()` hangs indefinitely. Keep adaptive pass batching (`1→16` Compute / `1→8` FBO based on `pass_s < 0.15s / > 0.45s`) + `glFinish()`, and set `device_lost = true` on `glGetError()` to skip `eglTerminate()` before CPU fallback.
- **Native Windows WGL GL 4.3 Compute (`make render-cli-win`) & Intel VTune:** Cross-compiling `build/render_cli.exe` with Zig Clang 22 + `-g` (`-Wl,--subsystem,console`) unlocks native Intel Iris Xe OpenGL 4.3 Compute (**~6–10× faster** than WSL2 Mesa D3D12 FBO!) and full symbol/line resolution in Intel VTune Profiler (`vtune.exe -collect hotspots`, user-mode works without admin). When invoking Windows `.exe` binaries from WSL2 Python/bash, ALWAYS redirect stdin (`stdin=subprocess.DEVNULL` or `< /dev/null`) or WSL2 interop hangs at 0% CPU.
- **WSL2 9p `weakly_canonical()` stall:** On scenes with 100k+ `instance` directives, cache `canonical_key()` results in `ObjAssetCache::path_key_cache` so `pack_rtb` never calls `stat()` 116k times over 9p.
- **Smooth interactive navigation & strip-parallel `RTG1`:** Keep `AsyncSceneUpdater` off the UI thread with `gen_` invalidation, split `atlas_dirty`/`materials_dirty` from `scene.dirty`, reuse `detail_tex` via `gfx_upload_texture_rgba8`, and use per-strip `owner` masks in `rasterize_rtg_decoded()` (`detail_s` dropped `1.39 s → 0.34 s` @ `2048 px`). Always drop resolution to `0.5×` & bounces to `2` during active camera input (`Fast Nav`).
- **WSL2 `.exe` relative paths:** Windows `render_cli.exe` treats absolute Linux `/mnt/c/...` paths as `C:\mnt\c\...`. In Python wrappers (`tools/render_video.py`), pass `os.path.relpath(p.resolve(), cwd)` via `to_cli_path()` so paths work identically on Linux and Windows.
- **WSL2 Windows `chrome.exe` cleanup & HTTP-injector harness:** Calling Node `chrome.kill("SIGKILL")` on a Windows `chrome.exe` spawned from WSL2 leaves the Windows Chrome process tree running at 100% CPU+GPU. Always use `tools/bench_web.mjs` (`make test-web`), which uses an HTTP-injector harness (`GET /web/index.html?rt_bench=1` + `POST /__bench_log`, `/__bench_shot`, `/__bench_done`) because WSL2 NAT blocks WSL2→Windows CDP localhost ports. Never interpolate `$var` inside double-quoted `powershell.exe -Command "..."`; pass cleanup scripts via `powershell.exe -NoProfile -EncodedCommand <utf16le-b64>` and assert `CLEANUP_REMAINING=0`.
- **WebGPU-only preview:** WebGL 2 fallback (`backend_webgl2.js`) was dropped in `v0.27.0`; `tools/bench_web.mjs` verifies `backend === "WebGPU Compute"` with `0` console/page/GPU errors.
- **Zig `wasm32-wasi` C++23 SSOT build (`make wasm`):**
  - Default `wasm-ld` stack/initial memory requires `~16.7 MB`; pass `-Wl,-z,stack-size=1048576 -Wl,--initial-memory=2097152 -Wl,--max-memory=2147483648` with `-O3 -fno-exceptions -fno-rtti -msimd128 -mbulk-memory -mnontrapping-fptoint -msign-ext -flto -mexec-model=reactor -Wl,--gc-sections -Wl,--strip-all` (`raw=307 KB`, `zlib=117 KB`, only 3 WASI imports: `fd_close`, `fd_seek`, `fd_write`).
  - **Memory growth & detachment:** Every Wasm call that allocates can grow linear memory and detach prior `TypedArray` views; always construct fresh views right before `.slice()` / transfer.
  - **Preventing LOD rebuild memory doubling:** Swap/release old `tri_geom_cache`, `tri_shade_cache`, `triangles`, `bvh_nodes`, and `instances` *before* calling `rebuild_adaptive_lod()` so peak Wasm RAM stays `~810 MB` instead of `~1,002 MB` (`dMem=0.4 MB`).
  - **Musl `wasm32` `hypotf()`:** Calling `std::hypot()` per pixel in `ground_gen.cpp` hits slow overflow-safe libm; using squared-distance early-out (`seg_dist_sq`) + `std::sqrt()` lowers `R0 2048px` from `739 ms → 579 ms` (`-22%`).
- **WebGPU WGSL parity & performance notes (`web/src/backend_webgpu.js`):**
  - Keep `TriGeom` (`48 B`, `@binding(2)`) split from `TriShade` (`64 B`, `@binding(12)`), reuse a single `st[40]` stack inside `is_occluded()` (`st[48]` in `main()`), and merge `mt == 0` / `mt == 4` diffuse+NEE shadow paths into one `do_diff` block (avoids double-inlining `is_occluded()` and drops register spills; `2.41×` faster on `Studio Spheres`, `1.32×` faster on Taipei Street Dense).
  - Do **not** merge shadow rays and primary/bounce rays into a single loop with a `phase` branch (SIMD divergence made Taipei Overview `2.4×` slower: `324 ms` vs `133 ms`).
  - Standard WebGPU storage textures are `write`-only (`rgba16float`) without optional features; use separate `pyrPull[L]` / `pyrPush[L]` ping-pong textures, and pack `WGSL_PYR_BOTTOM` shared-memory texels with `pack2x16float` (`vec2<u32>`, `10,920 B < 16,384 B` baseline `maxComputeWorkgroupStorageSize`).
  - Always attach `device.addEventListener("uncapturederror", ...)` in headless WebGPU benchmarks so validation failures never masquerade as suspiciously fast frames.
  - Cap queued frames with `inFlight < 2` (`onSubmittedWorkDone()`) so unthrottled `rAF` never floods Chrome's GPU queue.

