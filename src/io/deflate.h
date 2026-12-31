#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace rt {

// Inflates an RFC 1950 zlib stream containing RFC 1951 DEFLATE blocks into `out`.
// Returns false on malformed headers, unsupported preset dictionaries, corrupt bitstreams,
// or streams exceeding internal safety bounds.
[[nodiscard]] bool inflate_zlib(std::span<const uint8_t> zlib_data,
                                std::vector<uint8_t>& out,
                                size_t expected_hint = 0u);

} // namespace rt
