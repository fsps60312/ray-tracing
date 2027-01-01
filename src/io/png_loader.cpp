#include "io/png_loader.h"
#include "io/deflate.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace rt {
namespace {

constexpr std::array<uint8_t, 8> kPngSig = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
constexpr size_t kMaxPngDim = 8192u;

[[nodiscard]] uint32_t read_be32(std::span<const uint8_t> d, size_t off) noexcept {
    return (static_cast<uint32_t>(d[off + 0u]) << 24u) |
           (static_cast<uint32_t>(d[off + 1u]) << 16u) |
           (static_cast<uint32_t>(d[off + 2u]) << 8u) |
           static_cast<uint32_t>(d[off + 3u]);
}

[[nodiscard]] uint8_t paeth_predictor(int a, int b, int c) noexcept {
    const int p = a + b - c;
    const int pa = std::abs(p - a);
    const int pb = std::abs(p - b);
    const int pc = std::abs(p - c);
    if (pa <= pb && pa <= pc) return static_cast<uint8_t>(a);
    if (pb <= pc) return static_cast<uint8_t>(b);
    return static_cast<uint8_t>(c);
}

} // namespace

std::optional<ImageRgba8> decode_png_rgba(std::span<const uint8_t> bytes) {
    if (bytes.size() < 8u) return std::nullopt;
    if (!std::equal(kPngSig.begin(), kPngSig.end(), bytes.begin())) return std::nullopt;

    bool have_ihdr = false;
    uint32_t width = 0u, height = 0u;
    uint8_t bit_depth = 0u, color_type = 0u, compression = 0u, filter_method = 0u, interlace = 0u;
    std::vector<uint8_t> palette;
    std::vector<uint8_t> trns;
    std::vector<uint8_t> idat;

    size_t pos = 8u;
    bool seen_iend = false;
    while (pos + 12u <= bytes.size()) {
        const uint32_t len = read_be32(bytes, pos);
        const size_t data_off = pos + 8u;
        if (len > bytes.size() || data_off + len + 4u > bytes.size()) return std::nullopt;
        const std::span<const uint8_t> type = bytes.subspan(pos + 4u, 4u);
        const std::span<const uint8_t> chunk = bytes.subspan(data_off, len);

        if (std::memcmp(type.data(), "IHDR", 4) == 0) {
            if (len != 13u) return std::nullopt;
            width = read_be32(chunk, 0u);
            height = read_be32(chunk, 4u);
            bit_depth = chunk[8];
            color_type = chunk[9];
            compression = chunk[10];
            filter_method = chunk[11];
            interlace = chunk[12];
            have_ihdr = true;
        } else if (std::memcmp(type.data(), "PLTE", 4) == 0) {
            if ((len % 3u) != 0u) return std::nullopt;
            palette.assign(chunk.begin(), chunk.end());
        } else if (std::memcmp(type.data(), "tRNS", 4) == 0) {
            trns.assign(chunk.begin(), chunk.end());
        } else if (std::memcmp(type.data(), "IDAT", 4) == 0) {
            idat.insert(idat.end(), chunk.begin(), chunk.end());
        } else if (std::memcmp(type.data(), "IEND", 4) == 0) {
            seen_iend = true;
            break;
        }
        pos = data_off + len + 4u;
    }

    if (!have_ihdr || !seen_iend || width == 0u || height == 0u ||
        width > kMaxPngDim || height > kMaxPngDim) {
        return std::nullopt;
    }
    if (bit_depth != 8u || compression != 0u || filter_method != 0u || interlace != 0u) {
        return std::nullopt;
    }

    size_t bpp = 0u;
    switch (color_type) {
        case 0u: bpp = 1u; break; // Grayscale
        case 2u: bpp = 3u; break; // RGB
        case 3u: bpp = 1u; break; // Indexed
        case 4u: bpp = 2u; break; // Gray + Alpha
        case 6u: bpp = 4u; break; // RGBA
        default: return std::nullopt;
    }
    if (color_type == 3u && palette.empty()) return std::nullopt;

    const size_t stride = static_cast<size_t>(width) * bpp;
    const size_t expected_raw = static_cast<size_t>(height) * (1u + stride);
    std::vector<uint8_t> raw;
    if (!inflate_zlib(idat, raw, expected_raw) || raw.size() < expected_raw) {
        return std::nullopt;
    }

    std::vector<uint8_t> unfilt(static_cast<size_t>(height) * stride, 0u);
    for (size_t y = 0; y < static_cast<size_t>(height); ++y) {
        const size_t src_row = y * (1u + stride);
        const uint8_t filter = raw[src_row];
        const uint8_t* src = raw.data() + src_row + 1u;
        uint8_t* dst = unfilt.data() + y * stride;
        const uint8_t* prev = (y > 0u) ? (unfilt.data() + (y - 1u) * stride) : nullptr;

        for (size_t x = 0; x < stride; ++x) {
            const int a = (x >= bpp) ? static_cast<int>(dst[x - bpp]) : 0;
            const int b = prev ? static_cast<int>(prev[x]) : 0;
            const int c = (prev && x >= bpp) ? static_cast<int>(prev[x - bpp]) : 0;
            const int s = static_cast<int>(src[x]);

            switch (filter) {
                case 0u: dst[x] = static_cast<uint8_t>(s); break;
                case 1u: dst[x] = static_cast<uint8_t>((s + a) & 0xFF); break;
                case 2u: dst[x] = static_cast<uint8_t>((s + b) & 0xFF); break;
                case 3u: dst[x] = static_cast<uint8_t>((s + ((a + b) >> 1)) & 0xFF); break;
                case 4u: dst[x] = static_cast<uint8_t>((s + paeth_predictor(a, b, c)) & 0xFF); break;
                default: return std::nullopt;
            }
        }
    }

    ImageRgba8 img;
    img.width = static_cast<int>(width);
    img.height = static_cast<int>(height);
    img.pixels.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

    const size_t px_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    for (size_t i = 0; i < px_count; ++i) {
        uint8_t* o = img.pixels.data() + i * 4u;
        const uint8_t* p = unfilt.data() + i * bpp;
        switch (color_type) {
            case 0u:
                o[0] = p[0]; o[1] = p[0]; o[2] = p[0]; o[3] = 255u;
                break;
            case 2u:
                o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = 255u;
                break;
            case 3u: {
                const size_t idx = p[0];
                if (idx * 3u + 2u >= palette.size()) return std::nullopt;
                o[0] = palette[idx * 3u + 0u];
                o[1] = palette[idx * 3u + 1u];
                o[2] = palette[idx * 3u + 2u];
                o[3] = (idx < trns.size()) ? trns[idx] : 255u;
                break;
            }
            case 4u:
                o[0] = p[0]; o[1] = p[0]; o[2] = p[0]; o[3] = p[1];
                break;
            case 6u:
                o[0] = p[0]; o[1] = p[1]; o[2] = p[2]; o[3] = p[3];
                break;
            default:
                return std::nullopt;
        }
    }

    return img;
}

#ifndef __wasm__
std::optional<ImageRgba8> load_png_rgba(const std::filesystem::path& path) {
    FILE* fp = std::fopen(path.string().c_str(), "rb");
    if (!fp) return std::nullopt;
    if (std::fseek(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return std::nullopt;
    }
    const long fsize = std::ftell(fp);
    if (fsize <= 0 || std::fseek(fp, 0, SEEK_SET) != 0) {
        std::fclose(fp);
        return std::nullopt;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(fsize));
    const size_t got = std::fread(bytes.data(), 1u, bytes.size(), fp);
    std::fclose(fp);
    if (got != bytes.size()) return std::nullopt;
    return decode_png_rgba(bytes);
}
#endif

} // namespace rt
