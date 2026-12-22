// SPDX-License-Identifier: BSD-3-Clause
// Copyright Angelo Salese. See THIRD_PARTY_NOTICES.md.
// MAME 0.289 ta7630.cpp: isolate the gain curve and remove the device framework.
#pragma once
#include <array>
#include <cmath>

namespace vgm {
inline const auto ta7630_gain = [] {
    std::array<double, 16> gain{};
    for (unsigned i = 0; i < gain.size(); ++i) {
        const double db = 1.5 * i + 0.0625 * i * (double(i) - 1);
        gain[15 - i] = std::pow(10., -db / 20.);
    }
    return gain;
}();
} // namespace vgm
