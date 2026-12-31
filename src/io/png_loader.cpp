#include "io/png_loader.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>

namespace rt {
namespace {

constexpr std::array<uint8_t, 8> kPngSig = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
constexpr size_t kMaxPngDim = 8192u;
constexpr size_t kMaxInflateBytes = 256u * 1024u * 1024u;

[[nodiscard]] uint32_t read_be32(std::span<const uint8_t> d, size_t off) noexcept {
    return (static_cast<uint32_t>(d[off + 0u]) << 24u) |
           (static_cast<uint32_t>(d[off + 1u]) << 16u) |
           (static_cast<uint32_t>(d[off + 2u]) << 8u) |
           static_cast<uint32_t>(d[off + 3u]);
}

class BitReader {
public:
    explicit BitReader(std::span<const uint8_t> data) noexcept : data_(data) {}

    [[nodiscard]] bool read_bits(unsigned count, uint32_t& out) noexcept {
        while (bit_count_ < count) {
            if (pos_ >= data_.size()) return false;
            bit_buf_ |= static_cast<uint64_t>(data_[pos_++]) << bit_count_;
            bit_count_ += 8u;
        }
        const uint64_t mask = (count == 32u) ? 0xFFFFFFFFull : ((uint64_t{1} << count) - 1ull);
        out = static_cast<uint32_t>(bit_buf_ & mask);
        bit_buf_ >>= count;
        bit_count_ -= count;
        return true;
    }

    void align_byte() noexcept {
        const unsigned drop = bit_count_ & 7u;
        bit_buf_ >>= drop;
        bit_count_ -= drop;
    }

    [[nodiscard]] bool read_byte_aligned(uint8_t& out) noexcept {
        if (bit_count_ >= 8u) {
            out = static_cast<uint8_t>(bit_buf_ & 0xFFu);
            bit_buf_ >>= 8u;
            bit_count_ -= 8u;
            return true;
        }
        if (pos_ >= data_.size()) return false;
        out = data_[pos_++];
        return true;
    }

    [[nodiscard]] bool read_bytes_aligned(uint8_t* dst, size_t count) noexcept {
        for (size_t i = 0; i < count; ++i) {
            if (!read_byte_aligned(dst[i])) return false;
        }
        return true;
    }

private:
    std::span<const uint8_t> data_;
    size_t pos_ = 0u;
    uint64_t bit_buf_ = 0u;
    unsigned bit_count_ = 0u;
};

struct HuffmanTable {
    static constexpr unsigned kMaxBits = 15u;
    std::array<int, kMaxBits + 1u> counts{};
    std::vector<int> symbols;

    [[nodiscard]] bool build(std::span<const uint8_t> lengths) {
        counts.fill(0);
        int max_len = 0;
        for (const uint8_t len : lengths) {
            if (len > kMaxBits) return false;
            if (len > 0u) {
                ++counts[len];
                max_len = std::max(max_len, static_cast<int>(len));
            }
        }
        if (max_len == 0) {
            symbols.clear();
            return true;
        }

        // Check oversubscription
        int left = 1;
        for (int len = 1; len <= static_cast<int>(kMaxBits); ++len) {
            left <<= 1;
            left -= counts[static_cast<size_t>(len)];
            if (left < 0) return false;
        }

        std::array<int, kMaxBits + 1u> offsets{};
        int sum = 0;
        for (int len = 1; len <= static_cast<int>(kMaxBits); ++len) {
            offsets[static_cast<size_t>(len)] = sum;
            sum += counts[static_cast<size_t>(len)];
        }
        symbols.assign(static_cast<size_t>(sum), 0);
        for (size_t sym = 0; sym < lengths.size(); ++sym) {
            const uint8_t len = lengths[sym];
            if (len > 0u) {
                symbols[static_cast<size_t>(offsets[len]++)] = static_cast<int>(sym);
            }
        }
        return true;
    }

