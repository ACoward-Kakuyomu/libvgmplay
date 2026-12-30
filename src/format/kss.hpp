// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <map>

namespace vgm {
struct KssSong {
    std::string title;
    uint8_t type;
    std::optional<uint64_t> duration, fade;
};
struct KssImage {
    ProgramImage image;
    uint16_t load, length, init, play;
    uint8_t first_bank, banks;
    bool small_banks, ram_mode, fmpac;
    unsigned hz;
    std::map<ChipKey, double> gains;
    size_t body;
    std::vector<Diagnostic> warnings;
    std::map<uint32_t, KssSong> songs{};
    size_t title_bytes{};
};
Result<KssImage> probe_kss(std::span<const uint8_t>, Mode = Mode::strict, const Limits& = {});
}
