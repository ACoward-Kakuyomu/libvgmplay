// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/format.hpp>
#include <array>

namespace vgm {
// Structural candidate only. Offsets are relative to file byte 1.
struct PmdLayout {
    std::array<uint16_t, 11> parts{};
    std::vector<uint16_t> patterns;
    uint16_t tones{}, tone_count{};
    std::string ppz, pps, ppc, title, composer;
    std::vector<std::string> notes;
};
Result<PmdLayout> inspect_pmd(std::span<const uint8_t> data);
} // namespace vgm
