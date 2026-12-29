// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/format.hpp>

namespace vgm {
[[noreturn]] inline void fail(size_t at, const char* what, ErrorCode code = ErrorCode::invalid_input) {
    throw Diagnostic{code, what, FilePosition{at, 0, 0}, {}};
}
struct ByteReader {
    std::span<const uint8_t> data;
    std::span<const uint8_t> bytes(size_t p, size_t n) const {
        if (p > data.size() || n > data.size() - p)
            fail(p, "truncated field");
        return data.subspan(p, n);
    }
    uint8_t u8(size_t p) const { return bytes(p, 1)[0]; }
    uint16_t u16(size_t p) const {
        auto b = bytes(p, 2);
        return static_cast<uint16_t>(b[0] | b[1] << 8);
    }
    uint32_t u24(size_t p) const {
        auto b = bytes(p, 3);
        return b[0] | b[1] << 8 | b[2] << 16;
    }
    uint32_t u32(size_t p) const {
        auto b = bytes(p, 4);
        return b[0] | b[1] << 8 | b[2] << 16 | uint32_t(b[3]) << 24;
    }
    size_t relative(size_t p) const {
        auto n = u32(p);
        bytes(p, n);
        return p + n;
    }
};
inline void charge(size_t& remaining, size_t amount, size_t at) {
    if (amount > remaining)
        fail(at, "resource limit exceeded", ErrorCode::overflow);
    remaining -= amount;
}
std::vector<uint8_t> unpack(std::span<const uint8_t>, const Limits&, bool allow_s98 = false);
} // namespace vgm
