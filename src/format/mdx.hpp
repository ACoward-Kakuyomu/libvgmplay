// SPDX-License-Identifier: MIT
#pragma once
#include "program.hpp"
#include <array>
#include <bitset>

namespace vgm {
struct PdxSample { uint32_t offset, length; };
using PdxIndex = std::array<PdxSample,96>;
PdxIndex read_pdx(std::span<const uint8_t>, std::bitset<96> used, bool pcm8);
void decode_lzx(std::span<const uint8_t> input, size_t at, std::span<uint8_t> output);

struct MdxImage {
    ProgramImage image;
    std::string title;
    size_t parts;
    bool pcm8{};
    std::array<size_t,16> start{}, loop{}; // Absolute offsets, zero for no loop.
    std::array<size_t,256> voice{};
    std::bitset<96> used{};
    PdxIndex sample{};
    Status unsupported{};
    std::vector<Diagnostic> warnings{};
    Status add(std::string_view, std::span<const uint8_t>);
};
Result<MdxImage> probe_mdx(std::span<const uint8_t>, Mode = Mode::strict, const Limits& = {});
}
