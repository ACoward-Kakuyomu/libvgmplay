// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <array>

namespace vgm {
struct HesImage {
    ProgramImage image;
    uint16_t request;
    std::array<uint8_t, 8> mpr;
    std::vector<uint8_t> rom, ram;
    // ROM followed by RAM. An explicit FF is different from an unmapped ROM byte.
    std::vector<bool> supplied;
    std::vector<Diagnostic> warnings;
};
Result<HesImage> probe_hes(std::span<const uint8_t>, Mode = Mode::strict, const Limits& = {});
}