    [[nodiscard]] bool decode(BitReader& br, int& out_sym) const noexcept {
        int code = 0;
        int first = 0;
        int index = 0;
        for (unsigned len = 1u; len <= kMaxBits; ++len) {
            uint32_t bit = 0u;
            if (!br.read_bits(1u, bit)) return false;
            code |= static_cast<int>(bit);
            const int count = counts[len];
            if (code - count < first) {
                const size_t idx = static_cast<size_t>(index + (code - first));
                if (idx >= symbols.size()) return false;
                out_sym = symbols[idx];
                return true;
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return false;
    }
};

[[nodiscard]] bool inflate_zlib(std::span<const uint8_t> zlib_data,
                                std::vector<uint8_t>& out,
                                size_t expected_size) {
    if (zlib_data.size() < 6u) return false;
    const uint8_t cmf = zlib_data[0];
    const uint8_t flg = zlib_data[1];
    if ((cmf & 0x0Fu) != 8u) return false;                  // DEFLATE only
    if ((cmf >> 4u) > 7u) return false;                     // max 32K window
    if (((static_cast<uint32_t>(cmf) << 8u) + flg) % 31u != 0u) return false;
    if ((flg & 0x20u) != 0u) return false;                  // preset dictionary unsupported

    const std::span<const uint8_t> deflate_stream = zlib_data.subspan(2u, zlib_data.size() - 6u);
    BitReader br(deflate_stream);
    out.clear();
    if (expected_size > 0u && expected_size <= kMaxInflateBytes) {
        out.reserve(expected_size);
    }

    static constexpr std::array<uint16_t, 29> kLenBase = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr std::array<uint8_t, 29> kLenExtra = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr std::array<uint16_t, 30> kDistBase = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,
        4097,6145,8193,12289,16385,24577
    };
    static constexpr std::array<uint8_t, 30> kDistExtra = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static constexpr std::array<uint8_t, 19> kCodeLenOrder = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    HuffmanTable fixed_lit{};
    HuffmanTable fixed_dist{};
    {
        std::array<uint8_t, 288> lit_lens{};
        for (size_t i = 0; i <= 143u; ++i) lit_lens[i] = 8u;
        for (size_t i = 144u; i <= 255u; ++i) lit_lens[i] = 9u;
        for (size_t i = 256u; i <= 279u; ++i) lit_lens[i] = 7u;
        for (size_t i = 280u; i <= 287u; ++i) lit_lens[i] = 8u;
        if (!fixed_lit.build(lit_lens)) return false;

        std::array<uint8_t, 32> dist_lens{};
        dist_lens.fill(5u);
        if (!fixed_dist.build(dist_lens)) return false;
    }

    uint32_t bfinal = 0u;
    do {
        uint32_t btype = 0u;
        if (!br.read_bits(1u, bfinal) || !br.read_bits(2u, btype)) return false;

        if (btype == 0u) {
            br.align_byte();
            std::array<uint8_t, 4> hdr{};
            if (!br.read_bytes_aligned(hdr.data(), hdr.size())) return false;
            const uint16_t len = static_cast<uint16_t>(hdr[0] | (static_cast<uint16_t>(hdr[1]) << 8u));
            const uint16_t nlen = static_cast<uint16_t>(hdr[2] | (static_cast<uint16_t>(hdr[3]) << 8u));
            if (static_cast<uint16_t>(len ^ nlen) != 0xFFFFu) return false;
            if (out.size() + len > kMaxInflateBytes) return false;
            const size_t start = out.size();
            out.resize(start + len);
            if (!br.read_bytes_aligned(out.data() + start, len)) return false;
        } else if (btype == 1u || btype == 2u) {
            HuffmanTable dyn_lit{};
            HuffmanTable dyn_dist{};
            const HuffmanTable* lit_tbl = &fixed_lit;
            const HuffmanTable* dist_tbl = &fixed_dist;

            if (btype == 2u) {
                uint32_t hlit_r = 0u, hdist_r = 0u, hclen_r = 0u;
                if (!br.read_bits(5u, hlit_r) || !br.read_bits(5u, hdist_r) || !br.read_bits(4u, hclen_r)) {
                    return false;
                }
                const size_t hlit = static_cast<size_t>(hlit_r) + 257u;
                const size_t hdist = static_cast<size_t>(hdist_r) + 1u;
                const size_t hclen = static_cast<size_t>(hclen_r) + 4u;
                if (hlit > 286u || hdist > 30u || hclen > 19u) return false;

                std::array<uint8_t, 19> cl_lens{};
                for (size_t i = 0; i < hclen; ++i) {
                    uint32_t v = 0u;
                    if (!br.read_bits(3u, v)) return false;
                    cl_lens[kCodeLenOrder[i]] = static_cast<uint8_t>(v);
                }
                HuffmanTable cl_tbl{};
                if (!cl_tbl.build(cl_lens)) return false;

                std::vector<uint8_t> all_lens(hlit + hdist, 0u);
                size_t idx = 0u;
                while (idx < all_lens.size()) {
                    int sym = 0;
                    if (!cl_tbl.decode(br, sym)) return false;
                    if (sym < 16) {
                        all_lens[idx++] = static_cast<uint8_t>(sym);
                    } else if (sym == 16) {
                        if (idx == 0u) return false;
                        uint32_t rep = 0u;
                        if (!br.read_bits(2u, rep)) return false;
                        const size_t count = static_cast<size_t>(rep) + 3u;
                        if (idx + count > all_lens.size()) return false;
                        const uint8_t prev = all_lens[idx - 1u];
                        for (size_t k = 0; k < count; ++k) all_lens[idx++] = prev;
                    } else if (sym == 17) {
                        uint32_t rep = 0u;
                        if (!br.read_bits(3u, rep)) return false;
                        const size_t count = static_cast<size_t>(rep) + 3u;
                        if (idx + count > all_lens.size()) return false;
                        idx += count;
                    } else if (sym == 18) {
                        uint32_t rep = 0u;
                        if (!br.read_bits(7u, rep)) return false;
                        const size_t count = static_cast<size_t>(rep) + 11u;
                        if (idx + count > all_lens.size()) return false;
                        idx += count;
                    } else {
                        return false;
                    }
                }
                const std::span<const uint8_t> all_span{all_lens};
                if (!dyn_lit.build(all_span.subspan(0u, hlit))) return false;
                if (!dyn_dist.build(all_span.subspan(hlit, hdist))) return false;
                lit_tbl = &dyn_lit;
                dist_tbl = &dyn_dist;
            }

            while (true) {
                int sym = 0;
                if (!lit_tbl->decode(br, sym)) return false;
                if (sym < 256) {
                    if (out.size() >= kMaxInflateBytes) return false;
                    out.push_back(static_cast<uint8_t>(sym));
                } else if (sym == 256) {
                    break;
                } else if (sym <= 285) {
                    const size_t lidx = static_cast<size_t>(sym - 257);
                    uint32_t extra = 0u;
                    if (kLenExtra[lidx] > 0u && !br.read_bits(kLenExtra[lidx], extra)) return false;
                    const size_t match_len = static_cast<size_t>(kLenBase[lidx]) + static_cast<size_t>(extra);

                    int dsym = 0;
                    if (!dist_tbl->decode(br, dsym)) return false;
                    if (dsym < 0 || dsym >= 30) return false;
                    const size_t didx = static_cast<size_t>(dsym);
                    uint32_t dextra = 0u;
                    if (kDistExtra[didx] > 0u && !br.read_bits(kDistExtra[didx], dextra)) return false;
                    const size_t dist = static_cast<size_t>(kDistBase[didx]) + static_cast<size_t>(dextra);
                    if (dist == 0u || dist > out.size()) return false;
                    if (out.size() + match_len > kMaxInflateBytes) return false;

                    for (size_t k = 0; k < match_len; ++k) {
                        out.push_back(out[out.size() - dist]);
                    }
                } else {
                    return false;
                }
            }
        } else {
            return false;
        }
    } while (bfinal == 0u);

    return true;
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

} // namespace rt
