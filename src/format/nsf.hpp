// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <array>

namespace vgm {
namespace nsf {
// Calibration after DAC conversion. N163 uses the APU pulse as its unit.
inline constexpr double vrc6_gain = 1., vrc7_gain = 4., fds_gain = 1.5,
                        mmc5_gain = 1.5, n163_gain = 4., sunsoft_gain = 4.;
}
struct NsfImage {
    ProgramImage image;
    uint16_t load, init, play, period_us;
    bool pal, banked;
    using Banks = std::array<uint8_t,8>;
    Banks banks;
    uint8_t devices{};
    std::array<std::string,3> text{}; // work, artist, copyright
    std::optional<uint8_t> read_rom(uint16_t address, const Banks&) const;
};
Result<NsfImage> probe_nsf(std::span<const uint8_t>, const Limits&);
}
