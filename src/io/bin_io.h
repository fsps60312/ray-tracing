#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>
#include <vector>

namespace rt {

// Bounds-checked little-endian binary reader/writer SSOT for RTP1, RTH1, RTW1, and RTT1 formats.
// Why: Eliminates duplicated local BufReader/BufWriter/RthReader boilerplate across loaders
//      and enforces trivially-copyable POD checks at compile time.
// Depends on: Standard library only.
// Used by: src/io/rtp_loader.cpp, src/io/hero_loader.cpp, src/io/world_tile.cpp.
struct BinWriter {
    std::vector<uint8_t> data;

    void write_raw(const void* ptr, size_t n) {
        if (n == 0u) return;
        const auto* b = static_cast<const uint8_t*>(ptr);
        data.insert(data.end(), b, b + n);
    }

    template <typename T>
    void write_pod(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>, "BinWriter::write_pod requires trivially copyable T");
        write_raw(&v, sizeof(T));
    }
};

struct BinReader {
    std::span<const uint8_t> src;
    size_t pos = 0u;

    [[nodiscard]] size_t remaining() const noexcept {
        return (pos <= src.size()) ? (src.size() - pos) : 0u;
    }

    [[nodiscard]] bool read_raw(void* dst, size_t n) noexcept {
        if (n > remaining()) return false;
        if (n > 0u) std::memcpy(dst, src.data() + pos, n);
        pos += n;
        return true;
    }

    template <typename T>
    [[nodiscard]] bool read_pod(T& out) noexcept {
        static_assert(std::is_trivially_copyable_v<T>, "BinReader::read_pod requires trivially copyable T");
        return read_raw(&out, sizeof(T));
    }

    [[nodiscard]] bool skip(size_t n) noexcept {
        if (n > remaining()) return false;
        pos += n;
        return true;
    }
};

} // namespace rt
