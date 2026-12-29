// SPDX-License-Identifier: MIT
#include "reader.hpp"
#include <algorithm>
#include <limits>
#define ZLIB_CONST
#include <zlib.h>

namespace vgm {
std::vector<uint8_t> unpack(std::span<const uint8_t> input, const Limits& limits, bool allow_s98) {
    size_t budget = limits.memory;
    charge(budget, input.size(), 0);
    if (input.size() > limits.input)
        fail(0, "input limit", ErrorCode::overflow);
    constexpr auto magic = 0x206d6756u;
    ByteReader r{input};
    if (r.u16(0) != 0x8b1f) {
        if (r.u32(0) != magic && !(allow_s98 && r.u24(0) == 0x383953))
            fail(0, "invalid VGM magic");
        if (input.size() > limits.decoded)
            fail(0, "decoded limit", ErrorCode::overflow);
        charge(budget, input.size(), 0);
        return {input.begin(), input.end()};
    }
    charge(budget, 128 * 1024, 0); // scratch, zlib state and window
    z_stream z{};
    if (inflateInit2(&z, MAX_WBITS + 16) != Z_OK)
        fail(0, "inflate initialization failed", ErrorCode::overflow);
    struct Guard {
        z_stream& stream;
        ~Guard() { inflateEnd(&stream); }
    } guard{z};
    std::array<uint8_t, 32768> chunk;
    std::vector<uint8_t> result;
    size_t fed = 0;
    for (;;) {
        if (!z.avail_in && fed < input.size()) {
            z.next_in = input.data() + fed;
            z.avail_in =
                static_cast<uInt>(std::min<size_t>(input.size() - fed, std::numeric_limits<uInt>::max()));
            fed += z.avail_in;
        }
        z.next_out = chunk.data();
        z.avail_out = static_cast<uInt>(chunk.size());
        int rc = inflate(&z, Z_NO_FLUSH);
        size_t at = fed - z.avail_in, n = chunk.size() - z.avail_out;
        if (rc != Z_OK && rc != Z_STREAM_END)
            fail(at, "invalid or incomplete gzip member");
        if (n > limits.decoded - result.size())
            fail(at, "gzip output limit", ErrorCode::overflow);
        if (result.size() + n > result.capacity()) {
            const auto growth = std::min(result.capacity(), limits.decoded - result.capacity());
            const auto next = std::max(result.size() + n, result.capacity() + growth);
            charge(budget, next, at);
            budget += result.capacity();
            result.reserve(next);
            charge(budget, result.capacity() - next, at);
        }
        result.insert(result.end(), chunk.begin(), chunk.begin() + n);
        if (rc == Z_STREAM_END) {
            if (at != input.size())
                fail(at, "trailing gzip data");
            if (ByteReader{result}.u32(0) != magic)
                fail(0, "invalid VGM magic");
            return result;
        }
    }
}
} // namespace vgm
