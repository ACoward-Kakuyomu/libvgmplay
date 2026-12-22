// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 okiadpcm.cpp / okiadpcm.h.
// Copyright Aaron Giles and Andrew Gardner. See THIRD_PARTY_NOTICES.md.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
namespace vgm {
struct OkiAdpcm {
    int signal{}, step{};
    int decode(unsigned code, int limit) {
        static const auto steps = [] {
            std::array<int, 49> values{};
            for (unsigned i = 0; i < values.size(); ++i)
                values[i] = int(std::floor(16 * std::pow(1.1, int(i))));
            return values;
        }();
        static constexpr int shift[]{-1, -1, -1, -1, 2, 4, 6, 8};
        auto s = steps[step];
        int delta = s / 8 + (code & 4 ? s : 0) + (code & 2 ? s / 2 : 0) + (code & 1 ? s / 4 : 0);
        signal = std::clamp(signal + (code & 8 ? -delta : delta), -limit, limit - 1);
        step = std::clamp(step + shift[code & 7], 0, 48);
        return signal;
    }
};
} // namespace vgm
