// SPDX-License-Identifier: BSD-3-Clause
// MAME 0.289 c352.cpp / c140.cpp. Copyright R. Belmont, superctr. See THIRD_PARTY_NOTICES.md.
#pragma once
#include <array>
#include <cstdint>
namespace vgm {
inline constexpr auto namco_mulaw = [] {
    std::array<int16_t, 256> table{};
    int value = 0;
    for (unsigned i = 0; i < 128; ++i) {
        table[i] = int16_t(value * 32);
        table[128 + i] = int16_t(-32 - value * 32);
        value += i < 16 ? 1 : i < 24 ? 2 : i < 48 ? 4 : i < 100 ? 8 : 16;
    }
    return table;
}();
} // namespace vgm
