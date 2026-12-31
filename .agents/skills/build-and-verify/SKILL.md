---
name: build-and-verify
description: >-
  Use this skill when building, verifying, or troubleshooting Linux, Windows,
  sanitizer (ASan+UBSan), or web builds in this ray-tracing repository, or when
  /tmp/zig is missing after a WSL2 restart.
---

# Build and Verify

## Full Verification Gate
Run the single-command check (zero warnings required under strict C++23 flags):
```bash
make check
```
This executes:
1. `python3 tools/bump_version.py --check`
2. `make test` (CPU layout, `constexpr`, variance, pixel inspect)
3. `make test-san` (ASan + UBSan)
4. `make linux` (`build/raytracer`)
5. `make win` (`build/raytracer.exe` via Zig / MinGW)
6. `make web` (extracts & validates `web/blogspot-embed.html`)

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

## Learned Notes
- **WSL2 9p stall:** Extracting Zig onto `/mnt/c` stalls (>120s); extracting to `/tmp/zig` finishes in ~12s and keeps `ZIG_GLOBAL_CACHE_DIR`/`ZIG_LOCAL_CACHE_DIR` fast.
- **GCC 11.4.0 DWARF+ASan hang:** Stack-allocated 16 KB `constexpr` arrays (e.g., `build_font_atlas()`) hang `g++ -g -fsanitize=address,undefined`; always mark them `static constexpr`.
- **GCC 11 C++23 subset:** `<expected>`, `<format>`, and `<print>` are unavailable (Zig also omits `<print>` by default). Stick to `<span>`, `<numbers>`, `<bit>`, `<concepts>`, `<optional>`, `<array>`, `<string_view>`, and `std::to_underlying`.
- **Zig Windows subsystem:** Zig ignores `-mwindows` with a warning and emits `subsystem=3` (console); pass `-Wl,--subsystem,windows` for a clean GUI binary (`subsystem=2`).
- **Mesa GLX typedef clash:** `/usr/include/GL/glxext.h` declares `PFNGLXSWAPINTERVALEXTPROC` returning `void`. Prefix custom GLX typedefs with `RT_`.

