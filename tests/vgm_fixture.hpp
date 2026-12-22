// SPDX-License-Identifier: MIT
#pragma once
#include <gtest/gtest.h>
#include <vgm/format.hpp>

namespace vgm::test {
using Bytes = std::vector<std::uint8_t>;
inline void put(Bytes& b, size_t p, uint32_t n) {
    for (unsigned i = 0; i < 4; i++)
        b.at(p + i) = static_cast<uint8_t>(n >> (8 * i));
}
inline Bytes file(Bytes commands, unsigned version = 0x171, unsigned start = 64) {
    Bytes b(start);
    put(b, 0, 0x206d6756);
    put(b, 8, version);
    if (version >= 0x150)
        put(b, 52, start - 52);
    b.insert(b.end(), commands.begin(), commands.end());
    put(b, 4, static_cast<uint32_t>(b.size() - 4));
    return b;
}
// Independent .NET GZipStream output for file({0x50,16,0x70,0x66},0x150).
inline const Bytes gzip{31,  139, 8,  0,   0,  0,   0, 0, 0,  10,  11, 75, 207, 85, 112, 96, 96, 96, 8, 96,
                        100, 32,  26, 240, 32, 177, 3, 4, 10, 210, 0,  83, 122, 25, 128, 68, 0,  0,  0};
} // namespace vgm::test
