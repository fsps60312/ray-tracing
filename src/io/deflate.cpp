#include "io/deflate.h"

#include <algorithm>
#include <array>

namespace rt {
namespace {

constexpr size_t kMaxInflateBytes = 256u * 1024u * 1024u;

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

} // namespace

bool inflate_zlib(std::span<const uint8_t> zlib_data,
                  std::vector<uint8_t>& out,
                  size_t expected_hint) {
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
    if (expected_hint > 0u && expected_hint <= kMaxInflateBytes) {
        out.reserve(expected_hint);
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

} // namespace rt
